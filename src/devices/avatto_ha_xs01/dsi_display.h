#pragma once

#include "src/devices/device_select.h"

#if defined(DEVICE_AVATTO_HA_XS01)

#include <Arduino_GFX_Library.h>
#include <esp_lcd_mipi_dsi.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <stdint.h>

#include "src/devices/common/p4_dsi_slide_engine.h"

namespace DeviceAvattoHaXs01 {

// The MIPI DSI PHY clock for this build. Pre-v3 ESP32-P4 builds accept
// PLL_F20M (what Arduino_GFX always uses); v3.x builds accept XTAL/APLL/CPLL/
// SPLL/MPLL only and abort on PLL_F20M in the clock-source switch (#174), as
// the 8-inch v3 image found (#140).
mipi_dsi_phy_pllref_clock_source_t dsiPhyClockSource();

struct DsiTimings {
  uint32_t hsync_pulse_width;
  uint32_t hsync_back_porch;
  uint32_t hsync_front_porch;
  uint32_t vsync_pulse_width;
  uint32_t vsync_back_porch;
  uint32_t vsync_front_porch;
  uint32_t prefer_speed;
  uint32_t lane_bit_rate;
};

// Arduino_GFX's DSI display with its own panel bring-up. The library's
// Arduino_ESP32DSIPanel fixes the PHY clock to PLL_F20M, which v3 silicon
// rejects; begin() here builds the same bus, DBI IO and DPI panel with
// dsiPhyClockSource(). All drawing stays the library's.
class DsiDisplay : public Arduino_DSI_Display {
 public:
  DsiDisplay(int16_t w, int16_t h, const DsiTimings& timings, uint8_t rotation,
             bool auto_flush, int8_t rst, const lcd_init_cmd_t* init_operations,
             size_t init_operations_len);

  bool begin(int32_t speed = GFX_NOT_DEFINED) override;

  // One whole UI frame drawn out of sight and shown at once
  // (hidden_ui_frame.h, as the shared P4 presenter does for the other P4
  // boards): from beginHiddenFrame() on the library draws into the panel's
  // second framebuffer, which the panel does not read; showHiddenFrame() makes
  // the panel scan that one from its next refresh on, and drawing goes on
  // there. The caller redraws the whole screen in between; nothing is copied.
  bool beginHiddenFrame();
  bool showHiddenFrame();
  bool hiddenFrame() const { return hidden_; }

  // The page that follows the finger (display_slide.h): the new one is drawn
  // out of sight while the panel shows parts of both. initSlides(): once, after
  // the panel runs. endSlide(true): the new page stays; false: the panel shows
  // the old one again, and the UI, still out of sight, is drawn anew.
  bool initSlides();
  bool slideReady(PageWay way) const;
  bool beginSlide(PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge);
  void endSlide(bool forward);
  bool sliding() const { return sliding_; }

 private:
  p4_dsi_slide_engine::Surface slideSurface() const;
  DsiTimings timings_;
  esp_lcd_panel_handle_t panel_ = nullptr;
  // The panel's two framebuffers; shown_ is the one it scans.
  uint16_t* framebuffers_[2] = {nullptr, nullptr};
  uint8_t shown_ = 0;
  bool hidden_ = false;
  // A switch asked for and not yet confirmed by a refresh: the other
  // framebuffer may still be scanned until then.
  bool swap_pending_ = false;
  bool sliding_ = false;
  SemaphoreHandle_t refresh_done_ = nullptr;
};

}  // namespace DeviceAvattoHaXs01

#endif  // defined(DEVICE_AVATTO_HA_XS01)
