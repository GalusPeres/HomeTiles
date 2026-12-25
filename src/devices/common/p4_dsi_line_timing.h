#pragma once

#include <cmath>
#include <cstdint>

// The DSI host and its bridge have to agree when a line's picture starts.
//
// The ESP32-P4 divides the pixel clock from 240 MHz by a whole number: 52, 51.2
// and 51 MHz all become 48. ESP-IDF 6.1.1 (mipi_dsi_hal.c) keeps the refresh
// rate by taking pixels off the bridge's front porch, but goes on counting the
// host's sync and back porch in the clock that was asked for. The host then
// starts a line's picture before the bridge has it: 0.3 us early at 52 MHz. On
// chip revision 3.x that can leave the panel with a single color instead of the
// picture; Espressif fixed it on 2026-10-13 (espressif/esp-idf#19188, "align
// host horizontal timing with the real DPI clock").
//
// match() writes the same three values as the fixed driver, for a clock that
// comes out slower than asked. A clock that divides evenly, or comes out
// faster (the host starts later than the bridge then), stays as it is.
namespace p4_dsi_line_timing {

constexpr float kSourceMhz = 240.0f;

// One line of the host, in its byte clocks (a lane's bits / 8).
struct Line {
  uint32_t sync, back, total;
};

inline float real_mhz(float asked_mhz) { return kSourceMhz / std::round(kSourceMhz / asked_mhz); }

inline bool slower_than_asked(float asked_mhz) { return real_mhz(asked_mhz) < asked_mhz - 0.01f; }

// The line at the real pixel clock, as long as the bridge's.
inline Line host_line(uint32_t sync, uint32_t back, uint32_t width, uint32_t front, float asked_mhz, float lane_mbps) {
  const float real = real_mhz(asked_mhz), bytes = lane_mbps / real / 8.0f;
  const float bridge_total = std::round(real / asked_mhz * static_cast<float>(sync + back + width + front));
  return {static_cast<uint32_t>(std::round(sync * bytes)), static_cast<uint32_t>(std::round(back * bytes)),
          static_cast<uint32_t>(std::round(bridge_total * bytes))};
}

}  // namespace p4_dsi_line_timing

#ifndef P4_DSI_LINE_TIMING_HOST_TEST
#include <Arduino.h>
#include <esp_lcd_mipi_dsi.h>
#include <soc/mipi_dsi_host_struct.h>

namespace p4_dsi_line_timing {

// Between creating the panel (it sets the driver's own values) and
// esp_lcd_panel_init, which starts the picture.
inline void match(const esp_lcd_dpi_panel_config_t& config, float lane_mbps) {
  if (!slower_than_asked(config.dpi_clock_freq_mhz)) return;
  const auto& timing = config.video_timing;
  const Line line = host_line(timing.hsync_pulse_width, timing.hsync_back_porch, timing.h_size,
                              timing.hsync_front_porch, config.dpi_clock_freq_mhz, lane_mbps);
  MIPI_DSI_HOST.vid_hsa_time.vid_hsa_time = line.sync;
  MIPI_DSI_HOST.vid_hbp_time.vid_hbp_time = line.back;
  MIPI_DSI_HOST.vid_hline_time.vid_hline_time = line.total;
  Serial.printf("[Device] DSI host line matches the real %.1f MHz (asked %.1f): sync=%lu back=%lu total=%lu\n",
                real_mhz(config.dpi_clock_freq_mhz), config.dpi_clock_freq_mhz, static_cast<unsigned long>(line.sync),
                static_cast<unsigned long>(line.back), static_cast<unsigned long>(line.total));
}

}  // namespace p4_dsi_line_timing
#endif
