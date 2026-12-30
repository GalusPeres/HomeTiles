#include "src/devices/avatto_ha_xs01/device_avatto_ha_xs01.h"

#include "src/devices/device_select.h"

#if defined(DEVICE_AVATTO_HA_XS01)

#include <LittleFS.h>
#include <driver/gpio.h>
#include <driver/ledc.h>
#include <esp_cache.h>
#include <esp_err.h>
#include <esp_heap_caps.h>
#include <esp_ldo_regulator.h>
#include <string.h>

#include "src/devices/avatto_ha_xs01/dsi_display.h"
#include "src/devices/avatto_ha_xs01/vendor/chsc5448.h"
#include "src/devices/avatto_ha_xs01/vendor/displays_config.h"
#include "src/devices/avatto_ha_xs01/vendor/i2c.h"
#include "src/devices/common/full_frame_paint.h"
#include "src/devices/common/p4_dsi_readout.h"
#include "src/devices/common/p4_dsi_slide_engine.h"
#include "src/devices/common/p4_dsi_ui_ppa.h"

namespace {

// Official X01 GPIO table + boot log: GPIO26 = LCD backlight PWM (100 Hz,
// 19-bit gamma 1.5 in the stock firmware), GPIO33 = backlight enable
// (boot_bl releases it 500 ms after boot). The panel's backlight driver is
// active-low: a low pin level is bright, high is dark, so the LEDC channel
// inverts its output to keep duty 0 = off and duty max = brightest.
constexpr gpio_num_t kBacklightPin = GPIO_NUM_26;
constexpr gpio_num_t kBacklightEnablePin = GPIO_NUM_33;
constexpr ledc_channel_t kBacklightChannel = LEDC_CHANNEL_0;
constexpr ledc_timer_t kBacklightTimer = LEDC_TIMER_1;
constexpr uint32_t kBacklightFreq = 100;
constexpr ledc_timer_bit_t kBacklightBits = LEDC_TIMER_10_BIT;
constexpr gpio_num_t kTouchResetPin = GPIO_NUM_23;
constexpr int kMipiPhyLdoChannel = 3;
constexpr int kMipiPhyLdoVoltageMv = 2500;
constexpr int kPanelPowerLdoChannel = 4;
constexpr int kPanelPowerLdoVoltageMv = 3300;

const DisplayConfig* g_panel_cfg = &SCREEN_DEFAULT;
DeviceAvattoHaXs01::DsiDisplay* g_gfx = nullptr;
DeviceAvattoHaXs01::Chsc5448Touch g_touch;
// The CHSC5448 reports at 50 Hz and its driver keeps the last point between
// polls; this remembers whether the finger is still down for the UI.
bool g_touch_active = false;
i2c_master_bus_handle_t g_i2c_bus = nullptr;
esp_ldo_channel_handle_t g_panel_power_ldo = nullptr;

uint8_t g_brightness = 150;
bool g_backlight_ready = false;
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

// Wide bands are copied by the PPA while LVGL walks the next band, as on the
// other P4 IDF-DSI boards (p4_dsi_ui_ppa.h).
p4_dsi_ui_ppa::Client g_ui_ppa("AvattoHaXs01");

uint16_t* band_framebuffer() {
  return g_gfx && !g_full_active ? g_gfx->getFramebuffer() : nullptr;
}

uint8_t band_quarter_turns() {
  return g_gfx ? static_cast<uint8_t>(g_gfx->getRotation() & 0x03) : 0;
}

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
  if (display_cfg.lcd_rst < 0) return;
  const gpio_num_t rst_pin = static_cast<gpio_num_t>(display_cfg.lcd_rst);
  gpio_set_direction(rst_pin, GPIO_MODE_OUTPUT);
  gpio_set_level(rst_pin, 0);
}

void pulse_panel_reset() {
  if (display_cfg.lcd_rst < 0) return;
  const gpio_num_t rst_pin = static_cast<gpio_num_t>(display_cfg.lcd_rst);
  gpio_set_direction(rst_pin, GPIO_MODE_OUTPUT);
  gpio_set_level(rst_pin, 0);
  gpio_hold_dis(rst_pin);
  delay(120);
  gpio_set_level(rst_pin, 1);
  delay(300);
}

