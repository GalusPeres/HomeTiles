#include "src/devices/guition_jc1060f570c/device_guition_jc1060f570c.h"
#include "src/devices/device_select.h"

#if defined(DEVICE_GUITION_JC1060F570C)

#include <Arduino.h>
#include <LittleFS.h>
#include <SD_MMC.h>
#include <Wire.h>
#include <esp_cache.h>
#include <esp_err.h>
#include <esp_heap_caps.h>
#include <esp_lcd_panel_ops.h>
#include <esp_lcd_panel_rgb.h>
#include <esp_timer.h>

#include <algorithm>
#include <cstring>

#include "src/devices/common/display_slide.h"
#include "src/devices/common/full_frame_paint.h"
#include "src/devices/common/interrupt_time.h"
#include "src/devices/common/rgb_list_ring.h"
#include "src/devices/common/rgb_page_slide.h"
#include "src/devices/common/rgb_readout.h"
#include "src/devices/common/slide_start.h"
#include "src/devices/common/turned_copy.h"

namespace {

constexpr const char* kLogTag = "[Device/JC1060F570C]";

constexpr uint16_t kPanelWidth = 1024;
constexpr uint16_t kPanelHeight = 600;

// RGB panel wiring and timing from the vendor board-manager configuration
// (gen_board_device_config.c, display_lcd / generic_rgb).
constexpr int kPanelHsync = 44;
constexpr int kPanelVsync = 45;
constexpr int kPanelDe = 43;
constexpr int kPanelPclk = 40;
constexpr int kPanelData[16] = {36, 37, 38, 39, 46, 7,  35, 48,
                                49, 50, 51, 4,  5,  0,  1,  6};
#ifndef HOMETILES_JC1060F570C_PCLK_HZ
#define HOMETILES_JC1060F570C_PCLK_HZ 34000000UL
#endif
constexpr uint32_t kPanelPclkHz = HOMETILES_JC1060F570C_PCLK_HZ;
constexpr uint32_t kHsyncPulse = 24;
constexpr uint32_t kHsyncBackPorch = 160;
constexpr uint32_t kHsyncFrontPorch = 136;
constexpr uint32_t kVsyncPulse = 1;
constexpr uint32_t kVsyncBackPorch = 23;
constexpr uint32_t kVsyncFrontPorch = 11;
constexpr uint32_t kLineClocks = kPanelWidth + kHsyncPulse + kHsyncBackPorch + kHsyncFrontPorch;
constexpr uint32_t kFrameLines = kPanelHeight + kVsyncPulse + kVsyncBackPorch + kVsyncFrontPorch;
constexpr uint32_t kFramePeriodUs = kLineClocks * kFrameLines / (kPanelPclkHz / 1000000U);

constexpr size_t kFrameBytes = static_cast<size_t>(kPanelWidth) * kPanelHeight * sizeof(uint16_t);
// The JPEG decoder writes into it (the camera's full screen): whole cache lines.
constexpr size_t kFrameAlign = 128;

// Backlight: LEDC on GPIO52, 20 kHz, 10-bit, active-high (vendor config).
constexpr int kBacklightPin = 52;
constexpr uint32_t kBacklightFrequency = 20000;
constexpr uint8_t kBacklightResolution = 10;
constexpr uint16_t kBacklightMaxDuty = (1u << kBacklightResolution) - 1u;

// GT911 on the shared board I2C bus (SDA 2 / SCL 3), no reset/interrupt.
constexpr int kTouchSda = 2;
constexpr int kTouchScl = 3;
constexpr uint32_t kTouchFrequency = 400000;
constexpr uint32_t kTouchFallbackFrequency = 100000;
constexpr uint8_t kTouchAddressPrimary = 0x5D;
constexpr uint8_t kTouchAddressAlternate = 0x14;
constexpr uint16_t kTouchProductIdRegister = 0x8140;
constexpr uint16_t kTouchStatusRegister = 0x814E;
constexpr uint16_t kTouchPointRegister = 0x814F;
constexpr uint8_t kTouchErrorReleaseThreshold = 16;

// microSD: SDMMC slot 0, 4-bit, CLK 24, CMD 25, D0-D3 20-23, no LDO.
constexpr int kSdClk = 24;
constexpr int kSdCmd = 25;
constexpr int kSdD0 = 20;
constexpr int kSdD1 = 21;
constexpr int kSdD2 = 22;
constexpr int kSdD3 = 23;
constexpr uint32_t kSdRetryMs = 1500;

esp_lcd_panel_handle_t g_panel = nullptr;
uint16_t* g_framebuffer = nullptr;
// The screen's second picture, in PSRAM. While a page follows the finger it is
// the page that comes in, under the camera's full screen it keeps the UI. The
// driver only knows the framebuffer above. Taken when it is needed, and kept
// once the pages move.
uint16_t* g_second = nullptr;
bool g_slides = false;         // the pages move: g_second stays
bool g_sliding = false;
bool g_full_frames = false;    // the camera has the framebuffer
DRAM_ATTR volatile uint32_t g_vsync_us = 0;

bool g_display_ready = false;
bool g_backlight_ready = false;
bool g_touch_ready = false;
bool g_touch_init_failed = false;
bool g_littlefs_ready = false;
bool g_sd_available = false;
bool g_sd_init_attempted = false;
uint32_t g_sd_retry_tick_ms = 0;
uint8_t g_brightness = 160;  // until the settings are read
uint8_t g_rotation = DeviceGuitionJC1060F570C::kProfile.rotation_default;
uint8_t g_touch_address = 0;
bool g_touch_active = false;
int16_t g_touch_last_x = 0;
int16_t g_touch_last_y = 0;
uint8_t g_touch_error_streak = 0;

bool initBacklight() {
  if (g_backlight_ready) return true;
  pinMode(kBacklightPin, OUTPUT);
  digitalWrite(kBacklightPin, LOW);
  if (!ledcAttach(kBacklightPin, kBacklightFrequency, kBacklightResolution)) {
    Serial.printf("%s Backlight PWM init failed\n", kLogTag);
    return false;
  }
  ledcWrite(kBacklightPin, 0);
  g_backlight_ready = true;
  return true;
}

void applyBrightness(uint8_t value, bool remember = true) {
  if (remember) g_brightness = value;
  if (!g_backlight_ready && !initBacklight()) return;
  const uint32_t duty =
      (static_cast<uint32_t>(value) * kBacklightMaxDuty + 127u) / 255u;
  ledcWrite(kBacklightPin, duty);
}

bool IRAM_ATTR onFrameComplete(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t*, void*) {
  rgb_readout::noteFrameEnd(static_cast<uint32_t>(esp_timer_get_time()));
  return false;
}

// The interrupt at the end of a transfer comes on the ESP32-S31 only after
// something was drawn (ESP-IDF 6.1, the DMA's link switch), this one always.
bool IRAM_ATTR onVsync(esp_lcd_panel_handle_t, const esp_lcd_rgb_panel_event_data_t*, void*) {
  g_vsync_us = static_cast<uint32_t>(esp_timer_get_time());
  return rgb_page_slide::frame_done();
}

uint16_t* newPicture() {
  return static_cast<uint16_t*>(heap_caps_aligned_calloc(kFrameAlign, 1, kFrameBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
}

// What the CPU wrote, for the panel's DMA: whole rows of a picture.
bool writeBack(uint16_t* picture, int32_t first_row, int32_t rows) {
  return esp_cache_msync(picture + static_cast<size_t>(first_row) * kPanelWidth,
                         static_cast<size_t>(rows) * kPanelWidth * sizeof(uint16_t),
                         ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED) == ESP_OK;
}

// A drawn band into one of the two pictures, past the driver: it would point
// the DMA's list at its own framebuffer again.
void copyInto(uint16_t* picture, int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  const bool turned = (g_rotation & 0x03) == 2;
  const int32_t top = turned ? kPanelHeight - y - h : y;
  if (turned) {
    turned_copy::copy_180(picture + static_cast<size_t>(top + h) * kPanelWidth - 1 - x, kPanelWidth, data, w, h);
  } else {
    for (int32_t row = 0; row < h; ++row) {
      std::memcpy(picture + static_cast<size_t>(top + row) * kPanelWidth + x, data + static_cast<size_t>(row) * w,
                  static_cast<size_t>(w) * sizeof(uint16_t));
    }
  }
  writeBack(picture, top, h);
}

bool slideReady() {
  return g_slides && g_display_ready && !g_sliding && !g_full_frames && (g_rotation & 0x01) == 0 && rgb_page_slide::ready();
}

// The page that follows the finger (rgb_page_slide.h): the UI draws the new
// one into the second picture while the panel's DMA reads both.
bool beginSlide(PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge) {
  if (!slideReady()) return false;
  // A swipe right after another: the picture before may still leave from there.
  for (const uint32_t started = millis(); !rgb_page_slide::left();) {
    if (millis() - started > 3 * kFramePeriodUs / 1000U) return false;
    delay(1);
  }
  const bool flipped = (g_rotation & 0x03) == 2;
  // A list instead of a page: the second picture is not needed.
  if (const display_slide::ListWindow* window = display_slide::list_window()) {
    g_sliding = rgb_list_ring::begin({0, kPanelWidth, kPanelHeight, flipped}, *window);
    return g_sliding;
  }
  p4_dsi_slide::Panel panel;
  panel.width = kPanelWidth;
  panel.rows = kPanelHeight;
  panel.lies = true;
  panel.flipped = flipped;
  panel.head = head;
  if (!slide_start::paint(panel, way, head, strip, background, edge, g_second, g_framebuffer,
                          [](uint16_t* picture, const card_grow::Rect& at) { return writeBack(picture, at.y, at.h); })) {
    return false;
  }
  rgb_page_slide::Start start;
  start.from = 0;
  start.way = way;
  start.flipped = flipped;
  start.head = head;
  start.strip = strip;
  if (!rgb_page_slide::begin(start)) return false;
  g_sliding = true;
  return true;
}

// The panel goes back to the driver's framebuffer, which first gets the page
// that came in: the same picture on the screen. Nothing of it is read any more
// by then (rgb_page_slide::arrived()).
void endSlide(bool forward) {
  if (!g_sliding) return;
  if (forward && !display_slide::only_pulled()) {
    std::memcpy(g_framebuffer, g_second, kFrameBytes);
    writeBack(g_framebuffer, 0, kPanelHeight);
  }
  g_sliding = false;
  rgb_page_slide::end(false);
}

// Switched on in the settings. False: the camera has the framebuffer, later.
bool startSlides() {
  if (g_full_frames) return false;
  if (!g_second) g_second = newPicture();
  if (!g_second) {
    Serial.printf("%s The pages turn at once: no memory for a second picture\n", kLogTag);
    return true;
  }
  rgb_page_slide::Config config;
  config.framebuffers[0] = g_framebuffer;
  config.framebuffers[1] = g_second;
  config.width = kPanelWidth;
  config.height = kPanelHeight;
  config.period_us = kFramePeriodUs;
  if (!rgb_page_slide::init(config, 0)) {
    heap_caps_free(g_second);
    g_second = nullptr;
    return true;
  }
  g_slides = true;
  display_slide::use({[](PageWay) { return slideReady(); }, beginSlide, rgb_page_slide::follow, rgb_page_slide::open,
                      rgb_page_slide::settle, rgb_page_slide::arrived, endSlide, [] { return g_sliding; },
                      [](uint32_t& pictures, uint32_t& longest_us, uint32_t& late) {
                        const rgb_page_slide::Report report = rgb_page_slide::report();
                        pictures = report.pictures;
                        longest_us = report.longest_us;
                        late = report.late;
                      },
                      rgb_list_ring::service, nullptr, true});
  return true;
}

bool initDisplay() {
  if (g_display_ready) return true;
  g_framebuffer = newPicture();
  if (!g_framebuffer) {
    Serial.printf("%s No PSRAM for the framebuffer\n", kLogTag);
    return false;
  }

  esp_lcd_rgb_panel_config_t config{};
  config.clk_src = LCD_CLK_SRC_DEFAULT;
  config.timings.pclk_hz = kPanelPclkHz;
  config.timings.h_res = kPanelWidth;
  config.timings.v_res = kPanelHeight;
  config.timings.hsync_pulse_width = kHsyncPulse;
  config.timings.hsync_back_porch = kHsyncBackPorch;
  config.timings.hsync_front_porch = kHsyncFrontPorch;
  config.timings.vsync_pulse_width = kVsyncPulse;
  config.timings.vsync_back_porch = kVsyncBackPorch;
  config.timings.vsync_front_porch = kVsyncFrontPorch;
  config.timings.flags.pclk_active_neg = 1;
  config.data_width = 16;
  config.in_color_format = LCD_COLOR_FMT_RGB565;
  config.out_color_format = LCD_COLOR_FMT_RGB565;
  // HomeTiles pushes partial bands, so keep one persistent framebuffer that
  // the bands are copied into (no full-frame swapping). It is the driver's
  // only one also while pages move: they get the DMA's lists for that time.
  config.num_fbs = 1;
  config.user_fbs[0] = g_framebuffer;
  config.bounce_buffer_size_px = 0;
  config.dma_burst_size = 64;
  config.hsync_gpio_num = static_cast<gpio_num_t>(kPanelHsync);
  config.vsync_gpio_num = static_cast<gpio_num_t>(kPanelVsync);
  config.de_gpio_num = static_cast<gpio_num_t>(kPanelDe);
  config.pclk_gpio_num = static_cast<gpio_num_t>(kPanelPclk);
  config.disp_gpio_num = GPIO_NUM_NC;
  for (int i = 0; i < 16; ++i) config.data_gpio_nums[i] = static_cast<gpio_num_t>(kPanelData[i]);
  config.flags.fb_in_psram = 1;

  esp_err_t err = esp_lcd_new_rgb_panel(&config, &g_panel);
  if (err == ESP_OK) {
    esp_lcd_rgb_panel_event_callbacks_t callbacks{};
    callbacks.on_vsync = onVsync;
    callbacks.on_frame_buf_complete = onFrameComplete;
    // Without it the UI writes at once, as before.
    if (esp_lcd_rgb_panel_register_event_callbacks(g_panel, &callbacks, nullptr) == ESP_OK) {
      rgb_readout::setPanel({kFrameLines, kFrameLines - kPanelHeight},
                            kFramePeriodUs);
    }
    err = esp_lcd_panel_reset(g_panel);
  }
  if (err == ESP_OK) err = esp_lcd_panel_init(g_panel);
  if (err != ESP_OK) {
    Serial.printf("%s RGB panel init failed: %s (0x%X)\n", kLogTag,
                  esp_err_to_name(err), static_cast<unsigned>(err));
    return false;
  }
  esp_lcd_panel_disp_on_off(g_panel, true);
  g_display_ready = true;
  DeviceGuitionJC1060F570C::displayFillScreen(0x0000);
  Serial.printf("%s Display ready, %ux%u RGB565, PCLK=%u MHz, PSRAM free=%u KB\n",
                kLogTag, kPanelWidth, kPanelHeight,
                static_cast<unsigned>(kPanelPclkHz / 1000000U),
                static_cast<unsigned>(
                    heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  return true;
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
  const size_t received = Wire.requestFrom(
      static_cast<int>(g_touch_address), static_cast<int>(len));
  if (received != len) {
    while (Wire.available()) Wire.read();
    return false;
  }
  for (size_t i = 0; i < len; ++i) data[i] = static_cast<uint8_t>(Wire.read());
  return true;
}

bool probeTouchAddress(uint8_t address) {
  Wire.beginTransmission(address);
  if (Wire.endTransmission() != 0) return false;
  g_touch_address = address;
  uint8_t product_id[4] = {};
  if (!readTouchRegisters(kTouchProductIdRegister, product_id,
                          sizeof(product_id))) {
    g_touch_address = 0;
    return false;
  }
  Serial.printf("%s GT911 at 0x%02X, id=%c%c%c%c\n", kLogTag, address,
                product_id[0], product_id[1], product_id[2], product_id[3]);
  return true;
}

bool probeTouchAtFrequency(uint32_t frequency) {
  Wire.end();
  Wire.begin(kTouchSda, kTouchScl, frequency);
  delay(20);
  return probeTouchAddress(kTouchAddressPrimary) ||
         probeTouchAddress(kTouchAddressAlternate);
}

bool initTouch() {
  if (g_touch_ready) return true;
  if (g_touch_init_failed) return false;
  if (!probeTouchAtFrequency(kTouchFrequency) &&
      !probeTouchAtFrequency(kTouchFallbackFrequency)) {
    Serial.printf("%s GT911 not found at 0x5D/0x14\n", kLogTag);
    g_touch_init_failed = true;
    return false;
  }
  writeTouchRegister(kTouchStatusRegister, 0);
  g_touch_active = false;
  g_touch_ready = true;
  return true;
}

void mapTouch(uint16_t raw_x, uint16_t raw_y, int16_t& x, int16_t& y) {
  constexpr int16_t kMaxX = kPanelWidth - 1;
  constexpr int16_t kMaxY = kPanelHeight - 1;
  if ((g_rotation & 0x03) == 2) {
    x = kMaxX - static_cast<int16_t>(raw_x);
    y = kMaxY - static_cast<int16_t>(raw_y);
  } else {
    x = static_cast<int16_t>(raw_x);
    y = static_cast<int16_t>(raw_y);
  }
  x = std::max<int16_t>(0, std::min<int16_t>(kMaxX, x));
  y = std::max<int16_t>(0, std::min<int16_t>(kMaxY, y));
}

void ensureStorageLayout() {
  if (!g_littlefs_ready) return;
  LittleFS.mkdir("/_tile_grids");
  LittleFS.mkdir("/_tile_links");
}

bool copyFile(fs::FS& src_fs, fs::FS& dst_fs, const char* path) {
  File src = src_fs.open(path, FILE_READ);
  if (!src) return false;
  File dst = dst_fs.open(path, FILE_WRITE);
  if (!dst) {
    src.close();
    return false;
  }
  uint8_t buffer[512];
  while (src.available()) {
    const size_t count = src.read(buffer, sizeof(buffer));
    if (!count || dst.write(buffer, count) != count) break;
  }
  dst.close();
  src.close();
  return true;
}

void copyDirectory(fs::FS& src_fs, fs::FS& dst_fs, const char* dir_path) {
  File dir = src_fs.open(dir_path);
  if (!dir || !dir.isDirectory()) return;
  dst_fs.mkdir(dir_path);
  File entry = dir.openNextFile();
  while (entry) {
    const String path = String(dir_path) + "/" + entry.name();
    const bool directory = entry.isDirectory();
    entry.close();
    if (directory) {
      copyDirectory(src_fs, dst_fs, path.c_str());
    } else if (copyFile(src_fs, dst_fs, path.c_str())) {
      Serial.printf("[Storage] Migrated: %s\n", path.c_str());
    }
    entry = dir.openNextFile();
  }
  dir.close();
}

}  // namespace

bool DeviceGuitionJC1060F570C::init() {
  Serial.printf("%s Initialising board...\n", kLogTag);
  if (!psramFound()) {
    Serial.printf("%s ERROR: PSRAM not detected\n", kLogTag);
    return false;
  }
  Serial.printf("%s Flash=%u MB, PSRAM=%u MB\n", kLogTag,
                static_cast<unsigned>(ESP.getFlashChipSize() / (1024 * 1024)),
                static_cast<unsigned>(ESP.getPsramSize() / (1024 * 1024)));

  if (!initBacklight()) return false;
  applyBrightness(0, false);
  if (!initLittleFS()) return false;
  if (!initDisplay()) return false;
  if (!initTouch()) {
    Serial.printf("%s Touch unavailable; continuing\n", kLogTag);
  }
  return true;
}

void DeviceGuitionJC1060F570C::update() {
  // Once the LVGL band has its memory (display_manager.cpp).
  static bool offered = false;
  if (offered || !g_display_ready) return;
  offered = true;
  display_slide::offer(startSlides);
}

void DeviceGuitionJC1060F570C::displayPushPixels(int32_t x, int32_t y,
                                                 int32_t w, int32_t h,
                                                 const uint16_t* data) {
  if (!g_display_ready || !g_panel || !data || w <= 0 || h <= 0 || x < 0 || y < 0 ||
      x + w > kPanelWidth || y + h > kPanelHeight) {
    return;
  }
  if (g_full_frames || g_sliding) {
    // The UI's picture is the kept one, the page that comes in, or, without
    // such a page, the one that gives way.
    copyInto(g_full_frames || !display_slide::only_pulled() ? g_second : g_framebuffer, x, y, w, h, data);
    return;
  }
  const bool turned = (g_rotation & 0x03) == 2;
  const int32_t py = turned ? kPanelHeight - y - h : y;
  // The graph's cursor under a finger goes in whole, between two passes of the
  // read-out (rgb_readout.h).
  rgb_readout::beforeWrite(py, h, w * h);
  const uint32_t started_us = micros();
  if (!turned) {
    esp_lcd_panel_draw_bitmap(g_panel, x, y, x + w, y + h, data);
    rgb_readout::afterWrite(w * h, micros() - started_us);
    return;
  }
  // 180 degrees: the area lies at the opposite place, copied there directly.
  // Drawing the framebuffer onto itself only writes back the CPU cache.
  const int32_t px = kPanelWidth - x - w;
  turned_copy::copy_180(g_framebuffer + static_cast<size_t>(py + h - 1) * kPanelWidth + px + w - 1,
                        kPanelWidth, data, w, h);
  esp_lcd_panel_draw_bitmap(g_panel, px, py, px + w, py + h, g_framebuffer);
  rgb_readout::afterWrite(w * h, micros() - started_us);
}

void DeviceGuitionJC1060F570C::displayPushPixelsDMA(int32_t x, int32_t y,
                                                    int32_t w, int32_t h,
                                                    const uint16_t* data) {
  displayPushPixels(x, y, w, h, data);
}

bool DeviceGuitionJC1060F570C::displayTryFullFramePreview(
    int32_t, int32_t, int32_t, int32_t, int32_t, const uint16_t*, size_t,
    bool) {
  return false;
}

// The camera's full screen (#65): the JPEG decoder writes whole blocks of 16
// rows, so the frames are 592 high in the middle of the 600.
namespace {
constexpr int32_t kFullRows = kPanelHeight / 16 * 16;
constexpr int32_t kFullTop = (kPanelHeight - kFullRows) / 2;
static_assert(kFullTop * kPanelWidth * sizeof(uint16_t) % kFrameAlign == 0, "the decoder writes whole cache lines");
// A frame that has just begun: the decoder is faster than the panel reads and
// stays ahead of it.
constexpr uint32_t kFrameBegunUs = 800;
// Above and below them the framebuffer is black.
bool g_full_beside_black = false;
}  // namespace

bool DeviceGuitionJC1060F570C::displayFullFrameInfo(uint16_t& width, uint16_t& height, uint16_t& turn_cw) {
  if (!g_display_ready) return false;
  width = kPanelWidth;
  height = kFullRows;
  turn_cw = (g_rotation & 0x03) == 2 ? 180 : 0;
  return true;
}

bool DeviceGuitionJC1060F570C::displayBeginFullFrames() {
  if (!g_display_ready) return false;
  if (g_full_frames) return true;
  endSlide(true);
  if (!g_second) g_second = newPicture();
  if (!g_second) {
    Serial.printf("%s Full screen: no memory for the UI's copy\n", kLogTag);
    return false;
  }
  for (const uint32_t started = millis(); !rgb_page_slide::left() && millis() - started < 100;) delay(1);
  std::memcpy(g_second, g_framebuffer, kFrameBytes);
  writeBack(g_second, 0, kPanelHeight);
  // Black where the UI may not stay until the first full frame.
  const bool black = !full_frame_paint::keep();
  if (black) {
    std::memset(g_framebuffer, 0, kFrameBytes);
    writeBack(g_framebuffer, 0, kPanelHeight);
  }
  g_full_beside_black = black;
  g_full_frames = true;
  Serial.printf("%s Full screen: UI kept, %s\n", kLogTag, black ? "screen black" : "on screen until the first frame");
  return true;
}

uint16_t* DeviceGuitionJC1060F570C::displayAcquireFullFrame(size_t& bytes) {
  bytes = 0;
  if (!g_full_frames) return nullptr;
  // From a picture's start on, or the one on the screen shows two frames.
  const uint32_t gone_us = since_us(g_vsync_us);
  if (gone_us > kFrameBegunUs && gone_us < kFramePeriodUs) {
    const uint32_t wait_us = kFramePeriodUs - gone_us;
    if (wait_us > 2000) delay(wait_us / 1000 - 1);
    for (const uint32_t started = micros(); since_us(g_vsync_us) > kFrameBegunUs && micros() - started < 3000;) delayMicroseconds(50);
  }
  if (!g_full_beside_black) {
    // The rows the frames do not cover still show the UI.
    constexpr int32_t kBottom = kFullTop + kFullRows;
    constexpr int32_t kBelow = kPanelHeight - kBottom;
    std::memset(g_framebuffer, 0, static_cast<size_t>(kFullTop) * kPanelWidth * sizeof(uint16_t));
    std::memset(g_framebuffer + static_cast<size_t>(kBottom) * kPanelWidth, 0,
                static_cast<size_t>(kBelow) * kPanelWidth * sizeof(uint16_t));
    writeBack(g_framebuffer, 0, kFullTop);
    writeBack(g_framebuffer, kBottom, kBelow);
    g_full_beside_black = true;
  }
  bytes = static_cast<size_t>(kFullRows) * kPanelWidth * sizeof(uint16_t);
  return g_framebuffer + static_cast<size_t>(kFullTop) * kPanelWidth;
}

bool DeviceGuitionJC1060F570C::displaySubmitFullFrame() { return g_full_frames; }

void DeviceGuitionJC1060F570C::displayEndFullFrames() {
  if (!g_full_frames) return;
  g_full_frames = false;
  full_frame_paint::into(g_second);
  std::memcpy(g_framebuffer, g_second, kFrameBytes);
  writeBack(g_framebuffer, 0, kPanelHeight);
  if (!g_slides) {
    heap_caps_free(g_second);
    g_second = nullptr;
  }
  Serial.printf("%s Full screen ended: UI back\n", kLogTag);
}

void DeviceGuitionJC1060F570C::displayWaitDMA() {}

void DeviceGuitionJC1060F570C::displayFillScreen(uint16_t color) {
  if (!g_display_ready || !g_framebuffer) return;
  displayEndFullFrames();
  endSlide(true);
  const size_t pixels = static_cast<size_t>(kPanelWidth) * kPanelHeight;
  std::fill(g_framebuffer, g_framebuffer + pixels, color);
  // Drawing the framebuffer onto itself only writes back the CPU cache.
  esp_lcd_panel_draw_bitmap(g_panel, 0, 0, kPanelWidth, kPanelHeight,
                            g_framebuffer);
}

void DeviceGuitionJC1060F570C::displaySetRotation(uint8_t rotation) {
  endSlide(true);
  g_rotation = rotation & 0x03;
}

void DeviceGuitionJC1060F570C::setBrightness(uint8_t value) {
  applyBrightness(value);
}

uint8_t DeviceGuitionJC1060F570C::getBrightness() { return g_brightness; }

bool DeviceGuitionJC1060F570C::getTouch(int16_t& x, int16_t& y) {
  if (!g_touch_ready && !initTouch()) return false;

  const auto held_or_release = [&]() {
    if (g_touch_error_streak < UINT8_MAX) ++g_touch_error_streak;
    if (!g_touch_active) return false;
    if (g_touch_error_streak >= kTouchErrorReleaseThreshold) {
      g_touch_active = false;
      return false;
    }
    x = g_touch_last_x;
    y = g_touch_last_y;
    return true;
  };

  uint8_t status = 0;
  if (!readTouchRegisters(kTouchStatusRegister, &status, 1)) {
    return held_or_release();
  }
  if ((status & 0x80) == 0) {
    // No new frame yet: keep the previous contact state.
    if (!g_touch_active) return false;
    x = g_touch_last_x;
    y = g_touch_last_y;
    return true;
  }
  const uint8_t points = status & 0x0F;
  if (points == 0 || points > 5) {
    writeTouchRegister(kTouchStatusRegister, 0);
    g_touch_active = false;
    g_touch_error_streak = 0;
    return false;
  }
  uint8_t point[8] = {};
  const bool read_ok =
      readTouchRegisters(kTouchPointRegister, point, sizeof(point));
  writeTouchRegister(kTouchStatusRegister, 0);
  if (!read_ok) return held_or_release();

  const uint16_t raw_x = static_cast<uint16_t>(point[1] | (point[2] << 8));
  const uint16_t raw_y = static_cast<uint16_t>(point[3] | (point[4] << 8));
  if (raw_x >= kPanelWidth || raw_y >= kPanelHeight) return held_or_release();

  g_touch_error_streak = 0;
  mapTouch(raw_x, raw_y, x, y);
  g_touch_last_x = x;
  g_touch_last_y = y;
  g_touch_active = true;
  return true;
}

void DeviceGuitionJC1060F570C::displaySleep() { applyBrightness(0, false); }

// Dark when the brightness is 0: waking from sleep shows nothing until the
// new picture is there (PowerManager::wakeFromDisplaySleep).
void DeviceGuitionJC1060F570C::displayWake() {
  applyBrightness(g_brightness, false);
}

void DeviceGuitionJC1060F570C::displayWakeDark() { applyBrightness(0, false); }

void DeviceGuitionJC1060F570C::displayPowerSaveOn() { displaySleep(); }

void DeviceGuitionJC1060F570C::displayPowerSaveOff() { displayWake(); }

void DeviceGuitionJC1060F570C::displayWaitDisplay() {}

void DeviceGuitionJC1060F570C::prepareForRestart() {
  applyBrightness(0, false);
  displayFillScreen(0x0000);
  if (g_sd_available) {
    SD_MMC.end();
    g_sd_available = false;
  }
  delay(20);
}

bool DeviceGuitionJC1060F570C::initSDCard() {
  if (g_sd_available && SD_MMC.cardType() != CARD_NONE) return true;
  const uint32_t now = millis();
  if (g_sd_init_attempted && (now - g_sd_retry_tick_ms) < kSdRetryMs) {
    return false;
  }
  g_sd_init_attempted = true;
  g_sd_retry_tick_ms = now;
  SD_MMC.end();

  if (!SD_MMC.setPins(kSdClk, kSdCmd, kSdD0, kSdD1, kSdD2, kSdD3)) {
    Serial.printf("%s SD pin assignment failed\n", kLogTag);
    return false;
  }
  if (!SD_MMC.begin("/sdcard", false, false, SDMMC_FREQ_DEFAULT, 5)) {
    g_sd_available = false;
    Serial.printf("%s SD card mount failed\n", kLogTag);
    return false;
  }
  if (SD_MMC.cardType() == CARD_NONE) {
    SD_MMC.end();
    g_sd_available = false;
    Serial.printf("%s SD card absent\n", kLogTag);
    return false;
  }
  g_sd_available = true;
  Serial.printf("%s SD card OK, size=%llu MB\n", kLogTag,
                static_cast<unsigned long long>(SD_MMC.cardSize() /
                                                (1024ULL * 1024ULL)));
  return true;
}

bool DeviceGuitionJC1060F570C::storageReady() { return g_littlefs_ready; }

fs::FS& DeviceGuitionJC1060F570C::storageFS() { return LittleFS; }

bool DeviceGuitionJC1060F570C::sdReady() {
  return g_sd_available && SD_MMC.cardType() != CARD_NONE;
}

fs::FS& DeviceGuitionJC1060F570C::sdFS() { return SD_MMC; }

bool DeviceGuitionJC1060F570C::suspendSDCardForNetworkTransition() {
  // Native Wi-Fi does not share a bus with the SD card.
  return false;
}

bool DeviceGuitionJC1060F570C::resumeSDCardAfterNetworkTransition() {
  return initSDCard();
}

bool DeviceGuitionJC1060F570C::initLittleFS() {
  if (g_littlefs_ready) return true;
  if (!LittleFS.begin(true, "/littlefs", 10, "spiffs")) {
    Serial.printf("%s LittleFS mount failed\n", kLogTag);
    return false;
  }
  g_littlefs_ready = true;
  ensureStorageLayout();
  Serial.printf("%s LittleFS ready, total=%u, used=%u\n", kLogTag,
                static_cast<unsigned>(LittleFS.totalBytes()),
                static_cast<unsigned>(LittleFS.usedBytes()));
  return true;
}

void DeviceGuitionJC1060F570C::migrateStorageFromSD() {
  if (!initLittleFS() || LittleFS.exists("/_migrated")) return;
  const bool have_sd = initSDCard();
  ensureStorageLayout();
  if (have_sd) {
    Serial.println("[Storage] Migrating data from SD to LittleFS...");
    copyDirectory(SD_MMC, LittleFS, "/_tile_grids");
    copyDirectory(SD_MMC, LittleFS, "/_tile_links");
    Serial.println("[Storage] Migration complete");
  } else {
    Serial.println("[Storage] No SD card, starting fresh");
  }
  File flag = LittleFS.open("/_migrated", FILE_WRITE);
  if (flag) {
    flag.print("1");
    flag.close();
  }
}

#endif  // defined(DEVICE_GUITION_JC1060F570C)
