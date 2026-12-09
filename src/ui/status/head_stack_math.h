#pragma once

// The turn of the head's pile (head_stack.h) as plain numbers, the mockup's
// drawStack (build/design-mockups/notifications/interactive.html). No
// Arduino or LVGL dependency, so the host test compiles it.

#include <math.h>
#include <stdint.h>

namespace head_stack_math {

// How many rows row `index` of `count` lies behind the front when the pile
// is turned to `front` (0 = its first row in front, 1 = the second, any
// fraction on the way). Above count - 1 it wraps: a row less than one before
// the front is negative, on its way out upwards.
inline float behind(int index, float front, int count) {
  if (count < 2) return 0;
  float d = fmodf(static_cast<float>(index) - front, static_cast<float>(count));
  if (d < 0) d += static_cast<float>(count);
  if (d > static_cast<float>(count - 1)) d -= static_cast<float>(count);
  return d;
}

// Only the front row and the two behind it show.
inline bool hidden(float d) { return d > 2.01f; }

// How far down and in a row behind sits, in steps (0 front, 2 the last that
// peeks out); a leaving row keeps the front's shape.
inline float step(float d) { return d < 0 ? 0 : (d > 2 ? 2 : d); }

// A row's content fades out behind the front: gone at 5/8 of a row.
inline float content_shown(float d) {
  if (d <= 0) return 1;
  const float shown = 1 - d * 1.6f;
  return shown < 0 ? 0 : shown;
}

// Where a dragged pile comes to rest: the whole rows the finger carried it
// from `from`, and one more once it is a quarter of a row into the next
// (user 2026-12-10, b776: with the nearest row a short swipe fell back, half
// a card's way was needed; with a flick a small move ran a row too far).
inline float rest_dragged(float from, float front) {
  const float way = front - from;
  const float whole = way < 0 ? -floorf(-way) : floorf(way);
  const float rest = way - whole;
  const float step = rest >= 0.25f ? 1.0f : (rest <= -0.25f ? -1.0f : 0.0f);
  return roundf(from) + whole + step;
}

// The finger's way in rows once it is no tap any more: the way up to `slop`
// does not count, so the pile starts under the finger without a jump.
inline float dragged_rows(int way_px, int slop_px, int row_px) {
  const int past = way_px > slop_px ? way_px - slop_px : (way_px < -slop_px ? way_px + slop_px : 0);
  return row_px > 0 ? static_cast<float>(past) / row_px : 0;
}

// A pressed row: the head bar's press pill, the icon color at 31/255 over
// the row's own (home_bar.cpp).
inline uint32_t press_tint(uint32_t rest, uint32_t icon) {
  uint32_t out = 0;
  for (int shift = 0; shift <= 16; shift += 8) {
    const uint32_t a = (icon >> shift) & 0xFF;
    const uint32_t b = (rest >> shift) & 0xFF;
    out |= ((a * 31 + b * 224 + 127) / 255) << shift;
  }
  return out;
}

// One touch turns the pile one row at most: `front` kept within a row of
// `from`, the row that was in front when the finger came down.
inline float one_row(float from, float front) {
  return front > from + 1 ? from + 1 : (front < from - 1 ? from - 1 : front);
}

// The front row's index at `front`.
inline int front_index(float front, int count) {
  if (count < 1) return 0;
  const int turned = static_cast<int>(lroundf(front)) % count;
  return turned < 0 ? turned + count : turned;
}

// The whole turn nearest to `front`: the way back to the first row.
inline float home(float front, int count) {
  const float n = static_cast<float>(count < 1 ? 1 : count);
  return roundf(front / n) * n;
}

}  // namespace head_stack_math
