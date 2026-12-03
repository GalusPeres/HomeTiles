// Panel bring-up for the Waveshare LCD-4B / ESP32-P4-86-Panel-ETH-2RO.
//
// The steps follow Arduino_GFX 1.6.5 (Arduino_ESP32DSIPanel::begin() and
// Arduino_DSI_Display::begin()) unchanged, except the MIPI DSI PHY clock,
// which comes from dsiPhyClockSource(), and errors, which are reported and
// returned instead of aborting.

#include "src/devices/waveshare_4b/dsi_display.h"

#if defined(DEVICE_WAVESHARE_4B)

#include <esp_err.h>
#include <esp_ldo_regulator.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace DeviceWaveshare4B {

namespace {

constexpr int kMipiPhyLdoChannel = 3;
constexpr int kMipiPhyLdoVoltageMv = 2500;

bool succeeded(esp_err_t err, const char* step) {
  if (err == ESP_OK) return true;
  Serial.printf("[Device/Waveshare4B] DSI %s failed: %s\n", step, esp_err_to_name(err));
  return false;
}

}  // namespace

mipi_dsi_phy_pllref_clock_source_t dsiPhyClockSource() {
#if CONFIG_ESP_REV_MIN_FULL >= 300
  return MIPI_DSI_PHY_PLLREF_CLK_SRC_DEFAULT;
#else
  return MIPI_DSI_PHY_CLK_SRC_DEFAULT;
#endif
}

DsiDisplay::DsiDisplay(int16_t w, int16_t h, const DsiTimings& timings, uint8_t rotation,
                       bool auto_flush, int8_t rst, const lcd_init_cmd_t* init_operations,
                       size_t init_operations_len)
    // The library's panel object is only used by the begin() replaced here.
    : Arduino_DSI_Display(w, h, nullptr, rotation, auto_flush, rst, init_operations,
                          init_operations_len),
      timings_(timings) {}

bool DsiDisplay::begin(int32_t speed) {
  if (_rst != GFX_NOT_DEFINED) {
    pinMode(_rst, OUTPUT);
    digitalWrite(_rst, HIGH);
    delay(5);
    digitalWrite(_rst, LOW);
    delay(10);
    digitalWrite(_rst, HIGH);
    delay(120);
  }
  if (speed == GFX_NOT_DEFINED) {
    speed = timings_.prefer_speed != static_cast<uint32_t>(GFX_NOT_DEFINED)
                ? static_cast<int32_t>(timings_.prefer_speed)
                : 56000000L;
  }

  esp_ldo_channel_handle_t phy_ldo = nullptr;
  esp_ldo_channel_config_t ldo_cfg = {};
  ldo_cfg.chan_id = kMipiPhyLdoChannel;
  ldo_cfg.voltage_mv = kMipiPhyLdoVoltageMv;
  if (!succeeded(esp_ldo_acquire_channel(&ldo_cfg, &phy_ldo), "PHY LDO")) return false;

  esp_lcd_dsi_bus_config_t bus_cfg = {};
  bus_cfg.bus_id = 0;
  bus_cfg.num_data_lanes = 2;
  bus_cfg.phy_clk_src = dsiPhyClockSource();
  bus_cfg.lane_bit_rate_mbps = timings_.lane_bit_rate;
  esp_lcd_dsi_bus_handle_t bus = nullptr;
  if (!succeeded(esp_lcd_new_dsi_bus(&bus_cfg, &bus), "bus init")) return false;

  esp_lcd_dbi_io_config_t dbi_cfg = {};
  dbi_cfg.virtual_channel = 0;
  dbi_cfg.lcd_cmd_bits = 8;
  dbi_cfg.lcd_param_bits = 8;
  esp_lcd_panel_io_handle_t io = nullptr;
  if (!succeeded(esp_lcd_new_panel_io_dbi(bus, &dbi_cfg, &io), "DBI IO")) return false;

  esp_lcd_dpi_panel_config_t dpi_cfg = {};
  dpi_cfg.virtual_channel = 0;
  dpi_cfg.dpi_clk_src = MIPI_DSI_DPI_CLK_SRC_DEFAULT;
  dpi_cfg.dpi_clock_freq_mhz = speed / 1000000;
  dpi_cfg.pixel_format = LCD_COLOR_PIXEL_FORMAT_RGB565;
  dpi_cfg.num_fbs = 1;
  dpi_cfg.video_timing.h_size = _fb_width;
  dpi_cfg.video_timing.v_size = _fb_height;
  dpi_cfg.video_timing.hsync_pulse_width = timings_.hsync_pulse_width;
  dpi_cfg.video_timing.hsync_back_porch = timings_.hsync_back_porch;
  dpi_cfg.video_timing.hsync_front_porch = timings_.hsync_front_porch;
  dpi_cfg.video_timing.vsync_pulse_width = timings_.vsync_pulse_width;
  dpi_cfg.video_timing.vsync_back_porch = timings_.vsync_back_porch;
  dpi_cfg.video_timing.vsync_front_porch = timings_.vsync_front_porch;
  dpi_cfg.flags.use_dma2d = true;
  if (!succeeded(esp_lcd_new_panel_dpi(bus, &dpi_cfg, &panel_), "DPI panel")) return false;

  for (size_t i = 0; i < _init_operations_len; ++i) {
    const lcd_init_cmd_t& op = _init_operations[i];
    if (!succeeded(esp_lcd_panel_io_tx_param(io, op.cmd, op.data, op.data_bytes),
                   "init command")) {
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(op.delay_ms));
  }
  if (!succeeded(esp_lcd_panel_init(panel_), "panel init")) return false;

  void* frame_buffer = nullptr;
  if (!succeeded(esp_lcd_dpi_panel_get_frame_buffer(panel_, 1, &frame_buffer),
                 "frame buffer")) {
    return false;
  }
  _framebuffer = static_cast<uint16_t*>(frame_buffer);
  return _framebuffer != nullptr;
}

}  // namespace DeviceWaveshare4B

#endif  // defined(DEVICE_WAVESHARE_4B)
