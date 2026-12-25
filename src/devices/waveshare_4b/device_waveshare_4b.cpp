#include "src/devices/waveshare_4b/device_waveshare_4b.h"

#include "src/devices/device_select.h"

#if defined(DEVICE_WAVESHARE_4B)

#include <Arduino_GFX_Library.h>
#include <LittleFS.h>
#include <driver/gpio.h>
#include <driver/ledc.h>
#include <esp_cache.h>
#include <esp_err.h>
#include <esp_heap_caps.h>
#include <esp_ldo_regulator.h>
#include <string.h>

#include "src/devices/common/full_frame_paint.h"
#include "src/devices/common/p4_dsi_readout.h"
#include "src/devices/common/p4_dsi_slide_engine.h"
#include "src/devices/common/p4_dsi_ui_ppa.h"
#include "src/devices/page_slide_select.h"
#include "src/devices/waveshare_4b/dsi_display.h"
#include "src/devices/waveshare_4b/panel_probe.h"
#include "src/devices/waveshare_4b/waveshare_sdmmc.h"
#include "src/devices/waveshare_4b/vendor/displays_config.h"
#include "src/devices/waveshare_4b/vendor/gt911.h"

namespace {

constexpr gpio_num_t kBacklightPin = GPIO_NUM_26;
constexpr ledc_channel_t kBacklightChannel = LEDC_CHANNEL_0;
constexpr ledc_timer_t kBacklightTimer = LEDC_TIMER_1;
constexpr uint32_t kBacklightFreq = 5000;
constexpr ledc_timer_bit_t kBacklightBits = LEDC_TIMER_10_BIT;
constexpr bool kBacklightActiveLow = true;
constexpr int kMipiPhyLdoChannel = 3;
constexpr int kMipiPhyLdoVoltageMv = 2500;
constexpr int kPanelPowerLdoChannel = 4;
constexpr int kPanelPowerLdoVoltageMv = 3300;

// Timings and init table of the fitted panel (ST7703 or JD9365DA).
const DisplayConfig* g_panel_cfg = &SCREEN_DEFAULT;
DeviceWaveshare4B::DsiDisplay* g_gfx = nullptr;
esp_lcd_touch_handle_t g_touch = nullptr;
i2c_master_bus_handle_t g_i2c_bus = nullptr;
esp_ldo_channel_handle_t g_panel_power_ldo = nullptr;

uint8_t g_brightness = 150;
bool g_backlight_ready = false;
bool g_panel_power_cycled = false;
bool g_sd_init_attempted = false;
bool g_sd_available = false;
uint32_t g_sd_retry_tick_ms = 0;
bool g_littlefs_ready = false;
// Camera full screen (#65): the UI kept while the frames own the framebuffer.
uint16_t* g_full_ui_copy = nullptr;
bool g_full_active = false;
// Byte-swapped camera frames in native order for a turned panel (#155); kept
// while the stream runs, freed when it ends.
uint16_t* g_turn_copy = nullptr;
size_t g_turn_copy_bytes = 0;
bool g_turn_copy_failure_logged = false;

void apply_backlight(uint8_t value);

// The wide bands of a frame are copied by the PPA while LVGL walks the next
// band, as on every other P4 board (p4_dsi_ui_ppa.h, user 2026-12-15).
// Everything else stays Arduino_GFX's CPU copy: narrow areas, the last band
// of a frame and whatever the engine does not take.
p4_dsi_ui_ppa::Client g_ui_ppa("Waveshare4B");

// The framebuffer Arduino_GFX draws into right now: the shown one, or the
// hidden one of a frame drawn out of sight. None while camera frames own it.
uint16_t* band_framebuffer() {
  return g_gfx && !g_full_active ? g_gfx->getFramebuffer() : nullptr;
}

uint8_t band_quarter_turns() {
  return g_gfx ? static_cast<uint8_t>(g_gfx->getRotation() & 0x03) : 0;
}

// The engine wrote the framebuffer's memory: the CPU cache gives up its
// lines for those rows, or a stale line would be written back over them.
// Arduino_GFX writes its own copies back at once, so no line here is dirty.
bool band_written(int32_t x, int32_t y, int32_t w, int32_t h) {
  uint16_t* framebuffer = g_gfx ? g_gfx->getFramebuffer() : nullptr;
  if (!framebuffer || w <= 0 || h <= 0) return false;
  constexpr uintptr_t kCacheLine = 64;
  const uintptr_t first = reinterpret_cast<uintptr_t>(
      framebuffer + static_cast<size_t>(y) * display_cfg.width + x);
  const uintptr_t last = first +
      (static_cast<size_t>(h - 1) * display_cfg.width + w) * sizeof(uint16_t);
  const uintptr_t start = first & ~(kCacheLine - 1);
  const uintptr_t end = (last + kCacheLine - 1) & ~(kCacheLine - 1);
  return esp_cache_msync(reinterpret_cast<void*>(start), end - start,
                         ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE |
                             ESP_CACHE_MSYNC_FLAG_TYPE_DATA) == ESP_OK;
}

void hold_panel_reset_low() {
  if (display_cfg.lcd_rst < 0) {
    return;
  }

  const gpio_num_t rst_pin = static_cast<gpio_num_t>(display_cfg.lcd_rst);
  gpio_set_direction(rst_pin, GPIO_MODE_OUTPUT);
  gpio_set_level(rst_pin, 0);
}

void pulse_panel_reset() {
  if (display_cfg.lcd_rst < 0) {
    return;
  }

  const gpio_num_t rst_pin = static_cast<gpio_num_t>(display_cfg.lcd_rst);
  gpio_set_direction(rst_pin, GPIO_MODE_OUTPUT);
  gpio_set_level(rst_pin, 0);
  gpio_hold_dis(rst_pin);
  delay(120);
  gpio_set_level(rst_pin, 1);
  delay(300);
}

bool acquire_panel_power() {
  if (!g_panel_power_ldo) {
    esp_ldo_channel_config_t ldo_cfg = {};
    ldo_cfg.chan_id = kPanelPowerLdoChannel;
    ldo_cfg.voltage_mv = kPanelPowerLdoVoltageMv;
    const esp_err_t err = esp_ldo_acquire_channel(&ldo_cfg, &g_panel_power_ldo);
    if (err != ESP_OK) {
      Serial.printf("[Device/Waveshare4B] Panel LDO init failed: %s (0x%x)\n",
                    esp_err_to_name(err),
                    static_cast<unsigned>(err));
      return false;
    }
    Serial.println("[Device/Waveshare4B] Panel LDO OK");
  }
  return true;
}

bool power_cycle_mipi_phy() {
  esp_ldo_channel_handle_t phy_ldo = nullptr;
  esp_ldo_channel_config_t ldo_cfg = {};
  ldo_cfg.chan_id = kMipiPhyLdoChannel;
  ldo_cfg.voltage_mv = kMipiPhyLdoVoltageMv;

  const esp_err_t acquire_err = esp_ldo_acquire_channel(&ldo_cfg, &phy_ldo);
  if (acquire_err != ESP_OK) {
    Serial.printf("[Device/Waveshare4B] MIPI PHY LDO cycle skipped: %s (0x%x)\n",
                  esp_err_to_name(acquire_err),
                  static_cast<unsigned>(acquire_err));
    return false;
  }

  Serial.println("[Device/Waveshare4B] MIPI PHY power cycle");
  const esp_err_t release_err = esp_ldo_release_channel(phy_ldo);
  if (release_err != ESP_OK) {
    Serial.printf("[Device/Waveshare4B] MIPI PHY LDO release failed: %s (0x%x)\n",
                  esp_err_to_name(release_err),
                  static_cast<unsigned>(release_err));
    return false;
  }

  delay(150);
  return true;
}

bool power_cycle_panel() {
  hold_panel_reset_low();
  apply_backlight(0);

  if (!acquire_panel_power()) {
    return false;
  }

  Serial.println("[Device/Waveshare4B] Panel power cycle");
  const esp_err_t release_err = esp_ldo_release_channel(g_panel_power_ldo);
  if (release_err != ESP_OK) {
    Serial.printf("[Device/Waveshare4B] Panel LDO release failed: %s (0x%x)\n",
                  esp_err_to_name(release_err),
                  static_cast<unsigned>(release_err));
  }
  g_panel_power_ldo = nullptr;

  delay(350);

  if (!acquire_panel_power()) {
    return false;
  }

  delay(150);
  g_panel_power_cycled = true;
  return true;
}

bool init_display_power() {
  power_cycle_mipi_phy();

  if (!g_panel_power_cycled && !power_cycle_panel()) {
    return false;
  }

  if (!acquire_panel_power()) {
    return false;
  }

  delay(50);
  return true;
}

void apply_backlight(uint8_t value) {
  if (!g_backlight_ready) {
    return;
  }

  constexpr uint32_t kMaxDuty = (1u << 10) - 1u;
  uint32_t duty = ((uint32_t)value * kMaxDuty + 127u) / 255u;
  if (kBacklightActiveLow) {
    duty = kMaxDuty - duty;
  }

  ledc_set_duty(LEDC_LOW_SPEED_MODE, kBacklightChannel, duty);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, kBacklightChannel);
}

