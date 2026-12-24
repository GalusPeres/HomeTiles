#pragma once

#include <Arduino.h>

#include "src/devices/common/touch_direct.h"

// Test builds only: how far the touch chip's place was behind the finger
// (touch_direct.h), so a log tells whether a board's chip is of that kind.
namespace touch_direct_log {

#if defined(HOMETILES_TEST_BETA) || defined(HOMETILES_TEST_BUILD)

// Once per touch that lasted or that went by the chip's place.
inline void lifted(const DirectTouch& direct) {
  const DirectTouch::Touch& t = direct.touch();
  if (t.used && t.reports < 12) return;
  Serial.printf("[Touch/S3] %s: start chip %ld,%ld own %ld,%ld weight %ld", t.used ? "Direct" : "Chip's place", static_cast<long>(t.chip_x),
                static_cast<long>(t.chip_y), static_cast<long>(t.own_x), static_cast<long>(t.own_y), static_cast<long>(t.weight));
  if (t.used && t.reports) {
    Serial.printf(", chip behind by %ld px on average, %ld at most, %lu reports, %lu skipped", static_cast<long>(t.behind_sum / static_cast<int32_t>(t.reports)),
                  static_cast<long>(t.behind_most), static_cast<unsigned long>(t.reports), static_cast<unsigned long>(t.skipped));
  }
  Serial.println();
}

// A panel of another size has another grid. What stands at the same place in
// its chip's memory where touches start, for the first few of them.
template <typename Read>
void started(Read&& read, int32_t chip_x, int32_t chip_y) {
  static uint8_t left = 40;
  if (!left) return;
  --left;
  uint8_t bytes[DirectTouch::kBytes] = {};
  if (!read(DirectTouch::kRegister, bytes, sizeof(bytes))) return;
  int32_t word[3];
  for (int i = 0; i < 3; ++i) {
    word[i] = static_cast<int32_t>(static_cast<uint32_t>(bytes[4 * i]) | static_cast<uint32_t>(bytes[4 * i + 1]) << 8 |
                                   static_cast<uint32_t>(bytes[4 * i + 2]) << 16 | static_cast<uint32_t>(bytes[4 * i + 3]) << 24);
  }
  Serial.printf("[Touch/S3] Start at %ld,%ld: memory %ld %ld %ld\n", static_cast<long>(chip_x), static_cast<long>(chip_y),
                static_cast<long>(word[0]), static_cast<long>(word[1]), static_cast<long>(word[2]));
}

#else

inline void lifted(const DirectTouch&) {}
template <typename Read>
void started(Read&&, int32_t, int32_t) {}

#endif

}  // namespace touch_direct_log