bool acquire_panel_power() {
  if (g_panel_power_ldo) return true;
  esp_ldo_channel_config_t ldo_cfg = {};
  ldo_cfg.chan_id = kPanelPowerLdoChannel;
  ldo_cfg.voltage_mv = kPanelPowerLdoVoltageMv;
  const esp_err_t err = esp_ldo_acquire_channel(&ldo_cfg, &g_panel_power_ldo);
  if (err != ESP_OK) {
    Serial.printf("[Device/AvattoHaXs01] Panel LDO4 init: %s (0x%x)\n",
                  esp_err_to_name(err), static_cast<unsigned>(err));
    return false;
  }
  Serial.println("[Device/AvattoHaXs01] Panel LDO4 3.3V OK");
  return true;
}

bool init_display_power() {
  // MIPI PHY channel 3 @ 2.5 V (ESPHome YAML esp_ldo: channel 3).
  esp_ldo_channel_config_t phy_cfg = {};
  phy_cfg.chan_id = kMipiPhyLdoChannel;
  phy_cfg.voltage_mv = kMipiPhyLdoVoltageMv;
  esp_ldo_channel_handle_t phy_ldo = nullptr;
  const esp_err_t err = esp_ldo_acquire_channel(&phy_cfg, &phy_ldo);
  if (err != ESP_OK) {
    Serial.printf("[Device/AvattoHaXs01] MIPI PHY LDO3: %s (0x%x)\n",
                  esp_err_to_name(err), static_cast<unsigned>(err));
  } else {
    Serial.println("[Device/AvattoHaXs01] MIPI PHY LDO3 2.5V OK");
  }

  // LDO4 may already be enabled by the bootloader; tolerate an acquisition
  // error rather than aborting panel bring-up.
  acquire_panel_power();
  delay(50);
  return true;
}

void apply_backlight(uint8_t value) {
  if (!g_backlight_ready) return;
  constexpr uint32_t kMaxDuty = (1u << 10) - 1u;
  const uint32_t duty = ((static_cast<uint32_t>(value) * kMaxDuty) + 127u) / 255u;
  ledc_set_duty(LEDC_LOW_SPEED_MODE, kBacklightChannel, duty);
  ledc_update_duty(LEDC_LOW_SPEED_MODE, kBacklightChannel);
}

bool init_backlight() {
  if (g_backlight_ready) return true;
  gpio_set_direction(kBacklightEnablePin, GPIO_MODE_OUTPUT);
  gpio_set_level(kBacklightEnablePin, 0);

  gpio_set_direction(kBacklightPin, GPIO_MODE_OUTPUT);
  gpio_set_level(kBacklightPin, 0);

  ledc_timer_config_t timer_cfg = {};
  timer_cfg.speed_mode = LEDC_LOW_SPEED_MODE;
  timer_cfg.timer_num = kBacklightTimer;
  timer_cfg.duty_resolution = kBacklightBits;
  timer_cfg.freq_hz = kBacklightFreq;
  timer_cfg.clk_cfg = LEDC_AUTO_CLK;
  if (ledc_timer_config(&timer_cfg) != ESP_OK) {
    Serial.println("[Device/AvattoHaXs01] Backlight timer init failed");
    return false;
  }

  ledc_channel_config_t ch_cfg = {};
  ch_cfg.speed_mode = LEDC_LOW_SPEED_MODE;
  ch_cfg.channel = kBacklightChannel;
  ch_cfg.timer_sel = kBacklightTimer;
  ch_cfg.gpio_num = kBacklightPin;
  ch_cfg.duty = 0;
  ch_cfg.hpoint = 0;
  ch_cfg.flags.output_invert = 1;
  if (ledc_channel_config(&ch_cfg) != ESP_OK) {
    Serial.println("[Device/AvattoHaXs01] Backlight channel init failed");
    return false;
  }

  g_backlight_ready = true;
  apply_backlight(0);
  return true;
}