bool init_backlight() {
  if (g_backlight_ready) {
    return true;
  }

  gpio_set_direction(kBacklightPin, GPIO_MODE_OUTPUT);
  gpio_set_level(kBacklightPin, kBacklightActiveLow ? 1 : 0);

  ledc_timer_config_t timer_cfg = {};
  timer_cfg.speed_mode = LEDC_LOW_SPEED_MODE;
  timer_cfg.timer_num = kBacklightTimer;
  timer_cfg.duty_resolution = kBacklightBits;
  timer_cfg.freq_hz = kBacklightFreq;
  timer_cfg.clk_cfg = LEDC_AUTO_CLK;
  if (ledc_timer_config(&timer_cfg) != ESP_OK) {
    Serial.println("[Device/Waveshare4B] Backlight timer init failed");
    return false;
  }

  ledc_channel_config_t ch_cfg = {};
  ch_cfg.speed_mode = LEDC_LOW_SPEED_MODE;
  ch_cfg.channel = kBacklightChannel;
  ch_cfg.timer_sel = kBacklightTimer;
  ch_cfg.gpio_num = kBacklightPin;
  ch_cfg.duty = kBacklightActiveLow ? ((1u << 10) - 1u) : 0;
  ch_cfg.hpoint = 0;
  if (ledc_channel_config(&ch_cfg) != ESP_OK) {
    Serial.println("[Device/Waveshare4B] Backlight channel init failed");
    return false;
  }

  g_backlight_ready = true;
  apply_backlight(0);
  return true;
}

