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
// Returns whether it was cut. Areas that do not overlap, two that LVGL joins
// itself (joined smaller than both together), a small one wholly
// inside (LVGL joins that itself) and an L-shaped rest stay as they are.
inline bool cut_overlap(const lv_area_t& large, lv_area_t& small) {
  if (small.x1 > large.x2 || small.x2 < large.x1 || small.y1 > large.y2 || small.y2 < large.y1) return false;
  // Two areas LVGL joins itself stay whole: it joins what overlaps when the
  // joined area is smaller than both together. Cut apart they no longer
  // overlap, LVGL leaves them apart, and the rest of the smaller one came up
  // alone: a dragged brightness bar marked twice in one frame showed a strip
  // of its new edge ahead of the bar (V2 log 2026-12-09: 160x80@560,411 and
  // 160x106@560,369).
  const int32_t join_x1 = small.x1 < large.x1 ? small.x1 : large.x1;
  const int32_t join_y1 = small.y1 < large.y1 ? small.y1 : large.y1;
  const int32_t join_x2 = small.x2 > large.x2 ? small.x2 : large.x2;
  const int32_t join_y2 = small.y2 > large.y2 ? small.y2 : large.y2;
  const int32_t joined = (join_x2 - join_x1 + 1) * (join_y2 - join_y1 + 1);
  const int32_t both = (small.x2 - small.x1 + 1) * (small.y2 - small.y1 + 1) +
                       (large.x2 - large.x1 + 1) * (large.y2 - large.y1 + 1);
  if (joined < both) return false;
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
