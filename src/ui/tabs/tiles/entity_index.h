#pragma once

#include <stddef.h>
#include <stdint.h>

// Finds an entity in the state cache (tab_tiles_unified.cpp). The cache was
// read from its start, entry by entry and letter by letter, for every state
// that came and for every tile of a page that is shown: 0.3 to 0.4 ms a tile
// with some 150 entities ("switch steps" states=2.6 to 5.4 ms on V2 and S3).
// The ids' hashes lie side by side, eight or sixteen in one line of the CPU's
// cache, and only an entry with the right one is compared.
namespace entity_index {

// FNV-1a without upper and lower case, as the ids are compared.
inline uint32_t hash(const char* id) {
  uint32_t value = 2166136261u;
  for (; id && *id; ++id) {
    uint8_t c = static_cast<uint8_t>(*id);
    if (c >= 'A' && c <= 'Z') c = static_cast<uint8_t>(c + ('a' - 'A'));
    value = (value ^ c) * 16777619u;
  }
  return value;
}

// The first place in `hashes` with `wanted` that `same(place)` agrees to;
// `count` when there is none.
template <typename Same>
inline size_t find(const uint32_t* hashes, size_t count, uint32_t wanted, Same same) {
  for (size_t i = 0; i < count; ++i) {
    if (hashes[i] == wanted && same(i)) return i;
  }
  return count;
}

}  // namespace entity_index