// Chooses the panel configuration from the controller ID. A unit whose ID
// cannot be read keeps the ST7703 path every earlier release used.
void select_panel_config() {
  const DeviceWaveshare4B::PanelProbeResult probe =
      DeviceWaveshare4B::probePanel(SCREEN_DEFAULT.lane_bit_rate);
  if (probe.kind == DeviceWaveshare4B::PanelKind::Jd9365) {
    g_panel_cfg = &SCREEN_JD9365;
  } else {
    g_panel_cfg = &SCREEN_DEFAULT;
  }
  Serial.printf("[Device/Waveshare4B] Panel %s%s: %s, %u init commands, %u MHz\n",
                DeviceWaveshare4B::panelKindName(probe.kind),
                probe.kind == DeviceWaveshare4B::PanelKind::Unknown
                    ? " (ST7703 fallback)"
                    : "",
                g_panel_cfg->name,
                static_cast<unsigned>(g_panel_cfg->init_cmds_size),
                static_cast<unsigned>(g_panel_cfg->prefer_speed / 1000000U));
}

bool init_display() {
  if (g_gfx) {
    return true;
  }

  if (!init_display_power()) {
    return false;
  }
  pulse_panel_reset();
  select_panel_config();

  const DeviceWaveshare4B::DsiTimings timings = {
      g_panel_cfg->hsync_pulse_width,
      g_panel_cfg->hsync_back_porch,
      g_panel_cfg->hsync_front_porch,
      g_panel_cfg->vsync_pulse_width,
      g_panel_cfg->vsync_back_porch,
      g_panel_cfg->vsync_front_porch,
      g_panel_cfg->prefer_speed,
      g_panel_cfg->lane_bit_rate,
  };
  g_gfx = new DeviceWaveshare4B::DsiDisplay(
      display_cfg.width,
      display_cfg.height,
      timings,
      display_cfg.rotation,
      display_cfg.auto_flush,
      display_cfg.lcd_rst,
      g_panel_cfg->init_cmds,
      g_panel_cfg->init_cmds_size);
  if (!g_gfx) {
    Serial.println("[Device/Waveshare4B] Display allocation failed");
    return false;
  }

  if (!g_gfx->begin()) {
    Serial.println("[Device/Waveshare4B] gfx->begin() failed");
    return false;
  }

  g_gfx->fillScreen(0x0000);
  g_gfx->flush();
  g_gfx->displayOn();
  g_ui_ppa.init();
  p4_dsi_ui_ppa::registerFramebufferCopy({&g_ui_ppa,
      static_cast<int32_t>(display_cfg.width), static_cast<int32_t>(display_cfg.height),
      band_framebuffer, band_quarter_turns, band_written});
  display_slide::offer([] {
    if (g_full_active) return false;
    if (g_gfx->initSlides()) {
      display_slide::use(p4_dsi_slide_engine::engine(
          [](PageWay way) { return !g_full_active && g_gfx->slideReady(way); },
          [](PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge) {
            return !g_full_active && g_gfx->beginSlide(way, head, strip, background, edge);
          },
          [](bool forward) { g_gfx->endSlide(forward); }, [] { return g_gfx->sliding(); }));
    }
    return true;
  });
  return true;
}

