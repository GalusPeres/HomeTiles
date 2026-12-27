#pragma once

#include <stdint.h>

// The memory a scrolled list lies in while the panel moves it
// (display_slide.h, ListRing): it holds some more rows than the window shows,
// and row n of the list lies where row n + rows did. So a step writes only the
// rows that come in, and what is on show stays where it is. Pure.
namespace list_ring {

constexpr int32_t place(int32_t row, int32_t rows) {
  const int32_t rest = row % rows;
  return rest < 0 ? rest + rows : rest;
}

// Rows of the list as stretches of the memory: fn(place, first of them, rows).
template <typename Fn>
inline void stretches(int32_t row, int32_t count, int32_t rows, Fn fn) {
  int32_t at = place(row, rows);
  for (int32_t done = 0; done < count;) {
    const int32_t left = count - done;
    const int32_t here = left < rows - at ? left : rows - at;
    fn(at, done, here);
    done += here;
    at = 0;
  }
}

// How many rows to hold for a window of that height: a quick flick goes a
// hundred rows and more in one picture, and none of those on show may be
// written over. Whole eights.
constexpr int32_t rows_for(int32_t window) {
  const int32_t more = window / 2 < 160 ? 160 : window / 2;
  return (window + more + 7) / 8 * 8;
}

}  // namespace list_ring
