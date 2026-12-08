#pragma once

// Messages on the status card: the Bridge contract (Bridge
// custom_components/tab5_lvgl/panel_messages.py). No Arduino or LVGL
// dependency, so the host test compiles it.
//
//   {base}/cmnd/messages   Bridge -> panel, QoS0, not retained. Sealed on the
//       encrypted command channel (data name "messages") once pairing is
//       active. Always the whole list, newest first, on every change and
//       every connect:
//         {"v":1,"op":"messages","new":"<id>","messages":[
//           {"id":"<id>","text":"...","age":180,"icon":"<mdi name>",
//            "color":"4DA3FF"}]}
//       "new" names the message that just arrived and is absent otherwise;
//       "age" is seconds since it arrived; "icon" (an MDI name) and "color"
//       (RRGGBB) are optional.
//   {base}/stat/messages   panel -> Bridge, not retained:
//         {"v":1,"op":"dismiss","id":"<id>"}
//         {"v":1,"op":"clear"}
//
// The panel announces the "messages" capability (ha_bridge_config.cpp); only
// then the Bridge creates the panel's notify entity.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace panel_message {

constexpr int kProtocolVersion = 1;
constexpr const char* kSealedDataName = "messages";
constexpr size_t kMaxMessages = 8;
constexpr size_t kMaxTextBytes = 120;
constexpr size_t kMaxIdChars = 32;
constexpr size_t kMaxIconChars = 48;
constexpr uint32_t kMaxAgeSeconds = 30u * 24u * 3600u;
// Eight full messages with their JSON around them.
constexpr size_t kMaxPayloadBytes = 4096;
constexpr size_t kRequestBytes = 96;

struct Message {
  char id[kMaxIdChars + 1];
  char text[kMaxTextBytes + 1];
  // An MDI name; empty: the bell.
  char icon[kMaxIconChars + 1];
  bool has_color;
  uint32_t color;
  // Seconds since it arrived, as the Bridge sent it.
  uint32_t age_s;
};

inline bool validId(const char* id) {
  if (!id || !*id) return false;
  size_t length = 0;
  for (const char* p = id; *p; ++p, ++length) {
    const char c = *p;
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    if (!ok || length >= kMaxIdChars) return false;
  }
  return true;
}

inline bool validIcon(const char* icon) {
  if (!icon || !*icon) return false;
  size_t length = 0;
  for (const char* p = icon; *p; ++p, ++length) {
    const char c = *p;
    const bool ok = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
    if (!ok || length >= kMaxIconChars) return false;
  }
  return true;
}

// "RRGGBB" -> 0xRRGGBB.
inline bool parseColor(const char* text, uint32_t* out) {
  if (!text || strlen(text) != 6 || !out) return false;
  uint32_t value = 0;
  for (const char* p = text; *p; ++p) {
    const char c = *p;
    uint32_t digit = 0;
    if (c >= '0' && c <= '9') digit = static_cast<uint32_t>(c - '0');
    else if (c >= 'a' && c <= 'f') digit = static_cast<uint32_t>(c - 'a' + 10);
    else if (c >= 'A' && c <= 'F') digit = static_cast<uint32_t>(c - 'A' + 10);
    else return false;
    value = (value << 4) | digit;
  }
  *out = value;
  return true;
}

// Copies at most `size - 1` bytes and never cuts a UTF-8 character in two.
inline void copyText(char* out, size_t size, const char* text) {
  if (!out || !size) return;
  size_t length = text ? strlen(text) : 0;
  if (length > size - 1) {
    length = size - 1;
    while (length > 0 && (static_cast<unsigned char>(text[length]) & 0xC0) == 0x80) --length;
  }
  if (length) memcpy(out, text, length);
  out[length] = '\0';
}

inline size_t buildDismissRequest(const char* id, char* out, size_t size) {
  if (!validId(id) || !out || !size) return 0;
  const int written = snprintf(out, size, "{\"v\":%d,\"op\":\"dismiss\",\"id\":\"%s\"}", kProtocolVersion, id);
  return written > 0 && static_cast<size_t>(written) < size ? static_cast<size_t>(written) : 0;
}

// How old a message is, for the row's second line.
enum class AgeUnit : uint8_t { Now, Minutes, Hours, Days };

struct Age {
  AgeUnit unit;
  uint32_t value;
};

inline Age ageOf(uint32_t seconds) {
  if (seconds < 60) return {AgeUnit::Now, 0};
  if (seconds < 3600) return {AgeUnit::Minutes, seconds / 60};
  if (seconds < 24u * 3600u) return {AgeUnit::Hours, seconds / 3600};
  return {AgeUnit::Days, seconds / (24u * 3600u)};
}

// The row's second line from the language's four texts ("just now",
// "%d min ago", "%d h ago", "%d d ago").
inline void formatAge(uint32_t seconds, const char* now, const char* minutes, const char* hours, const char* days,
                      char* out, size_t size) {
  if (!out || !size) return;
  const Age age = ageOf(seconds);
  const char* format = age.unit == AgeUnit::Minutes ? minutes : age.unit == AgeUnit::Hours ? hours : days;
  if (age.unit == AgeUnit::Now || !format) {
    snprintf(out, size, "%s", now ? now : "");
    return;
  }
  snprintf(out, size, format, static_cast<int>(age.value));
}

}  // namespace panel_message
