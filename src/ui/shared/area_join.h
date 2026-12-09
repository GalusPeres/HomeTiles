#pragma once

#include <lvgl.h>

// Panels without a second frame buffer show every marked area the moment it
// is drawn, one after the other. LVGL joins two overlapping areas only when
// the joined one is smaller than both together, so a pressed tile that sticks
// out from under an opening popup stayed an area of its own and came up as a
// box, a piece of the popup in it, before the popup itself (V2 log
// 2026-12-09: Weather popup 800x800 plus the 404x320 tile, 730240 px).
//
// Joining them into one area drew 829600 px and took 20 ms longer (b722).
// So the smaller area only loses the part the larger one draws anyway, where
// what is left is still one rectangle: fewer pixels, and no piece of the
// popup ahead of the popup.
namespace area_join {

void attach(lv_display_t* display);

// Cuts from `small` what `large` covers, if the rest is one rectangle.
// Returns whether it was cut. Areas that do not overlap, a small one wholly
// inside (LVGL joins that itself) and an L-shaped rest stay as they are.
inline bool cut_overlap(const lv_area_t& large, lv_area_t& small) {
  if (small.x1 > large.x2 || small.x2 < large.x1 || small.y1 > large.y2 || small.y2 < large.y1) return false;
  const bool rows_inside = small.y1 >= large.y1 && small.y2 <= large.y2;
  const bool columns_inside = small.x1 >= large.x1 && small.x2 <= large.x2;
  if (rows_inside == columns_inside) return false;
  if (rows_inside) {
    if (small.x1 >= large.x1) small.x1 = large.x2 + 1;
    else if (small.x2 <= large.x2) small.x2 = large.x1 - 1;
    else return false;
  } else {
    if (small.y1 >= large.y1) small.y1 = large.y2 + 1;
    else if (small.y2 <= large.y2) small.y2 = large.y1 - 1;
    else return false;
  }
  return true;
}

}  // namespace area_join
