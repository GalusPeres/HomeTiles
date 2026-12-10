#pragma once

#include <stddef.h>
#include <stdint.h>

#include "src/audio/voice_timer_contract.h"

// A Timer tile's preset (user 2026-12-10, mockup
// build/design-mockups/timer/index.html): the Web Admin's "Length:" in
// seconds, kept in Tile::sensor_gauge_min (tile_config.cpp leaves the Timer's
// gauge range alone). 0 is a link tile: it opens the status card. A preset
// tile starts a timer named like the tile and shows it while it runs; the
// timer it shows is the soonest one carrying that name. No LVGL here: the
// host tests run it.
namespace timer_preset {

// The stored length, 0 (a link tile) up to the longest timer.
inline uint32_t seconds_of(int32_t stored) {
  if (stored <= 0) return 0;
  const uint32_t value = static_cast<uint32_t>(stored);
  return value > voice_timer::kMaxSeconds ? voice_timer::kMaxSeconds : value;
}

// The timer's name from the tile's title: line breaks become spaces, the
// ends lose their spaces, cut to the protocol's name length on a whole UTF-8
// character. Empty without a title.
inline void name_of(const char* title, char* out, size_t size) {
  if (!out || !size) return;
  out[0] = '\0';
  if (!title) return;
  const size_t limit = size - 1 < voice_timer::kMaxNameBytes ? size - 1 : voice_timer::kMaxNameBytes;
  while (*title == ' ' || *title == '\n' || *title == '\r' || *title == '\t') ++title;
  size_t used = 0;
  for (const char* c = title; *c && used < limit; ++c) {
    out[used++] = (*c == '\n' || *c == '\r' || *c == '\t') ? ' ' : *c;
  }
  // A cut inside a multi-byte character drops its lead bytes.
  if (title[used] && used > 0) {
    size_t start = used;
    while (start > 0 && (static_cast<uint8_t>(out[start - 1]) & 0xC0) == 0x80) --start;
    if (start > 0 && (static_cast<uint8_t>(out[start - 1]) & 0x80)) {
      const uint8_t lead = static_cast<uint8_t>(out[start - 1]);
      const size_t length = (lead & 0xE0) == 0xC0 ? 2 : (lead & 0xF0) == 0xE0 ? 3 : (lead & 0xF8) == 0xF0 ? 4 : 1;
      if (used - (start - 1) < length) used = start - 1;
    }
  }
  while (used > 0 && out[used - 1] == ' ') --used;
  out[used] = '\0';
}

// Whether a timer's name is the tile's: equal ignoring ASCII case and the
// spaces at the ends (Home Assistant may hand a name back lower case, as
// heard).
inline bool same_name(const char* timer_name, const char* tile_name) {
  if (!timer_name || !tile_name || !tile_name[0]) return false;
  while (*timer_name == ' ') ++timer_name;
  const char* a = timer_name;
  const char* b = tile_name;
  for (; *a && *b; ++a, ++b) {
    char x = *a, y = *b;
    if (x >= 'A' && x <= 'Z') x = static_cast<char>(x - 'A' + 'a');
    if (y >= 'A' && y <= 'Z') y = static_cast<char>(y - 'A' + 'a');
    if (x != y) return false;
  }
  while (*a == ' ') ++a;
  return !*a && !*b;
}

// The share of the bar a running timer fills: its time left of its length,
// in bar pixels.
inline int fill_width(int width, uint32_t left_s, uint32_t total_s) {
  if (width <= 0 || !total_s) return 0;
  const uint32_t shown = left_s < total_s ? left_s : total_s;
  return static_cast<int>(static_cast<uint64_t>(width) * shown / total_s);
}

}  // namespace timer_preset
