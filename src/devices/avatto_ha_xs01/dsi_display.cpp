// Panel bring-up for the AVATTO HA-XS01 (FL7703-720-PANEL).
//
// The steps follow Arduino_GFX 1.6.5 (Arduino_ESP32DSIPanel::begin() and
// Arduino_DSI_Display::begin()) unchanged, except the MIPI DSI PHY clock,
// which comes from dsiPhyClockSource(), and errors, which are reported and
// returned instead of aborting.

#include "src/devices/avatto_ha_xs01/dsi_display.h"

#include "src/devices/common/p4_dsi_readout.h"

#if defined(DEVICE_AVATTO_HA_XS01)

#include <esp_attr.h>
#include <esp_err.h>
#include <esp_ldo_regulator.h>
#include <esp_lcd_panel_io.h>
#include <esp_lcd_panel_ops.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

namespace DeviceAvattoHaXs01 {

namespace {

constexpr int kMipiPhyLdoChannel = 3;
constexpr int kMipiPhyLdoVoltageMv = 2500;  // esp_ldo channel 3 @ 2.5 V
// Longest wait for the refresh that confirms a framebuffer switch (one frame
// is about 17 ms), as the shared P4 presenter.
constexpr uint32_t kRefreshTimeoutMs = 50;

// The DPI driver calls it from its ISR, also with the cache off
// (test-p4-cache-safe-display): user_ctx is DsiDisplay::refresh_done_.
bool IRAM_ATTR on_refresh_done(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*,
                               void* user_ctx) {
  // When the panel read its frame: the waits before narrow writes
  // (p4_dsi_readout.h).
  p4_dsi_readout::noteRefresh();
  BaseType_t high_task_woken = pdFALSE;
  xSemaphoreGiveFromISR(static_cast<SemaphoreHandle_t>(user_ctx), &high_task_woken);
  return high_task_woken == pdTRUE;
}

bool succeeded(esp_err_t err, const char* step) {
  if (err == ESP_OK) return true;
  Serial.printf("[Device/AvattoHaXs01] DSI %s failed: %s\n", step, esp_err_to_name(err));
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
  dpi_cfg.in_color_format = LCD_COLOR_FMT_RGB565;
  // Two framebuffers (about 1 MB of PSRAM each): the second takes a hidden UI
  // frame (beginHiddenFrame), so a popup changing its color comes up whole
  // instead of in draw bands (user 2026-12-10, stripes on the 4B).
  dpi_cfg.num_fbs = 2;
  dpi_cfg.video_timing.h_size = _fb_width;
  dpi_cfg.video_timing.v_size = _fb_height;
  dpi_cfg.video_timing.hsync_pulse_width = timings_.hsync_pulse_width;
  dpi_cfg.video_timing.hsync_back_porch = timings_.hsync_back_porch;
  dpi_cfg.video_timing.hsync_front_porch = timings_.hsync_front_porch;
  dpi_cfg.video_timing.vsync_pulse_width = timings_.vsync_pulse_width;
  dpi_cfg.video_timing.vsync_back_porch = timings_.vsync_back_porch;
  dpi_cfg.video_timing.vsync_front_porch = timings_.vsync_front_porch;
  if (!succeeded(esp_lcd_new_panel_dpi(bus, &dpi_cfg, &panel_), "DPI panel")) return false;
  // IDF 6 switches DMA2D copies on at the created DPI panel (was the
  // use_dma2d flag of its configuration).
  if (!succeeded(esp_lcd_dpi_panel_enable_dma2d(panel_), "DPI DMA2D")) return false;

  for (size_t i = 0; i < _init_operations_len; ++i) {
    const lcd_init_cmd_t& op = _init_operations[i];
    if (!succeeded(esp_lcd_panel_io_tx_param(io, op.cmd, op.data, op.data_bytes),
                   "init command")) {
      return false;
    }
    vTaskDelay(pdMS_TO_TICKS(op.delay_ms));
  }
  if (!succeeded(esp_lcd_panel_init(panel_), "panel init")) return false;

  void* frame_buffer0 = nullptr;
  void* frame_buffer1 = nullptr;
  if (!succeeded(esp_lcd_dpi_panel_get_frame_buffer(panel_, 2, &frame_buffer0, &frame_buffer1),
                 "frame buffers")) {
    return false;
  }
  framebuffers_[0] = static_cast<uint16_t*>(frame_buffer0);
  framebuffers_[1] = static_cast<uint16_t*>(frame_buffer1);
  p4_dsi_readout::setPanelRows(static_cast<uint32_t>(_fb_height));
  shown_ = 0;
  _framebuffer = framebuffers_[0];

  // A refresh after a framebuffer switch says the panel scans the new one.
  // Without it the hidden frame stays off and the UI draws in sight as before.
  refresh_done_ = xSemaphoreCreateBinary();
  if (refresh_done_) {
    esp_lcd_dpi_panel_event_callbacks_t cbs = {};
    cbs.on_refresh_done = on_refresh_done;
    if (!succeeded(esp_lcd_dpi_panel_register_event_callbacks(panel_, &cbs, refresh_done_),
                   "refresh callback")) {
      vSemaphoreDelete(refresh_done_);
      refresh_done_ = nullptr;
    }
  }
  return _framebuffer != nullptr;
}

bool DsiDisplay::beginHiddenFrame() {
  // A page that only gives way shows a strip of the other framebuffer.
  if (sliding_ && display_slide::only_pulled()) endSlide(true);
  if (hidden_) return true;
  if (!panel_ || !refresh_done_ || !framebuffers_[0] || !framebuffers_[1]) return false;
  // The framebuffer out of sight may still be scanned until the refresh after
  // the last switch (as p4_dsi_camera_presenter finishPendingSwap).
  if (swap_pending_) {
    swap_pending_ = false;
    if (xSemaphoreTake(refresh_done_, pdMS_TO_TICKS(kRefreshTimeoutMs)) != pdTRUE) {
      Serial.println("[Device/AvattoHaXs01] DSI refresh not confirmed, frame drawn in sight");
      return false;
    }
  }
  _framebuffer = framebuffers_[shown_ ^ 1U];
  hidden_ = true;
  return true;
}

bool DsiDisplay::showHiddenFrame() {
  if (!hidden_ || sliding_) return false;
  hidden_ = false;
  const uint8_t drawn = shown_ ^ 1U;
  // Signals from before the switch say nothing about it.
  while (xSemaphoreTake(refresh_done_, 0) == pdTRUE) {
  }
  // A pointer into the panel's own framebuffer switches the scan to it (after
  // writing its cache back) instead of copying.
  const esp_err_t err = esp_lcd_panel_draw_bitmap(panel_, 0, 0, _fb_width, _fb_height,
                                                  framebuffers_[drawn]);
  if (err != ESP_OK) {
    // The panel keeps scanning the other one: the UI goes on there.
    _framebuffer = framebuffers_[shown_];
    Serial.printf("[Device/AvattoHaXs01] Hidden frame not shown: %s\n", esp_err_to_name(err));
    return false;
  }
  shown_ = drawn;
  swap_pending_ = true;
  return true;
}

p4_dsi_slide_engine::Surface DsiDisplay::slideSurface() const {
  return {panel_, {framebuffers_[0], framebuffers_[1]}, _fb_width, _fb_height, refresh_done_, "AvattoHaXs01"};
}

bool DsiDisplay::initSlides() { return panel_ && p4_dsi_slide_engine::init(slideSurface()); }

bool DsiDisplay::slideReady(PageWay way) const {
  return panel_ && !hidden_ && !sliding_ && p4_dsi_slide_engine::ready(way, p4_dsi_slide_engine::turn_of(_rotation));
}

bool DsiDisplay::beginSlide(PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge) {
  if (!slideReady(way) || !beginHiddenFrame()) return false;
  if (!p4_dsi_slide_engine::begin(slideSurface(), p4_dsi_slide_engine::turn_of(_rotation), way, head, strip, background, edge,
                                  _framebuffer, framebuffers_[shown_])) {
    _framebuffer = framebuffers_[shown_];
    hidden_ = false;
    return false;
  }
  sliding_ = true;
  // Without a page that comes the UI goes on in the one on show.
  if (display_slide::only_pulled()) {
    _framebuffer = framebuffers_[shown_];
    hidden_ = false;
  }
  return true;
}

void DsiDisplay::endSlide(bool forward) {
  if (!sliding_) return;
  sliding_ = false;
  if (display_slide::only_pulled()) {
    p4_dsi_slide_engine::end();
    return;
  }
  // The driver learns the new framebuffer before it reads on by itself, or it
  // would show the old one for a picture.
  if (forward) showHiddenFrame();
  p4_dsi_slide_engine::end();
}

}  // namespace DeviceAvattoHaXs01

#endif  // defined(DEVICE_AVATTO_HA_XS01)