bool init_touch() {
  if (g_touch) {
    return true;
  }

  DEV_I2C_Port port = DEV_I2C_Init();
  g_i2c_bus = port.bus;
  g_touch = touch_gt911_init(port);
  if (!g_touch) {
    Serial.println("[Device/Waveshare4B] Touch init failed");
    return false;
  }

  return true;
}

}  // namespace

bool DeviceWaveshare4B::init() {
  Serial.println("[Device/Waveshare4B] Initialising board...");

  if (!init_backlight()) {
    return false;
  }
  apply_backlight(0);

  if (!init_display()) {
    return false;
  }
  Serial.println("[Device/Waveshare4B] Display OK");

  if (!init_touch()) {
    return false;
  }
  Serial.println("[Device/Waveshare4B] Touch OK");

  setBrightness(g_brightness);
  Serial.println("[Device/Waveshare4B] Init complete");
  return true;
}

void DeviceWaveshare4B::update() {
}

void DeviceWaveshare4B::displayPushPixels(int32_t x, int32_t y, int32_t w, int32_t h,
                                          const uint16_t* data) {
  if (!g_gfx || !data) {
    return;
  }

  // A narrow area (a dragged control) waits until the panel's read-out is
  // clear of its rows (p4_dsi_readout.h); full-width bands go at once, and a
  // frame drawn out of sight is not read. The panel rows per rotation are
  // those Arduino_DSI_Display writes back from the cache.
  const bool narrow = p4_dsi_readout::narrow(w, g_gfx->width());
  int32_t rows = 0;
  if (narrow && !g_gfx->hiddenFrame()) {
    const uint8_t rotation = g_gfx->getRotation() & 0x03;
    const int32_t panel_rows = (rotation & 0x01) ? g_gfx->width() : g_gfx->height();
    int32_t first_row = y;
    rows = h;
    if (rotation == 1) { first_row = x; rows = w; }
    else if (rotation == 2) first_row = panel_rows - y - h;
    else if (rotation == 3) { first_row = panel_rows - x - w; rows = w; }
    p4_dsi_readout::beforeWrite(first_row, rows);
  }
  const uint32_t copy_start_us = micros();
  g_gfx->draw16bitRGBBitmap((int16_t)x, (int16_t)y,
                            const_cast<uint16_t*>(data),
                            (int16_t)w, (int16_t)h);
  if (rows > 0) p4_dsi_readout::afterWrite(rows, micros() - copy_start_us);
}

void DeviceWaveshare4B::displayPushPixelsDMA(int32_t x, int32_t y, int32_t w, int32_t h,
                                             const uint16_t* data) {
  displayPushPixels(x, y, w, h, data);
}

