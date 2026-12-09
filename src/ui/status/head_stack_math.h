#pragma once

// The turn of the head's pile (head_stack.h) as plain numbers, the mockup's
// drawStack (build/design-mockups/notifications/interactive.html). No
// Arduino or LVGL dependency, so the host test compiles it.

#include <math.h>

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

// Where a released pile comes to rest: on a whole row, at most three rows on
// from where the finger let go. `rows_per_ms` is the drag's last speed.
inline float rest_after(float front, float rows_per_ms) {
  float run = rows_per_ms * 160.0f;
  run = run > 3 ? 3 : (run < -3 ? -3 : run);
  return roundf(front + run);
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
