#pragma once

#include <cstdint>

// After the user's own change a popup holds remote updates back for a
// while, so an older state from Home Assistant does not pull a slider
// back. The end is a millis() value; 0 means no block.
//
// The popups are kept between openings, so the end of the last change stays
// stored. A block therefore only holds while its end lies ahead by no more
// than the block's own length. An end compared as a plain number lies ahead
// again once millis() wraps (49.7 days of uptime), one compared by signed
// difference 24.8 days after the last change; in both cases an open popup
// ignored changes made elsewhere until its next touch.
namespace popup_remote_block {

// Milliseconds left of the block, 0 when there is none or it is over.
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

}  // namespace popup_remote_block