bool DeviceWaveshare4B::displayTryFullFramePreview(
    int32_t x, int32_t y, int32_t w, int32_t h,
    int32_t source_stride, const uint16_t* data, size_t data_size,
    bool byte_swap) {
  // Prepared preview rectangles go straight into the B4's DSI framebuffer, so
  // camera frames do not trigger a complete LVGL image redraw. The same path
  // still accepts native full-screen images used by the image screensaver.
  // Arduino_GFX turns every bitmap into the panel's rotation like the LVGL
  // flush above, so every rotation is drawn: a turned panel used to skip each
  // camera frame and stayed black while the sound played (#155).
  if (!g_gfx || !data || x < 0 || y < 0 || w <= 0 || h <= 0 ||
      source_stride != w ||
      (x + w) > g_gfx->width() || (y + h) > g_gfx->height()) {
    return false;
  }

  const size_t required_bytes =
      static_cast<size_t>(w) * static_cast<size_t>(h) * sizeof(uint16_t);
  if (data_size < required_bytes) {
    return false;
  }

  g_gfx->endSlide(true);
  uint16_t* framebuffer = g_gfx->getFramebuffer();
  if (!framebuffer) return false;

  const uint8_t rotation = g_gfx->getRotation();
  if (rotation == 0 && x == 0 && y == 0 &&
      w == display_cfg.width && h == display_cfg.height &&
      !byte_swap) {
    if (framebuffer != data) memcpy(framebuffer, data, required_bytes);
    g_gfx->flush(true);
    return true;
  }

  if (byte_swap && rotation != 0) {
    // Arduino_GFX turns only native RGB565 by its framebuffer copy; a
    // byte-swapped bitmap on a turned panel would go one pixel at a time
    // through writePixel. Swap the frame once into native order instead.
    if (g_turn_copy_bytes < required_bytes) {
      heap_caps_free(g_turn_copy);
      g_turn_copy = static_cast<uint16_t*>(
          heap_caps_aligned_alloc(64, required_bytes, MALLOC_CAP_SPIRAM));
      g_turn_copy_bytes = g_turn_copy ? required_bytes : 0;
    }
    if (!g_turn_copy) {
      if (!g_turn_copy_failure_logged) {
        g_turn_copy_failure_logged = true;
        Serial.printf("[Device/Waveshare4B] Turned frame: no memory for a %u-byte native copy\n",
                      static_cast<unsigned>(required_bytes));
      }
      return false;
    }
    const size_t pixels = static_cast<size_t>(w) * static_cast<size_t>(h);
    for (size_t i = 0; i < pixels; ++i) g_turn_copy[i] = __builtin_bswap16(data[i]);
    g_gfx->draw16bitRGBBitmap(
        static_cast<int16_t>(x), static_cast<int16_t>(y), g_turn_copy,
        static_cast<int16_t>(w), static_cast<int16_t>(h));
    return true;
  }

  if (byte_swap) {
    g_gfx->draw16bitBeRGBBitmap(
        static_cast<int16_t>(x), static_cast<int16_t>(y),
        const_cast<uint16_t*>(data),
        static_cast<int16_t>(w), static_cast<int16_t>(h));
  } else {
    g_gfx->draw16bitRGBBitmap(
        static_cast<int16_t>(x), static_cast<int16_t>(y),
        const_cast<uint16_t*>(data),
        static_cast<int16_t>(w), static_cast<int16_t>(h));
  }
  return true;
}

void DeviceWaveshare4B::displayEndFullFramePreview() {
  heap_caps_free(g_turn_copy);
  g_turn_copy = nullptr;
  g_turn_copy_bytes = 0;
}

// Camera full screen (#65): the Bridge's frames (720 x 720) go from the JPEG
// decoder straight into the one framebuffer Arduino_GFX scans. Its DSI panel
// handle is private, so there is no refresh signal to start on; the decoder
// fills 720 x 720 in a few ms. The Bridge turns each frame clockwise as
// Arduino_GFX turns the UI into that framebuffer: rotation 1 puts a bitmap's
// top edge on the panel's right edge (90), rotation 3 on its left (270), so
// every rotation shows full screen (#155).
bool DeviceWaveshare4B::displayFullFrameInfo(uint16_t& width, uint16_t& height,
                                             uint16_t& turn_cw) {
  if (!g_gfx || !g_gfx->getFramebuffer() ||
      display_cfg.width % 16 != 0 || display_cfg.height % 16 != 0) {
    return false;
  }
  width = static_cast<uint16_t>(display_cfg.width);
  height = static_cast<uint16_t>(display_cfg.height);
  turn_cw = static_cast<uint16_t>((g_gfx->getRotation() & 0x03) * 90U);
  return true;
}

