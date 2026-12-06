#pragma once

#include <cstdint>

// A time window that ends at a millis() value: a tile or popup holding its
// own value against Home Assistant echoes, a notice, a lockout. 0 means no
// window.
//
// Tiles and popups are kept, so the end of the last window stays stored. A
// window therefore only counts while its end lies ahead by no more than the
// window's own length. An end compared as a plain number lies ahead again
// once millis() wraps (49.7 days of uptime), one compared by signed
// difference 24.8 days after it passed: a tile then showed its held value
// again instead of the reported state, and a popup ignored changes made
// elsewhere, until the next touch.
namespace time_window {

// Milliseconds left of the window, 0 when there is none or it is over.
inline uint32_t remaining_ms(uint32_t until_ms, uint32_t now_ms,
                             uint32_t length_ms) {
  if (until_ms == 0) return 0;
  // Wraps to a huge number once the end has passed.
  const uint32_t left = until_ms - now_ms;
  return left <= length_ms ? left : 0;
}

inline bool active(uint32_t until_ms, uint32_t now_ms, uint32_t length_ms) {
  return remaining_ms(until_ms, now_ms, length_ms) != 0;
}

}  // namespace time_window
