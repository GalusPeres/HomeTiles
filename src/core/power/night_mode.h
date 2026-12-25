#pragma once

#include <stdint.h>
#include <stdio.h>

// The night mode (#75): between two times of day the display is dimmer or off
// while nobody touches it. A touch brightens it for a while. The rules without
// the panel (host test: test-night-mode.mjs); PowerManager applies them.
namespace night_mode {

enum class Mode : uint8_t {
  Normal = 0,  // the night changes nothing
  Dim = 1,     // the display stays on, dimmer
  Off = 2,     // the display sleeps
};
constexpr uint8_t kModeCount = 3;
// The modes in Home Assistant's select and on the topic.
constexpr const char* kModeIds[kModeCount] = {"normal", "dim", "off"};

constexpr uint16_t kDayMinutes = 24 * 60;

// Plain values: DeviceConfig is cleared with memset and compared field by field.
struct Settings {
  uint8_t mode;             // Mode
  uint16_t start;           // minutes after midnight
  uint16_t end;             // minutes after midnight, may lie on the next day
  uint8_t brightness_pct;   // Dim: while nobody touches it
  uint8_t touch_pct;        // after a touch, never above the normal brightness
  uint16_t after_seconds;   // without a touch until it is dark again
};

constexpr Settings kDefaults = {static_cast<uint8_t>(Mode::Normal), 22 * 60, 7 * 60, 5, 40, 30};

inline bool same(const Settings& a, const Settings& b) {
  return a.mode == b.mode && a.start == b.start && a.end == b.end && a.brightness_pct == b.brightness_pct &&
         a.touch_pct == b.touch_pct && a.after_seconds == b.after_seconds;
}

inline uint8_t percent(int value, uint8_t fallback) {
  return value < 1 || value > 100 ? fallback : static_cast<uint8_t>(value);
}

// Stored or sent values that make no sense fall back to the defaults;
// `after_seconds` is normalized by the caller (the sleep steps).
inline Settings normalized(Settings s) {
  if (s.mode >= kModeCount) s.mode = kDefaults.mode;
  if (s.start >= kDayMinutes) s.start = kDefaults.start;
  if (s.end >= kDayMinutes) s.end = kDefaults.end;
  s.brightness_pct = percent(s.brightness_pct, kDefaults.brightness_pct);
  s.touch_pct = percent(s.touch_pct, kDefaults.touch_pct);
  return s;
}

// Night at `minute` after midnight, also over midnight. The same time twice
// is no night at all.
inline bool inside(uint16_t start, uint16_t end, int minute) {
  if (start == end || minute < 0) return false;
  return start < end ? minute >= start && minute < end : minute >= start || minute < end;
}

// `minute` is negative while the panel does not know the local time.
inline bool active(const Settings& s, int minute) {
  return s.mode != static_cast<uint8_t>(Mode::Normal) && inside(s.start, s.end, minute);
}

enum class Level : uint8_t {
  Day,      // the normal brightness
  Touched,  // at night, for a while after a touch
  Resting,  // at night, nobody there (Dim)
};

// The level after `idle_ms` without a touch. With the display off at night
// the panel sleeps instead of resting (sleep_after_ms).
inline Level level(const Settings& s, int minute, uint32_t idle_ms) {
  if (!active(s, minute)) return Level::Day;
  if (s.mode == static_cast<uint8_t>(Mode::Dim) && idle_ms >= static_cast<uint32_t>(s.after_seconds) * 1000U) {
    return Level::Resting;
  }
  return Level::Touched;
}

// How long the panel stays awake without a touch: `normal_ms` is the panel's
// own setting (0xFFFFFFFF: never), the night's comes first when it is shorter.
inline uint32_t sleep_after_ms(const Settings& s, int minute, uint32_t normal_ms) {
  if (s.mode != static_cast<uint8_t>(Mode::Off) || !active(s, minute)) return normal_ms;
  const uint32_t night_ms = static_cast<uint32_t>(s.after_seconds) * 1000U;
  return night_ms < normal_ms ? night_ms : normal_ms;
}

// The backlight (raw driver levels): the night only ever makes it darker.
inline uint8_t backlight(Level level, uint8_t normal, uint8_t resting, uint8_t touched) {
  const uint8_t limit = level == Level::Resting ? resting : level == Level::Touched ? touched : normal;
  return limit < normal ? limit : normal;
}

// "22:00" or "22:00:00" (Home Assistant's time) as minutes, -1 for anything else.
inline int parse_time(const char* text) {
  if (!text) return -1;
  int parts[3] = {0, 0, 0};
  int part = 0, digits = 0;
  for (const char* p = text;; ++p) {
    if (*p >= '0' && *p <= '9') {
      if (++digits > 2) return -1;
      parts[part] = parts[part] * 10 + (*p - '0');
      continue;
    }
    if (digits == 0) return -1;
    if (*p == '\0') break;
    if (*p != ':' || ++part > 2) return -1;
    digits = 0;
  }
  if (part < 1 || parts[0] > 23 || parts[1] > 59 || parts[2] > 59) return -1;
  return parts[0] * 60 + parts[1];
}

inline int parse_mode(const char* text) {
  if (!text) return -1;
  for (uint8_t i = 0; i < kModeCount; ++i) {
    const char* a = text;
    const char* b = kModeIds[i];
    while (*a && *a == *b) ++a, ++b;
    if (*a == *b) return i;
  }
  return -1;
}

// The retained state for Home Assistant; the command takes any of its fields.
inline int state_json(char* out, size_t size, const Settings& s) {
  return snprintf(out, size,
                  "{\"mode\":\"%s\",\"start\":\"%02u:%02u\",\"end\":\"%02u:%02u\",\"brightness\":%u,"
                  "\"touch_brightness\":%u,\"after\":%u}",
                  kModeIds[s.mode < kModeCount ? s.mode : 0], s.start / 60u, s.start % 60u, s.end / 60u, s.end % 60u,
                  static_cast<unsigned>(s.brightness_pct), static_cast<unsigned>(s.touch_pct),
                  static_cast<unsigned>(s.after_seconds));
}

}  // namespace night_mode