bool init_display() {
  if (g_gfx) return true;
  if (!init_display_power()) return false;
  pulse_panel_reset();

  const DeviceAvattoHaXs01::DsiTimings timings = {
      g_panel_cfg->hsync_pulse_width,
      g_panel_cfg->hsync_back_porch,
      g_panel_cfg->hsync_front_porch,
      g_panel_cfg->vsync_pulse_width,
      g_panel_cfg->vsync_back_porch,
      g_panel_cfg->vsync_front_porch,
      g_panel_cfg->prefer_speed,
      g_panel_cfg->lane_bit_rate,
  };
  g_gfx = new DeviceAvattoHaXs01::DsiDisplay(
      display_cfg.width, display_cfg.height, timings, display_cfg.rotation,
      display_cfg.auto_flush, display_cfg.lcd_rst, g_panel_cfg->init_cmds,
      g_panel_cfg->init_cmds_size);
  if (!g_gfx || !g_gfx->begin()) {
    Serial.println("[Device/AvattoHaXs01] DSI display init failed");
    return false;
  }

  g_gfx->fillScreen(0x0000);
  g_gfx->flush();
  g_gfx->displayOn();
  // Enable the backlight after the panel is up (boot_bl releases GPIO33 500 ms
  // after boot in the stock firmware).
  gpio_set_level(kBacklightEnablePin, 1);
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
  if (g_i2c_bus) return true;
  DEV_I2C_Port port = DEV_I2C_Init();
  if (!port.bus) return false;
  g_i2c_bus = port.bus;
  if (!g_touch.begin(g_i2c_bus, kTouchResetPin, display_cfg.width, display_cfg.height)) {
    Serial.println("[Device/AvattoHaXs01] CHSC5448 touch init failed");
    return false;
  }
  return true;
}

}  // namespace

bool DeviceAvattoHaXs01::init() {
  Serial.println("[Device/AvattoHaXs01] Initialising board...");

  if (!init_backlight()) return false;
  apply_backlight(0);

  if (!init_display()) return false;
  Serial.println("[Device/AvattoHaXs01] FL7703-720 Display OK");

  if (!init_touch()) return false;
  Serial.println("[Device/AvattoHaXs01] CHSC5448 Touch OK");

  setBrightness(g_brightness);
  Serial.println("[Device/AvattoHaXs01] Init complete");
  return true;
}

void DeviceAvattoHaXs01::update() {
}

void DeviceAvattoHaXs01::displayPushPixels(int32_t x, int32_t y, int32_t w, int32_t h,
                                           const uint16_t* data) {
  if (!g_gfx || !data) return;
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
  g_gfx->draw16bitRGBBitmap((int16_t)x, (int16_t)y, const_cast<uint16_t*>(data),
                            (int16_t)w, (int16_t)h);
  if (rows > 0) p4_dsi_readout::afterWrite(rows, micros() - copy_start_us);
}

void DeviceAvattoHaXs01::displayPushPixelsDMA(int32_t x, int32_t y, int32_t w, int32_t h,
                                              const uint16_t* data) {
  displayPushPixels(x, y, w, h, data);
}