bool DeviceWaveshare4B::displayBeginFullFrames() {
  if (!g_gfx) return false;
  if (g_full_active) return true;
  // Pages under way and a frame drawn out of sight are shown first: the camera
  // writes into the framebuffer the panel reads.
  g_gfx->endSlide(true);
  g_gfx->showHiddenFrame();
  uint16_t* framebuffer = g_gfx->getFramebuffer();
  if (!framebuffer) return false;
  const size_t bytes = static_cast<size_t>(display_cfg.width) *
                       static_cast<size_t>(display_cfg.height) * sizeof(uint16_t);
  if (!g_full_ui_copy) {
    g_full_ui_copy = static_cast<uint16_t*>(heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM));
  }
  if (!g_full_ui_copy) {
    Serial.println("[Device/Waveshare4B] Full screen: no memory for the UI copy");
    return false;
  }
  // Arduino_GFX writes through the cache and writes it back: the cache holds
  // the UI as shown.
  memcpy(g_full_ui_copy, framebuffer, bytes);
  // Black where the UI may not stay until the first full frame.
  const bool black = !full_frame_paint::keep();
  if (black) {
    memset(framebuffer, 0, bytes);
    g_gfx->flush(true);
  }
  g_full_active = true;
  Serial.printf("[Device/Waveshare4B] Full screen: UI kept, %s\n", black ? "screen black" : "on screen until the first frame");
  return true;
}

uint16_t* DeviceWaveshare4B::displayAcquireFullFrame(size_t& bytes) {
  bytes = 0;
  uint16_t* framebuffer = g_gfx ? g_gfx->getFramebuffer() : nullptr;
  if (!g_full_active || !framebuffer) return nullptr;
  bytes = static_cast<size_t>(display_cfg.width) *
          static_cast<size_t>(display_cfg.height) * sizeof(uint16_t);
  return framebuffer;
}

bool DeviceWaveshare4B::displaySubmitFullFrame() {
  uint16_t* framebuffer = g_gfx ? g_gfx->getFramebuffer() : nullptr;
  if (!g_full_active || !framebuffer) return false;
  // The decoder wrote memory: no stale CPU line may stand for its pixels.
  const size_t bytes = static_cast<size_t>(display_cfg.width) *
                       static_cast<size_t>(display_cfg.height) * sizeof(uint16_t);
  return esp_cache_msync(framebuffer, bytes,
                         ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE |
                             ESP_CACHE_MSYNC_FLAG_TYPE_DATA) == ESP_OK;
}

void DeviceWaveshare4B::displayEndFullFrames() {
  if (!g_full_active) return;
  g_full_active = false;
  uint16_t* framebuffer = g_gfx ? g_gfx->getFramebuffer() : nullptr;
  if (framebuffer && g_full_ui_copy) {
    full_frame_paint::into(g_full_ui_copy);
    memcpy(framebuffer, g_full_ui_copy,
           static_cast<size_t>(display_cfg.width) *
               static_cast<size_t>(display_cfg.height) * sizeof(uint16_t));
    g_gfx->flush(true);
  }
  heap_caps_free(g_full_ui_copy);
  g_full_ui_copy = nullptr;
  Serial.println("[Device/Waveshare4B] Full screen ended: UI back");
}

void DeviceWaveshare4B::displayWaitDMA() {
}

void DeviceWaveshare4B::displayFillScreen(uint16_t color) {
  if (!g_gfx) {
    return;
  }

  g_gfx->fillScreen(color);
  g_gfx->flush();
}

void DeviceWaveshare4B::displaySetRotation(uint8_t rotation) {
  if (!g_gfx) {
    return;
  }

  g_gfx->setRotation(rotation & 0x03);
  g_gfx->flush();
}

void DeviceWaveshare4B::setBrightness(uint8_t value) {
  g_brightness = value;
  apply_backlight(value);
}

