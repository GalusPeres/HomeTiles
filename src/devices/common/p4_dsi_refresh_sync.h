#pragma once

#include <cstdint>

// The DSI panel reads the framebuffer row by row, 60 times a second, while
// the UI writes small areas into it whenever one is drawn. A write that the
// read-out crosses shows for one panel frame as two pictures side by side:
// rows already read keep the older one. On a quickly dragged brightness bar
// the two pictures' edges lie 15-20 px apart, which reads as a strip ahead of
// the bar (V2 videos 2026-12-09; 116 drawn frames per second on a 60 Hz
// panel).
//
// So a small area is written back when the read-out is not about to cross
// its rows: at once if the read-out is past them or far enough ahead of
// them, else after it has passed.
namespace p4_dsi_refresh_sync {

// Microseconds to wait before a write-back of framebuffer rows
// first_row..last_row that takes copy_us. phase_us is the time since the
// panel finished its last frame, period_us one frame, panel_rows the
// framebuffer's height. The blanking time is not modelled; margin_us covers
// it.
inline uint32_t wait_before_copy_us(uint32_t phase_us, uint32_t period_us, uint32_t panel_rows,
                                    uint32_t first_row, uint32_t last_row, uint32_t copy_us) {
  const uint32_t margin_us = 300;
  if (period_us == 0 || panel_rows == 0 || last_row < first_row) return 0;
  const uint32_t in_frame_us = phase_us % period_us;
  const uint32_t reading_row = in_frame_us * panel_rows / period_us;
  if (reading_row > last_row) {
    // Past the area: the next frame reaches it after the rest of this one.
    return 0;
  }
  if (reading_row < first_row) {
    const uint32_t rows_until = first_row - reading_row;
    const uint32_t until_first_us = rows_until * period_us / panel_rows;
    if (until_first_us > copy_us + margin_us) return 0;
  }
  const uint32_t rows_left = last_row + 1 - reading_row;
  return rows_left * period_us / panel_rows + margin_us;
}

}  // namespace p4_dsi_refresh_sync