bool DeviceAvattoHaXs01::displayTryFullFramePreview(
    int32_t x, int32_t y, int32_t w, int32_t h,
    int32_t source_stride, const uint16_t* data, size_t data_size,
    bool byte_swap) {
  // As on the Waveshare 4B: prepared preview rectangles go straight into the
  // DSI framebuffer, so camera frames do not trigger a complete LVGL image
  // redraw. The image screensaver's full-screen images take the same path.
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
        Serial.printf("[Device/AvattoHaXs01] Turned frame: no memory for a %u-byte native copy\n",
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

void DeviceAvattoHaXs01::displayEndFullFramePreview() {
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
bool DeviceAvattoHaXs01::displayFullFrameInfo(uint16_t& width, uint16_t& height,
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

bool DeviceAvattoHaXs01::displayBeginFullFrames() {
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
    Serial.println("[Device/AvattoHaXs01] Full screen: no memory for the UI copy");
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
  Serial.printf("[Device/AvattoHaXs01] Full screen: UI kept, %s\n", black ? "screen black" : "on screen until the first frame");
  return true;
}

uint16_t* DeviceAvattoHaXs01::displayAcquireFullFrame(size_t& bytes) {
  bytes = 0;
  uint16_t* framebuffer = g_gfx ? g_gfx->getFramebuffer() : nullptr;
  if (!g_full_active || !framebuffer) return nullptr;
  bytes = static_cast<size_t>(display_cfg.width) *
          static_cast<size_t>(display_cfg.height) * sizeof(uint16_t);
  return framebuffer;
}

bool DeviceAvattoHaXs01::displaySubmitFullFrame() {
  uint16_t* framebuffer = g_gfx ? g_gfx->getFramebuffer() : nullptr;
  if (!g_full_active || !framebuffer) return false;
  // The decoder wrote memory: no stale CPU line may stand for its pixels.
  const size_t bytes = static_cast<size_t>(display_cfg.width) *
                       static_cast<size_t>(display_cfg.height) * sizeof(uint16_t);
  return esp_cache_msync(framebuffer, bytes,
                         ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE |
                             ESP_CACHE_MSYNC_FLAG_TYPE_DATA) == ESP_OK;
}

void DeviceAvattoHaXs01::displayEndFullFrames() {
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
  Serial.println("[Device/AvattoHaXs01] Full screen ended: UI back");
}

void DeviceAvattoHaXs01::displayWaitDMA() {
}

void DeviceAvattoHaXs01::displayFillScreen(uint16_t color) {
  if (!g_gfx) return;
  g_gfx->fillScreen(color);
  g_gfx->flush();
}

void DeviceAvattoHaXs01::displaySetRotation(uint8_t rotation) {
  if (!g_gfx) return;
  g_gfx->setRotation(rotation & 0x03);
  g_gfx->flush();
}

void DeviceAvattoHaXs01::setBrightness(uint8_t value) {
  g_brightness = value;
  apply_backlight(value);
}

uint8_t DeviceAvattoHaXs01::getBrightness() {
  return g_brightness;
}

bool DeviceAvattoHaXs01::getTouch(int16_t& x, int16_t& y) {
  g_touch_active = g_touch.read(x, y);
  return g_touch_active;
}

void DeviceAvattoHaXs01::displaySleep() {
  if (g_gfx) g_gfx->displayOff();
  gpio_set_level(kBacklightEnablePin, 0);
  apply_backlight(0);
}

void DeviceAvattoHaXs01::displayWake() {
  if (g_gfx) {
    g_gfx->displayOn();
    g_gfx->flush();
  }
  gpio_set_level(kBacklightEnablePin, 1);
  apply_backlight(g_brightness);
}

void DeviceAvattoHaXs01::displayPowerSaveOn() {
  displaySleep();
}

void DeviceAvattoHaXs01::displayPowerSaveOff() {
  displayWake();
}

void DeviceAvattoHaXs01::displayWaitDisplay() {
  if (g_gfx) {
    g_gfx->flush();
    g_gfx->showHiddenFrame();
  }
}

bool DeviceAvattoHaXs01::displayBeginAtomicFrame(const char* reason) {
  (void)reason;
  return g_gfx && !g_full_active && g_gfx->beginHiddenFrame();
}

void DeviceAvattoHaXs01::prepareForRestart() {
  if (g_gfx) {
    g_gfx->fillScreen(0x0000);
    g_gfx->flush();
    g_gfx->displayOff();
  }
  gpio_set_level(kBacklightEnablePin, 0);
  apply_backlight(0);
  ledc_stop(LEDC_LOW_SPEED_MODE, kBacklightChannel, 0u);
  gpio_set_direction(kBacklightPin, GPIO_MODE_OUTPUT);
  gpio_set_level(kBacklightPin, 0);
  hold_panel_reset_low();
  const esp_err_t hold_err = gpio_hold_en(static_cast<gpio_num_t>(display_cfg.lcd_rst));
  if (hold_err != ESP_OK) {
    Serial.printf("[Device/AvattoHaXs01] Panel reset hold failed: %s\n",
                  esp_err_to_name(hold_err));
  }
}

i2c_master_bus_handle_t DeviceAvattoHaXs01::sharedI2cBus() {
  return g_i2c_bus;
}

// The HA-XS01 has no SD slot; all configuration lives in LittleFS.
bool DeviceAvattoHaXs01::initSDCard() { return false; }
bool DeviceAvattoHaXs01::sdReady() { return false; }
fs::FS& DeviceAvattoHaXs01::sdFS() { return LittleFS; }
bool DeviceAvattoHaXs01::suspendSDCardForNetworkTransition() { return false; }
bool DeviceAvattoHaXs01::resumeSDCardAfterNetworkTransition() { return false; }

bool DeviceAvattoHaXs01::storageReady() { return g_littlefs_ready; }
fs::FS& DeviceAvattoHaXs01::storageFS() { return LittleFS; }

bool DeviceAvattoHaXs01::initLittleFS() {
  if (g_littlefs_ready) return true;
  if (!LittleFS.begin(true, "/littlefs", 10, "spiffs")) {
    Serial.println("[Device/AvattoHaXs01] LittleFS mount failed");
    return false;
  }
  g_littlefs_ready = true;
  Serial.printf("[Device/AvattoHaXs01] LittleFS ready, total=%u, used=%u\n",
                static_cast<unsigned>(LittleFS.totalBytes()),
                static_cast<unsigned>(LittleFS.usedBytes()));
  return true;
}

void DeviceAvattoHaXs01::migrateStorageFromSD() {
  // No SD card on this board.
}

#endif  // defined(DEVICE_AVATTO_HA_XS01)