uint8_t DeviceWaveshare4B::getBrightness() {
  return g_brightness;
}

bool DeviceWaveshare4B::getTouch(int16_t& x, int16_t& y) {
  if (!g_touch) {
    return false;
  }

  uint16_t px[1] = {0};
  uint16_t py[1] = {0};
  uint16_t strength[1] = {0};
  uint8_t count = 0;

  esp_lcd_touch_read_data(g_touch);
  const bool touched = esp_lcd_touch_get_coordinates(g_touch, px, py, strength, &count, 1);
  if (!touched || count == 0) {
    return false;
  }

  x = static_cast<int16_t>(px[0]);
  y = static_cast<int16_t>(py[0]);
  return true;
}

void DeviceWaveshare4B::displaySleep() {
  if (g_gfx) {
    g_gfx->displayOff();
  }
  apply_backlight(0);
}

void DeviceWaveshare4B::displayWake() {
  if (g_gfx) {
    g_gfx->displayOn();
    g_gfx->flush();
  }
  apply_backlight(g_brightness);
}

void DeviceWaveshare4B::displayPowerSaveOn() {
  if (g_gfx) {
    g_gfx->displayOff();
  }
  apply_backlight(0);
}

void DeviceWaveshare4B::displayPowerSaveOff() {
  if (g_gfx) {
    g_gfx->displayOn();
    g_gfx->flush();
  }
  apply_backlight(g_brightness);
}

// Also the last flush of a frame (display_manager commit_display_if_last): a
// frame drawn out of sight is shown now.
void DeviceWaveshare4B::displayWaitDisplay() {
  if (g_gfx) {
    g_gfx->flush();
    g_gfx->showHiddenFrame();
  }
}

// One whole frame drawn out of sight and shown at its last flush
// (DsiDisplay::beginHiddenFrame): a popup changing its color or a new cover
// comes up in one piece; the caller redraws the screen. Not while the camera
// full screen owns the framebuffer.
bool DeviceWaveshare4B::displayBeginAtomicFrame(const char* reason) {
  (void)reason;
  return g_gfx && !g_full_active && g_gfx->beginHiddenFrame();
}

void DeviceWaveshare4B::prepareForRestart() {
  if (g_gfx) {
    g_gfx->fillScreen(0x0000);
    g_gfx->flush();
    g_gfx->displayOff();
  }

  apply_backlight(0);
  ledc_stop(LEDC_LOW_SPEED_MODE, kBacklightChannel, kBacklightActiveLow ? 1u : 0u);
  gpio_set_direction(kBacklightPin, GPIO_MODE_OUTPUT);
  gpio_set_level(kBacklightPin, kBacklightActiveLow ? 1 : 0);

  if (display_cfg.lcd_rst >= 0) {
    Serial.println("[Device/Waveshare4B] Holding panel reset low for restart");
    hold_panel_reset_low();
    const gpio_num_t rst_pin = static_cast<gpio_num_t>(display_cfg.lcd_rst);
    const esp_err_t hold_err = gpio_hold_en(rst_pin);
    if (hold_err != ESP_OK) {
      Serial.printf("[Device/Waveshare4B] Panel reset hold failed: %s (0x%x)\n",
                    esp_err_to_name(hold_err),
                    static_cast<unsigned>(hold_err));
    }
  }
}

i2c_master_bus_handle_t DeviceWaveshare4B::sharedI2cBus() {
  return g_i2c_bus;
}

bool DeviceWaveshare4B::initSDCard() {
  if (g_sd_available && WaveshareSDMMC.cardType() != CARD_NONE) {
    return true;
  }

  const uint32_t now = millis();
  if (g_sd_init_attempted && (now - g_sd_retry_tick_ms) < 1500) {
    return false;
  }
  g_sd_init_attempted = true;
  g_sd_retry_tick_ms = now;

  WaveshareSDMMC.end();

  if (!WaveshareSDMMC.begin("/sdcard", false, SDMMC_FREQ_DEFAULT, 5)) {
    g_sd_available = false;
    Serial.println("[Device/Waveshare4B] SD card mount failed");
    return false;
  }

  const uint8_t card_type = WaveshareSDMMC.cardType();
  if (card_type == CARD_NONE) {
    g_sd_available = false;
    Serial.println("[Device/Waveshare4B] SD card absent after mount");
    WaveshareSDMMC.end();
    return false;
  }

  g_sd_available = true;
  Serial.printf("[Device/Waveshare4B] SD card OK, type=%u, size=%llu MB\n",
                static_cast<unsigned>(card_type),
                static_cast<unsigned long long>(WaveshareSDMMC.cardSize() / (1024ULL * 1024ULL)));
  return true;
}

