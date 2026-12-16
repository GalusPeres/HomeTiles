#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#if defined(ESP_PLATFORM)
#include <esp_heap_caps.h>
#endif

// The day of every Sensor graph tile, kept per entity and not per page (user
// 2026-12-09, V2: "wenn ich wieder auf PV wechsle, bauen sich die Graphen
// auf"). A graph asked for its day only while its page was shown, one tile
// every 0.3 s, and an answer that came after the page was left was dropped:
// a page of eight graphs filled up over several visits, and a page built
// again started empty. Every day answer is kept here, a graph without its
// day takes the kept one at once, and the graphs of pages that are built but
// not shown are asked for ahead, one at a time.
//
// Bounded: kSlots entities, the one unused for longest makes room. Table and
// answers live in PSRAM; without that memory nothing is kept and the tiles
// ask as before. Loop task only.
namespace tile_graph_days {

constexpr size_t kSlots = 48;
constexpr size_t kEntityBytes = 128;
constexpr size_t kMaxBytes = 8U * 1024U;
// A wanted day that did not come (the Bridge not ready yet, a timeout) is
// asked for again after this long.
constexpr uint32_t kAskAgainMs = 60UL * 1000UL;

struct Day {
  char entity[kEntityBytes];
  char* payload;
  uint32_t kept_ms;
  uint32_t used_ms;
  uint32_t asked_ms;
  bool asked;
};

namespace detail {

inline void* take(size_t bytes) {
#if defined(ESP_PLATFORM)
  return heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
#else
  return malloc(bytes);
#endif
}

inline void give(void* memory) {
#if defined(ESP_PLATFORM)
  heap_caps_free(memory);
#else
  free(memory);
#endif
}

inline Day*& table() {
  static Day* days = nullptr;
  return days;
}

// Entity ids compare without case, like the tiles do.
inline bool same_entity(const char* a, const char* b) {
  for (;; ++a, ++b) {
    const char x = *a >= 'A' && *a <= 'Z' ? static_cast<char>(*a + 32) : *a;
    const char y = *b >= 'A' && *b <= 'Z' ? static_cast<char>(*b + 32) : *b;
    if (x != y) return false;
    if (!x) return true;
  }
}

inline Day* find(const char* entity) {
  Day* days = table();
  if (!days || !entity || !*entity) return nullptr;
  for (size_t i = 0; i < kSlots; ++i) {
    if (days[i].entity[0] && same_entity(days[i].entity, entity)) return &days[i];
  }
  return nullptr;
}

// The entity's entry: its own, a free one, or the one unused for longest.
inline Day* entry(const char* entity, uint32_t now) {
  if (!entity || !*entity || strlen(entity) >= kEntityBytes) return nullptr;
  if (Day* found = find(entity)) return found;
  Day*& days = table();
  if (!days) {
    days = static_cast<Day*>(take(kSlots * sizeof(Day)));
    if (!days) return nullptr;
    memset(days, 0, kSlots * sizeof(Day));
  }
  Day* slot = nullptr;
  for (size_t i = 0; i < kSlots; ++i) {
    if (!days[i].entity[0]) {
      slot = &days[i];
      break;
    }
    if (!slot || static_cast<uint32_t>(now - days[i].used_ms) > static_cast<uint32_t>(now - slot->used_ms)) {
      slot = &days[i];
    }
  }
  if (slot->payload) give(slot->payload);
  memset(slot, 0, sizeof(Day));
  strcpy(slot->entity, entity);
  slot->used_ms = now;
  return slot;
}

// An answer with at least one value: an empty one (a failed or refused
// request) never replaces a kept day.
inline bool has_values(const char* payload) {
  const char* at = payload ? strstr(payload, "\"values\"") : nullptr;
  at = at ? strchr(at, '[') : nullptr;
  if (!at) return false;
  for (++at; *at == ' ' || *at == '\t' || *at == '\r' || *at == '\n'; ++at) {
  }
  return *at != '\0' && *at != ']';
}

}  // namespace detail

// A graph tile for the entity was built, on a shown page or one prepared.
inline void want(const char* entity, uint32_t now) {
  if (Day* day = detail::entry(entity, now)) day->used_ms = now;
}

// A day's answer for the entity. The kept answer handed back (a graph filled
// from here) stays as it is, with its age.
inline void keep(const char* entity, const char* payload, uint32_t now) {
  if (!payload || !detail::has_values(payload)) return;
  const size_t length = strlen(payload);
  if (length > kMaxBytes) return;
  Day* day = detail::entry(entity, now);
  if (!day || day->payload == payload) return;
  char* copy = static_cast<char*>(detail::take(length + 1));
  if (!copy) return;
  memcpy(copy, payload, length + 1);
  if (day->payload) detail::give(day->payload);
  day->payload = copy;
  day->kept_ms = now;
}

// The entity's kept day and its age, or null.
inline const char* day(const char* entity, uint32_t now, uint32_t& age_ms) {
  Day* found = detail::find(entity);
  if (!found || !found->payload) return nullptr;
  found->used_ms = now;
  age_ms = static_cast<uint32_t>(now - found->kept_ms);
  return found->payload;
}

// A wanted entity that was not asked for lately, marked as asked now: one
// without its day first, else the one whose kept day is oldest and at least
// refresh_ms old (0 = a kept day is never asked for again). So the graphs of
// a page that is not shown have a current day when the page comes (user
// 2026-12-16, V2: after ten minutes on Home the PV page showed its kept days
// and then drew every graph again, one every 0.3 s). Null when there is none.
inline const char* ask_next(uint32_t now, uint32_t refresh_ms = 0) {
  Day* days = detail::table();
  Day* oldest = nullptr;
  uint32_t oldest_age = 0;
  for (size_t i = 0; days && i < kSlots; ++i) {
    Day& d = days[i];
    if (!d.entity[0]) continue;
    if (d.asked && static_cast<uint32_t>(now - d.asked_ms) < kAskAgainMs) continue;
    if (!d.payload) {
      d.asked = true;
      d.asked_ms = now;
      return d.entity;
    }
    const uint32_t age = static_cast<uint32_t>(now - d.kept_ms);
    if (!refresh_ms || age < refresh_ms) continue;
    if (!oldest || age > oldest_age) {
      oldest = &d;
      oldest_age = age;
    }
  }
  if (!oldest) return nullptr;
  oldest->asked = true;
  oldest->asked_ms = now;
  return oldest->entity;
}

}  // namespace tile_graph_days
