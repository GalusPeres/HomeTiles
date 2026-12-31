#include "src/devices/device_select.h"

#if defined(DEVICE_BTT_PANDA_TOUCH)

#include <Arduino.h>
#include <LittleFS.h>
#include <Wire.h>
#include <esp_cache.h>
#include <esp_err.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <esp_timer.h>

#include <cstring>

#include "src/core/display/frame_pace.h"
#include "src/devices/common/frame_pair.h"
#include "src/devices/common/rgb_bounce_slide.h"
#include "src/devices/common/rgb_full_frames.h"
#include "src/devices/common/rgb_pause.h"
#include "src/devices/common/rgb_readout.h"
#include "src/devices/common/rgb_stream_start.h"
#include "src/devices/common/touch_direct_log.h"
#include "src/devices/common/turned_copy.h"

namespace DeviceBTTPandaTouch {

namespace {

// ---------------------------------------------------------------------------
// Board facts (measured on the hardware, see README.md)
// ---------------------------------------------------------------------------

constexpr int16_t kScreenWidth = 800;
constexpr int16_t kScreenHeight = 480;

// The panel runs in DE mode: the horizontal and vertical synchronisation
// lines are not wired, only the data enable and the pixel clock.
constexpr int8_t kPanelPclk = 5;
constexpr int8_t kPanelDe = 38;
constexpr int8_t kPanelReset = 46;

// The RGB bus carries B3..B7, G2..G7 and R3..R7 on sixteen lines.
constexpr int8_t kPanelData[16] = {17, 18, 48, 47, 39, 11, 12, 13,
                                   14, 15, 16, 6,  7,  8,  9,  10};

// The panel's interrupt has to refill the bounce buffer while the display
// reads it, and a busy CPU (the web admin, the network) starves that
// interrupt: the picture then jitters vertically. A lower pixel clock gives
// the interrupt more time per line. Measured on the board: 23 MHz jitters
// under load, 20 MHz loses the sync, 12 MHz is below what this panel accepts
// (the picture falls apart), 14 MHz holds (BIGTREETECH's own firmware runs
// 14.8 MHz, PandaTouch_PlatformIO pt_board.h).
constexpr uint32_t kPanelPclkHz = 14 * 1000 * 1000;
// A picture takes 30 ms at that clock.
constexpr uint32_t kSwitchTimeoutMs = 100;

constexpr int8_t kBacklightPin = 21;
// The backlight is a plain LEDC PWM line at BIGTREETECH's own rate
// (PandaTouch_PlatformIO pt_board.h PT_LCD_BL_FREQUENCY_HZ): above hearing,
// where 5 kHz made the panel whine when dimmed, and without the flicker of a
// slow rate such as 200 Hz. 10 bits fit 30 kHz on the 80 MHz LEDC clock.
constexpr uint32_t kBacklightFrequency = 30000;
constexpr uint8_t kBacklightResolution = 10;
constexpr uint32_t kBacklightMaxDuty = (1u << kBacklightResolution) - 1u;

constexpr int8_t kTouchSda = 2;
constexpr int8_t kTouchScl = 1;
constexpr int8_t kTouchInt = 40;
constexpr int8_t kTouchReset = 41;
constexpr uint32_t kTouchFrequency = 400000;
constexpr uint8_t kTouchAddressPrimary = 0x5D;
constexpr uint8_t kTouchAddressAlternate = 0x14;
// The controller on this board is a GT900 (it reports "GOODIX_GT900_105"),
// which speaks the GT911 register protocol.
constexpr uint16_t kTouchProductIdRegister = 0x8140;
constexpr uint16_t kTouchStatusRegister = 0x814E;
// The point block starts with the coordinates, the track id comes later.
constexpr uint16_t kTouchPointRegister = 0x8150;
// A held point survives the polls between two controller frames. Real I2C
// errors release it after this many consecutive failures.
constexpr uint8_t kTouchErrorReleaseThreshold = 16;


esp_lcd_panel_handle_t g_panel = nullptr;
uint16_t* g_framebuffer = nullptr;
uint16_t* g_framebuffers[2] = {nullptr, nullptr};
bool g_sliding = false;
// The buffer the panel is scanning right now. The UI is drawn into the other
// one and the panel switches over at the frame boundary, so a redraw never
// tears: the panel always reads a finished picture.
uint8_t g_displayedBuffer = 0;
// The area the last frame changed. The next frame copies it from the shown
// buffer into the drawn one, so the drawn buffer is a complete picture
// without copying the whole screen every frame (frame_pair.h).
FramePair g_pair(kScreenWidth, kScreenHeight);
bool g_frameOpen = false;
// The pictures the panel has taken, counted by its interrupt, and how many
// they were at the last switch: until the next one it still reads the old
// buffer.
DRAM_ATTR volatile uint32_t g_pictures_taken = 0;
uint32_t g_taken_at_switch = 0;
bool g_switching = false;
bool g_pictures_counted = true;
bool g_display_ready = false;
bool g_touch_ready = false;
bool g_littlefs_ready = false;

uint8_t g_rotation = 0;
uint8_t g_brightness = 160;  // until the settings are read
uint8_t g_applied_brightness = 0;
bool g_backlight_ready = false;

uint8_t g_touch_address = 0;
bool g_touch_active = false;
int16_t g_touch_x = 0;
int16_t g_touch_y = 0;
uint8_t g_touch_error_streak = 0;

uint16_t g_storage_write_depth = 0;
uint8_t g_storage_restore_brightness = 0;
bool g_storage_blackout_active = false;

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

void applyBrightness(uint8_t value, bool remember = true) {
  if (remember) g_brightness = value;
  if (!g_backlight_ready) return;
  uint32_t duty = 0;
  if (value > 0) {
    const uint32_t span = kBacklightMaxDuty;
    duty = (static_cast<uint32_t>(value) * span + 127U) / 255U;
  }
  ledcWrite(kBacklightPin, duty);
  g_applied_brightness = value;
}

void backlightInit() {
  ledcAttach(kBacklightPin, kBacklightFrequency, kBacklightResolution);
  g_backlight_ready = true;
  applyBrightness(g_brightness);
}

// The CPU cache holds the framebuffer writes, but the LCD reads the buffer
// from memory. Push the dirty lines out. The rows of the framebuffer are not
// contiguous, so a part of a row has to be synced on its own; a band that
// covers the full width is one continuous block and needs fewer calls. The
// write back runs without interrupts, so it is split into parts: a long
// uninterruptible window starves the panel's interrupt and the picture
// starts to jitter under load.
void syncRegion(uint16_t* buffer, int32_t x, int32_t y, int32_t w, int32_t h) {
  if (!buffer || w <= 0 || h <= 0) return;
  constexpr int32_t kMaxRowsPerSync = 16;
  if (x <= 0 && w >= kScreenWidth) {
    for (int32_t row = y; row < y + h; row += kMaxRowsPerSync) {
      const int32_t rows = (y + h - row) < kMaxRowsPerSync
                               ? (y + h - row)
                               : kMaxRowsPerSync;
      uint16_t* first = buffer + static_cast<size_t>(row) * kScreenWidth;
      esp_cache_msync(first,
                      static_cast<size_t>(rows) * kScreenWidth * sizeof(uint16_t),
                      ESP_CACHE_MSYNC_FLAG_DIR_C2M |
                          ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    }
    return;
  }
  for (int32_t row = y; row < y + h; ++row) {
    uint16_t* line = buffer + static_cast<size_t>(row) * kScreenWidth + x;
    esp_cache_msync(line, static_cast<size_t>(w) * sizeof(uint16_t),
                    ESP_CACHE_MSYNC_FLAG_DIR_C2M |
                        ESP_CACHE_MSYNC_FLAG_UNALIGNED);
  }
}

void syncRegion(int32_t x, int32_t y, int32_t w, int32_t h) {
  syncRegion(g_framebuffer, x, y, w, h);
}

// The buffer the UI draws into next is the one the panel had until the last
// switch: it is free once the panel has taken the new one, at most a picture
// later. The full copy that stood here took about as long.
void waitForSwitch() {
  if (!g_switching) return;
  g_switching = false;
  if (!g_pictures_counted) return;
  const uint32_t started = millis();
  while (g_pictures_taken == g_taken_at_switch) {
    if (millis() - started > kSwitchTimeoutMs) {
      g_pictures_counted = false;
      Serial.println("[Device/BTT Panda Touch] The panel's pictures are not counted, drawing without waiting");
      return;
    }
    delay(1);
  }
}

// The start of a new frame: the drawn buffer is brought up to date with the
// picture on the glass before the first band is written into it.
void beginFrame() {
  // A page that follows the finger is drawn whole into the buffer it has.
  if (g_sliding) {
    g_frameOpen = true;
    return;
  }
  const uint8_t drawn = g_displayedBuffer == 0 ? 1 : 0;
  g_framebuffer = g_framebuffers[drawn];
  if (!g_framebuffer) return;
  waitForSwitch();
  // The drawn buffer gets what the last frame changed, so the areas that this
  // frame does not change keep their content.
  const uint16_t* shown = g_framebuffers[g_displayedBuffer];
  const FramePair::Area missing = g_pair.missing();
  if (shown && !missing.empty()) {
    for (int32_t row = missing.y; row < missing.y + missing.h; ++row) {
      const size_t at = static_cast<size_t>(row) * kScreenWidth + missing.x;
      memcpy(g_framebuffer + at, shown + at, static_cast<size_t>(missing.w) * sizeof(uint16_t));
    }
    syncRegion(g_framebuffer, missing.x, missing.y, missing.w, missing.h);
  }
  g_pair.caught_up();
  g_frameOpen = true;
}

bool writeTouchRegister(uint16_t reg, uint8_t value) {
  if (!g_touch_address) return false;
  Wire.beginTransmission(g_touch_address);
  Wire.write(static_cast<uint8_t>(reg >> 8));
  Wire.write(static_cast<uint8_t>(reg & 0xFF));
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool readTouchRegisters(uint16_t reg, uint8_t* data, size_t len) {
  if (!g_touch_address || !data || len == 0 || len > 32) return false;
  Wire.beginTransmission(g_touch_address);
  Wire.write(static_cast<uint8_t>(reg >> 8));
  Wire.write(static_cast<uint8_t>(reg & 0xFF));
  if (Wire.endTransmission(false) != 0) return false;
  const size_t received =
      Wire.requestFrom(static_cast<int>(g_touch_address), static_cast<int>(len));
  if (received != len) {
    while (Wire.available()) Wire.read();
    return false;
  }
  for (size_t i = 0; i < len; ++i) data[i] = Wire.read();
  return true;
}

bool initTouch() {
  if (g_touch_ready) return true;
  Wire.begin(kTouchSda, kTouchScl, kTouchFrequency);
  for (uint8_t address : {kTouchAddressPrimary, kTouchAddressAlternate}) {
    Wire.beginTransmission(address);
    if (Wire.endTransmission() != 0) continue;
    g_touch_address = address;
    break;
  }
  if (!g_touch_address) {
    Serial.println("[Device/BTT Panda Touch] Touch controller not found");
    return false;
  }

  // Reset the controller the way the GT900 datasheet asks for: the interrupt
  // line is pulled low while the reset line pulses.
  pinMode(kTouchInt, OUTPUT);
  digitalWrite(kTouchInt, LOW);
  pinMode(kTouchReset, OUTPUT);
  digitalWrite(kTouchReset, LOW);
  delay(20);
  digitalWrite(kTouchReset, HIGH);
  delay(10);
  pinMode(kTouchInt, INPUT);
  delay(120);

  uint8_t id[4] = {0, 0, 0, 0};
  readTouchRegisters(kTouchProductIdRegister, id, sizeof(id));
  Serial.printf("[Device/BTT Panda Touch] Touch controller at 0x%02X, id=%c%c%c%c\n",
                g_touch_address, id[0], id[1], id[2], id[3]);
  g_touch_ready = true;
  return true;
}

// The page that follows the finger (rgb_bounce_slide.h): the UI draws the new
// one into the buffer it always draws into, while the panel gets rows of both.
bool IRAM_ATTR onBounceEmpty(esp_lcd_panel_handle_t, void* buffer, int first_pixel, int bytes, void*) {
  return rgb_bounce_slide::fill(buffer, first_pixel, bytes);
}

bool IRAM_ATTR onFrameComplete(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t*, void*) {
  g_pictures_taken = g_pictures_taken + 1;
  rgb_readout::noteFrameEnd(static_cast<uint32_t>(esp_timer_get_time()));
  return rgb_bounce_slide::frame_done();
}

bool slideReady(PageWay) {
  return g_display_ready && !g_sliding && !g_frameOpen && !rgb_full_frames::active() && rgb_bounce_slide::ready();
}

bool beginSlide(PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge) {
  if (!slideReady(way)) return false;
  rgb_bounce_slide::Start start;
  start.from = g_displayedBuffer;
  start.way = way;
  start.flipped = (g_rotation & 0x02) != 0;
  start.head = head;
  start.strip = strip;
  start.background = background;
  start.edge = edge;
  if (!rgb_bounce_slide::begin(start)) return false;
  // Without a page that comes the UI goes on in the one on show; the next
  // frame after it starts from a copy of that (beginFrame).
  g_framebuffer = g_framebuffers[display_slide::only_pulled() ? g_displayedBuffer : g_displayedBuffer ^ 1U];
  g_sliding = true;
  return true;
}

// forward: the new page stays. Otherwise the old one shows again, and the UI
// draws it anew.
void endSlide(bool forward) {
  if (!g_sliding) return;
  g_sliding = false;
  if (forward && !display_slide::only_pulled()) g_displayedBuffer ^= 1U;
  rgb_bounce_slide::end(g_displayedBuffer);
  g_framebuffer = g_framebuffers[g_displayedBuffer ^ 1U];
  // What was drawn is shown or gone: the next frame starts from the glass.
  g_pair.unknown();
  g_switching = false;
  g_frameOpen = false;
}

// The camera's full screen has both framebuffers (rgb_full_frames.h). The UI
// starts from the glass again, like after a page.
void offerFullFrames() {
  rgb_full_frames::Panel full;
  full.handle = g_panel;
  full.framebuffers[0] = g_framebuffers[0];
  full.framebuffers[1] = g_framebuffers[1];
  full.width = kScreenWidth;
  full.height = kScreenHeight;
  full.take = [] {
    endSlide(true);
    g_frameOpen = false;
    return true;
  };
  full.shown = [] { return g_displayedBuffer; };
  full.shows = [](uint8_t framebuffer) {
    g_displayedBuffer = framebuffer;
    g_framebuffer = g_framebuffers[framebuffer ^ 1U];
    g_pair.unknown();
    g_switching = false;
  };
  full.quarters = [] { return g_rotation; };
  rgb_full_frames::offer(full);
}

// The pages are to go with the finger. False: a frame is being drawn.
bool startSlides() {
  if (g_frameOpen) return false;
  rgb_bounce_slide::Config slide;
  slide.panel = g_panel;
  slide.framebuffers[0] = g_framebuffers[0];
  slide.framebuffers[1] = g_framebuffers[1];
  slide.width = kScreenWidth;
  slide.height = kScreenHeight;
  slide.bounce_bytes = kScreenWidth * 20 * sizeof(uint16_t);
  slide.burst_bytes = 64;  // the driver's own when none is asked for
  if (rgb_bounce_slide::init(slide)) {
    display_slide::use(rgb_bounce_slide::engine(slideReady, beginSlide, endSlide, [] { return g_sliding; }));
  }
  return true;
}

bool initDisplay() {
  pinMode(kPanelReset, OUTPUT);
  digitalWrite(kPanelReset, LOW);
  delay(100);
  digitalWrite(kPanelReset, HIGH);
  delay(100);

  esp_lcd_rgb_panel_config_t config{};
  config.clk_src = LCD_CLK_SRC_DEFAULT;
  config.timings.pclk_hz = kPanelPclkHz;
  config.timings.h_res = kScreenWidth;
  config.timings.v_res = kScreenHeight;
  config.timings.hsync_pulse_width = 4;
  config.timings.hsync_back_porch = 8;
  config.timings.hsync_front_porch = 8;
  config.timings.vsync_pulse_width = 4;
  config.timings.vsync_back_porch = 16;
  config.timings.vsync_front_porch = 16;
  config.timings.flags.pclk_active_neg = true;
  config.data_width = 16;
  // IDF 6 names the 16-bit frame buffer by its color format (was
  // bits_per_pixel = 16).
  config.in_color_format = LCD_COLOR_FMT_RGB565;
  config.out_color_format = LCD_COLOR_FMT_RGB565;
  // Two framebuffers in PSRAM and a bounce buffer in DRAM: the ESP32-S3 in
  // this SDK build has no PSRAM XIP and 32-byte cache lines, so a DMA that
  // reads the PSRAM framebuffer directly loses its sync under load. The
  // driver copies every line into the bounce buffer and invalidates the CPU
  // cache while it does so. The second framebuffer lets the UI be drawn into
  // the buffer the panel does not read, so a redraw never tears.
  // 20 lines: the driver takes two of these buffers from internal RAM. With
  // 30 lines they were 96 KB, and since every S3 build keeps LVGL's draw code
  // in internal RAM (42 KB, v0.9.10) Wi-Fi and the tasks had no room left by
  // the Guition S3's measured numbers. 64 KB is what the Waveshare S3 7-inch
  // runs with, at the same pixel clock and blanking.
  config.num_fbs = 2;
  config.bounce_buffer_size_px = kScreenWidth * 20;
  config.flags.bb_invalidate_cache = true;
  config.flags.double_fb = true;
  config.hsync_gpio_num = GPIO_NUM_NC;
  config.vsync_gpio_num = GPIO_NUM_NC;
  config.de_gpio_num = static_cast<gpio_num_t>(kPanelDe);
  config.pclk_gpio_num = static_cast<gpio_num_t>(kPanelPclk);
  config.disp_gpio_num = GPIO_NUM_NC;
  for (int i = 0; i < 16; ++i) config.data_gpio_nums[i] = static_cast<gpio_num_t>(kPanelData[i]);
  config.flags.fb_in_psram = true;
  config.flags.no_fb = false;

  esp_err_t err = esp_lcd_new_rgb_panel(&config, &g_panel);
  if (err != ESP_OK) {
    Serial.printf("[Device/BTT Panda Touch] RGB panel failed: %s\n",
                  esp_err_to_name(err));
    return false;
  }
  esp_lcd_rgb_panel_event_callbacks_t callbacks{};
  callbacks.on_bounce_empty = onBounceEmpty;
  callbacks.on_frame_buf_complete = onFrameComplete;
  if (esp_lcd_rgb_panel_register_event_callbacks(g_panel, &callbacks, nullptr) != ESP_OK) {
    Serial.println("[Device/BTT Panda Touch] RGB callbacks failed, pages turn at once");
    g_pictures_counted = false;
  }
  err = esp_lcd_panel_reset(g_panel);
  if (err != ESP_OK) return false;
  err = esp_lcd_panel_init(g_panel);
  if (err != ESP_OK) {
    Serial.printf("[Device/BTT Panda Touch] RGB panel init failed: %s\n",
                  esp_err_to_name(err));
    return false;
  }
  // The panel keeps two framebuffers: the one it scans and the one the UI is
  // drawn into. Asking for more than the driver allocated writes out of
  // bounds.
  void* fb0 = nullptr;
  void* fb1 = nullptr;
  err = esp_lcd_rgb_panel_get_frame_buffer(g_panel, 2, &fb0, &fb1);
  if (err != ESP_OK || fb0 == nullptr || fb1 == nullptr) {
    Serial.printf("[Device/BTT Panda Touch] No framebuffer: %s\n",
                  esp_err_to_name(err));
    return false;
  }
  g_framebuffers[0] = static_cast<uint16_t*>(fb0);
  g_framebuffers[1] = static_cast<uint16_t*>(fb1);
  g_displayedBuffer = 0;
  // The panel scans the first buffer, the UI is drawn into the second one.
  g_framebuffer = g_framebuffers[1];
  memset(g_framebuffers[0], 0,
         static_cast<size_t>(kScreenWidth) * kScreenHeight * sizeof(uint16_t));
  memset(g_framebuffers[1], 0,
         static_cast<size_t>(kScreenWidth) * kScreenHeight * sizeof(uint16_t));
  syncRegion(g_framebuffers[0], 0, 0, kScreenWidth, kScreenHeight);
  syncRegion(g_framebuffers[1], 0, 0, kScreenWidth, kScreenHeight);
  g_display_ready = true;
  if (g_pictures_counted) {
    display_slide::offer(startSlides);
    offerFullFrames();
    // Settings are written while the pixel clock stands still. A frame's end is
    // told when its last rows go into a bounce buffer: two buffers of 20 rows
    // later the glass has them.
    constexpr uint32_t kLineClocks = kScreenWidth + 4 + 8 + 8;
    constexpr uint32_t kLines = kScreenHeight + 4 + 16 + 16;
    constexpr uint32_t kMhz = kPanelPclkHz / 1000000U;
    constexpr uint32_t kPeriodUs = kLineClocks * kLines / kMhz;
    // What a finger drags or scrolls keeps step with the panel (panel_clock.h).
    rgb_readout::setPanel(rgb_readout::bounce_lines(kLines, kScreenHeight, 20), kPeriodUs);
    rgb_pause::Panel panel;
    panel.frames = &g_pictures_taken;
    panel.stood = rgb_readout::stood;
    panel.period_us = kPeriodUs;
    panel.settle_us = 42U * kLineClocks / kMhz;
    panel.ready = [] {
      endSlide(true);
      return true;
    };
    panel.revive = [] {
      if (g_storage_write_depth) return false;
      endSlide(true);
      return rgb_stream::start_anew(g_panel) == ESP_OK;
    };
    rgb_pause::offer(panel);
  }
  Serial.printf("[Device/BTT Panda Touch] RGB panel up, %dx%d, pclk=%u MHz\n",
                kScreenWidth, kScreenHeight,
                static_cast<unsigned>(kPanelPclkHz / 1000000U));
  return true;
}

void ensureStorageLayout() {
  if (!g_littlefs_ready) return;
  LittleFS.mkdir("/_tile_grids");
  LittleFS.mkdir("/_tile_links");
}

}  // namespace

bool init() {
  Serial.println("[Device/BTT Panda Touch] Initialising board...");
  if (!initDisplay()) return false;
  backlightInit();
  if (!initTouch()) {
    Serial.println("[Device/BTT Panda Touch] Touch unavailable; continuing");
  }
  return true;
}

void update() {}

void displayPushPixels(int32_t x, int32_t y, int32_t w, int32_t h,
                       const uint16_t* data) {
  if (!g_display_ready || !g_framebuffer || !data || w <= 0 || h <= 0 || x < 0 || y < 0 ||
      x + w > kScreenWidth || y + h > kScreenHeight) {
    return;
  }
  if (!g_frameOpen) beginFrame();

  // Only the flip fits a physically landscape panel. Turned, an area lies at
  // the opposite place of the glass, as the touch point does.
  if (g_rotation & 0x02) {
    x = kScreenWidth - x - w;
    y = kScreenHeight - y - h;
    uint16_t* const last = g_framebuffer + static_cast<size_t>(y + h - 1) * kScreenWidth + x + w - 1;
    turned_copy::copy_180(last, kScreenWidth, data, w, h);
  } else {
    for (int32_t row = 0; row < h; ++row) {
      memcpy(g_framebuffer + static_cast<size_t>(y + row) * kScreenWidth + x,
             data + static_cast<size_t>(row) * w, static_cast<size_t>(w) * sizeof(uint16_t));
    }
  }
  syncRegion(g_framebuffer, x, y, w, h);
  // The next frame gets it from here (beginFrame).
  g_pair.draw(x, y, w, h);
}

void displayPushPixelsDMA(int32_t x, int32_t y, int32_t w, int32_t h,
                          const uint16_t* data) {
  displayPushPixels(x, y, w, h, data);
}

bool displayTryFullFramePreview(int32_t x, int32_t y, int32_t w, int32_t h,
                                int32_t source_stride,
                                const uint16_t* data, size_t data_size,
                                bool byte_swap) {
  (void)x;
  (void)y;
  (void)w;
  (void)h;
  (void)source_stride;
  (void)data;
  (void)data_size;
  (void)byte_swap;
  return false;
}

void displayWaitDMA() {}

// The panel scans one of the two framebuffers. The UI is drawn into the other
// one and this call presents it: the driver takes the drawn buffer as the new
// source and the panel reads it from the next frame on. The area that the
// last frame changed is copied from the shown buffer into the drawn one at
// the start of a frame, so the drawn buffer is always a complete picture
// without copying the whole screen every frame.
void displayWaitDisplay() {
  if (!g_display_ready || !g_panel) return;
  // The panel shows both pages; which one stays decides the finger.
  if (g_sliding) {
    g_frameOpen = false;
    return;
  }
  const uint8_t drawn = g_displayedBuffer == 0 ? 1 : 0;
  if (!g_framebuffers[drawn]) return;
  // A frame that drew nothing must not switch the panel: at boot the first
  // switch happens before the UI exists, and the panel would then read an
  // empty buffer while the UI is drawn into the other one.
  if (!g_pair.anything_drawn()) {
    g_frameOpen = false;
    return;
  }
  const esp_err_t err =
      esp_lcd_panel_draw_bitmap(g_panel, 0, 0, 1, 1, g_framebuffers[drawn]);
  if (err != ESP_OK) {
    Serial.printf("[Device/BTT Panda Touch] Buffer switch failed: %s\n",
                  esp_err_to_name(err));
    return;
  }
  // A frame that keeps step with the panel has to be here before a picture ends.
  if (frame_pace::g_active) frame_pace::g_lead.wrote(static_cast<uint32_t>(esp_timer_get_time()));
  // Counted after the switch: a picture that ended in between was the old one.
  g_taken_at_switch = g_pictures_taken;
  g_switching = true;
  g_pair.swapped();
  g_displayedBuffer = drawn;
  g_framebuffer = g_framebuffers[g_displayedBuffer == 0 ? 1 : 0];
  g_frameOpen = false;
}

// Every frame is already shown whole (displayWaitDisplay switches the
// buffers), so a full-screen change needs nothing armed: LVGL's normal path.
bool displayBeginAtomicFrame(const char* reason) {
  (void)reason;
  return false;
}

void displayFillScreen(uint16_t color) {
  if (!g_display_ready || !g_framebuffer) return;
  if (!g_frameOpen) beginFrame();
  for (int32_t row = 0; row < kScreenHeight; ++row) {
    uint16_t* line = g_framebuffer + static_cast<size_t>(row) * kScreenWidth;
    for (int32_t column = 0; column < kScreenWidth; ++column) line[column] = color;
  }
  syncRegion(g_framebuffer, 0, 0, kScreenWidth, kScreenHeight);
  g_pair.draw(0, 0, kScreenWidth, kScreenHeight);
}

void displaySetRotation(uint8_t rotation) {
  g_rotation = rotation & 0x03;
  if (g_rotation & 0x01) {
    // A quarter turn does not fit the landscape panel; keep the flip.
    g_rotation &= 0x02;
  }
}

void setBrightness(uint8_t value) {
  applyBrightness(value);
}

uint8_t getBrightness() {
  return g_brightness;
}

bool getTouch(int16_t& x, int16_t& y) {
  if (!g_touch_ready && !initTouch()) return false;

  const auto return_held_point = [&]() {
    if (!g_touch_active) return false;
    x = g_touch_x;
    y = g_touch_y;
    return true;
  };
  const auto return_held_or_fail_safe = [&]() {
    if (g_touch_error_streak < UINT8_MAX) ++g_touch_error_streak;
    if (!g_touch_active || g_touch_error_streak < kTouchErrorReleaseThreshold) {
      return return_held_point();
    }
    g_touch_active = false;
    g_touch_error_streak = 0;
    return false;
  };

  uint8_t status = 0;
  if (!readTouchRegisters(kTouchStatusRegister, &status, 1)) {
    return return_held_or_fail_safe();
  }
  g_touch_error_streak = 0;
  if ((status & 0x80) == 0) {
    // Bit 7 marks a new coordinate frame, not a finger on the glass.
    return return_held_point();
  }

  const uint8_t points = status & 0x0F;
  if (points == 0) {
    writeTouchRegister(kTouchStatusRegister, 0);
    g_touch_active = false;
    return false;
  }
  if (points > 5) {
    writeTouchRegister(kTouchStatusRegister, 0);
    return return_held_or_fail_safe();
  }

  uint8_t point[8] = {0};
  const bool read_ok =
      readTouchRegisters(kTouchPointRegister, point, sizeof(point));
  writeTouchRegister(kTouchStatusRegister, 0);
  if (!read_ok) {
    return return_held_or_fail_safe();
  }

  const uint16_t raw_x = static_cast<uint16_t>(point[0] | (point[1] << 8));
  const uint16_t raw_y = static_cast<uint16_t>(point[2] | (point[3] << 8));
  if (raw_x >= kScreenWidth || raw_y >= kScreenHeight) {
    return return_held_or_fail_safe();
  }

  int16_t mapped_x = static_cast<int16_t>(raw_x);
  int16_t mapped_y = static_cast<int16_t>(raw_y);
  if (g_rotation & 0x02) {
    mapped_x = static_cast<int16_t>(kScreenWidth - 1 - mapped_x);
    mapped_y = static_cast<int16_t>(kScreenHeight - 1 - mapped_y);
  }
  if (!g_touch_active) touch_direct_log::started(readTouchRegisters, raw_x, raw_y);
  g_touch_x = mapped_x;
  g_touch_y = mapped_y;
  g_touch_active = true;
  x = mapped_x;
  y = mapped_y;
  return true;
}

void displaySleep() {
  applyBrightness(0, false);
}

// Dark when the brightness is 0: waking from sleep shows nothing until the
// new picture is there (PowerManager::wakeFromDisplaySleep).
void displayWake() {
  applyBrightness(g_brightness, false);
}

void displayWakeDark() {
  applyBrightness(0, false);
}

void displayPowerSaveOn() {
  displaySleep();
}

void displayPowerSaveOff() {
  displayWake();
}


void prepareForRestart() {
  applyBrightness(0, false);
  displayFillScreen(0x0000);
  delay(20);
}

bool initSDCard() {
  // This board has no microSD slot.
  return false;
}

bool storageReady() {
  return g_littlefs_ready;
}

fs::FS& storageFS() {
  return LittleFS;
}

void storageWriteBegin() {
  if (g_storage_write_depth < UINT16_MAX) ++g_storage_write_depth;
  if (g_storage_write_depth != 1) return;
  // The main-flash write stops the PSRAM cache for a moment. Hide the short
  // stall behind a blanked backlight and resynchronise the RGB stream
  // afterwards.
  if (!g_display_ready) return;
  const bool blackout = g_backlight_ready && g_applied_brightness != 0;
  if (blackout) {
    g_storage_blackout_active = true;
    g_storage_restore_brightness = g_applied_brightness;
    applyBrightness(0, false);
    delay(20);
  }
}

void storageWriteEnd() {
  if (g_storage_write_depth == 0) return;
  --g_storage_write_depth;
  if (g_storage_write_depth != 0) return;

  const bool restart_required = g_storage_blackout_active;
  const uint8_t restore_brightness = g_storage_restore_brightness;
  g_storage_blackout_active = false;
  g_storage_restore_brightness = 0;

  if (restart_required && g_panel) {
    esp_lcd_rgb_panel_restart(g_panel);
  }
  if (restart_required) applyBrightness(restore_brightness, false);
}

bool sdReady() {
  return false;
}

fs::FS& sdFS() {
  return LittleFS;
}

bool suspendSDCardForNetworkTransition() {
  return false;
}

bool resumeSDCardAfterNetworkTransition() {
  return false;
}

bool initLittleFS() {
  if (g_littlefs_ready) return true;
  if (!LittleFS.begin(true, "/littlefs", 10, "spiffs")) {
    Serial.println("[Device/BTT Panda Touch] LittleFS mount failed");
    return false;
  }
  g_littlefs_ready = true;
  ensureStorageLayout();
  Serial.printf("[Device/BTT Panda Touch] LittleFS ready, total=%u, used=%u\n",
                static_cast<unsigned>(LittleFS.totalBytes()),
                static_cast<unsigned>(LittleFS.usedBytes()));
  return true;
}

void migrateStorageFromSD() {
  if (!initLittleFS() || LittleFS.exists("/_migrated")) return;
  ensureStorageLayout();
  File flag = LittleFS.open("/_migrated", FILE_WRITE);
  if (flag) {
    flag.print("1");
    flag.close();
  }
}

}  // namespace DeviceBTTPandaTouch

#endif  // defined(DEVICE_BTT_PANDA_TOUCH)