bool DeviceWaveshare4B::storageReady() {
  return g_littlefs_ready;
}

fs::FS& DeviceWaveshare4B::storageFS() {
  return LittleFS;
}

bool DeviceWaveshare4B::sdReady() {
  return initSDCard();
}

fs::FS& DeviceWaveshare4B::sdFS() {
  return WaveshareSDMMC;
}

bool DeviceWaveshare4B::suspendSDCardForNetworkTransition() {
  const bool was_mounted =
      g_sd_available && WaveshareSDMMC.cardType() != CARD_NONE;
  if (!was_mounted) return false;

  WaveshareSDMMC.end();
  g_sd_available = false;
  g_sd_init_attempted = false;
  Serial.println("[Device/Waveshare4B] SD card suspended for network transition");
  return true;
}

bool DeviceWaveshare4B::resumeSDCardAfterNetworkTransition() {
  g_sd_available = false;
  g_sd_init_attempted = false;
  const bool mounted = initSDCard();
  Serial.printf("[Device/Waveshare4B] SD card remount after network transition: %s\n",
                mounted ? "OK" : "failed");
  return mounted;
}

bool DeviceWaveshare4B::initLittleFS() {
  if (g_littlefs_ready) {
    return true;
  }
  if (!LittleFS.begin(true, "/littlefs", 10, "spiffs")) {
    Serial.println("[Device/Waveshare4B] LittleFS mount failed");
    return false;
  }
  g_littlefs_ready = true;
  Serial.printf("[Device/Waveshare4B] LittleFS ready, total=%u, used=%u\n",
                static_cast<unsigned>(LittleFS.totalBytes()),
                static_cast<unsigned>(LittleFS.usedBytes()));
  return true;
}

static bool copyFile(fs::FS& srcFS, fs::FS& dstFS, const char* path) {
  File src = srcFS.open(path, FILE_READ);
  if (!src) {
    return false;
  }
  File dst = dstFS.open(path, FILE_WRITE);
  if (!dst) {
    src.close();
    return false;
  }
  uint8_t buf[512];
  while (src.available()) {
    const size_t n = src.read(buf, sizeof(buf));
    if (n == 0) break;
    dst.write(buf, n);
  }
  dst.close();
  src.close();
  return true;
}

static void copyDirectory(fs::FS& srcFS, fs::FS& dstFS, const char* dirPath) {
  File dir = srcFS.open(dirPath);
  if (!dir || !dir.isDirectory()) {
    return;
  }
  dstFS.mkdir(dirPath);
  File entry = dir.openNextFile();
  while (entry) {
    String fullPath = String(dirPath) + "/" + entry.name();
    if (entry.isDirectory()) {
      copyDirectory(srcFS, dstFS, fullPath.c_str());
    } else {
      copyFile(srcFS, dstFS, fullPath.c_str());
      Serial.printf("[Storage] Migrated: %s (%u bytes)\n", fullPath.c_str(),
                    static_cast<unsigned>(entry.size()));
    }
    entry = dir.openNextFile();
  }
}

void DeviceWaveshare4B::migrateStorageFromSD() {
  if (!g_littlefs_ready) {
    return;
  }
  if (LittleFS.exists("/_migrated")) {
    return;
  }

  LittleFS.mkdir("/_tile_grids");
  LittleFS.mkdir("/_tile_links");

  if (initSDCard()) {
    Serial.println("[Storage] Migrating data from SD to LittleFS...");
    copyDirectory(WaveshareSDMMC, LittleFS, "/_tile_grids");
    copyDirectory(WaveshareSDMMC, LittleFS, "/_tile_links");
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

#endif  // defined(DEVICE_WAVESHARE_4B)
