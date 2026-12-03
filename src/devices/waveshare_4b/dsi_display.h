#pragma once

#include "src/devices/device_select.h"

#if defined(DEVICE_WAVESHARE_4B)

#include <Arduino_GFX_Library.h>
#include <esp_lcd_mipi_dsi.h>
#include <stdint.h>

namespace DeviceWaveshare4B {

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

 private:
  DsiTimings timings_;
  esp_lcd_panel_handle_t panel_ = nullptr;
};

}  // namespace DeviceWaveshare4B

#endif  // defined(DEVICE_WAVESHARE_4B)
