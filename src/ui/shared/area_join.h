#pragma once

#include <lvgl.h>

// Panels without a second frame buffer show every marked area the moment it
// is drawn, one after the other. LVGL joins two overlapping areas only when
// the joined one is smaller than both together, so a pressed tile that sticks
// out from under an opening popup stayed an area of its own and came up as a
// box, a piece of the popup in it, before the popup itself (V2 log
// 2026-12-09: Weather popup 800x800 plus the 404x320 tile, 793280 px in 2-4
// areas).
//
// Before LVGL's own joining, overlapping areas are joined here as well when
// the joined area is at most an eighth larger than the two: one pass from
// top to bottom for a few percent more pixels.
namespace area_join {

void attach(lv_display_t* display);

// Whether two areas of these sizes are joined into one of joined_size.
inline bool worth_joining(uint32_t first_size, uint32_t second_size, uint32_t joined_size) {
  const uint32_t both = first_size + second_size;
  return joined_size <= both + both / 8;
}

}  // namespace area_join
