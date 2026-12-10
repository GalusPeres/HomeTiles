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
//       (RRGGBB) are optional. "src" tells where it comes from ("ha": a Home
//       Assistant notification, "rule": one of the panel's rules; absent: sent
//       to the panel's notify entity); "quiet":true asks for no sound.
//   {base}/stat/messages   panel -> Bridge, not retained:
//         {"v":1,"op":"dismiss","id":"<id>"}
//         {"v":1,"op":"clear"}
//       The panel's sources (message_settings.h), on every connect and after
//       every change; the Bridge keeps exactly the first "rules" rules:
//         {"v":1,"op":"config","ha":true,"rules":2}
//         {"v":1,"op":"rule","n":0,"entity":"cover.garage","when":"is",
//          "value":"open","for":300,"text":"...","icon":"garage-open",
//          "quiet":false}
//       "when" is one of is/not/above/below, "for" the seconds the condition
//       must hold. The Bridge watches the entity and keeps the message
//       "rule_<n>" while the condition holds.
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
constexpr size_t kMaxRules = 8;
constexpr size_t kMaxEntityChars = 128;
constexpr size_t kMaxRuleValueChars = 32;
constexpr uint32_t kMaxRuleDelaySeconds = 24u * 3600u;
// One rule with every text escaped; the Bridge accepts up to 640 bytes.
constexpr size_t kRuleRequestBytes = 640;
// A view a rule opens, as the View select names it: "home", "folder:<id>",
// "tile:<id>" or "full:<id>" (view_navigation.cpp).
constexpr size_t kMaxOpenChars = 15;
constexpr uint32_t kMaxRuleCloseSeconds = 3600;
// A rule's sound: the one chosen for all messages.
constexpr int8_t kRuleChimeDefault = -1;

enum class Source : uint8_t { Panel = 0, HomeAssistant, Rule };
enum class When : uint8_t { Is = 0, Not, Above, Below, Count };

inline const char* whenName(When when) {
  switch (when) {
    case When::Not: return "not";
    case When::Above: return "above";
    case When::Below: return "below";
    default: return "is";
  }
}

inline bool parseWhen(const char* name, When* out) {
  if (!name || !out) return false;
  for (uint8_t i = 0; i < static_cast<uint8_t>(When::Count); ++i) {
    if (strcmp(name, whenName(static_cast<When>(i))) != 0) continue;
    *out = static_cast<When>(i);
    return true;
  }
  return false;
}

struct Message {
  char id[kMaxIdChars + 1];
  char text[kMaxTextBytes + 1];
  // An MDI name; empty: the bell.
  char icon[kMaxIconChars + 1];
  bool has_color;
  uint32_t color;
  // Seconds since it arrived, as the Bridge sent it.
  uint32_t age_s;
  Source source;
  // Asked for no sound.
  bool quiet;
  // Its row filled with its color like a filled tile; never without a color.
  bool fill;
};

// One of the panel's own rules (message_settings.h).
struct Rule {
  char entity[kMaxEntityChars + 1];
  char value[kMaxRuleValueChars + 1];
  char text[kMaxTextBytes + 1];
  // An MDI name; empty: the entity's own icon (the Bridge fills it in), and
  // the bell without one.
  char icon[kMaxIconChars + 1];
  // "RRGGBB"; empty: the message's usual color.
  char color[7];
  When when;
  uint32_t delay_s;
  bool sound;
  // The message's row filled with `color`; nothing without a color.
  bool fill;
  // What a rule does when it comes true, each on its own (user 2026-12-10):
  // its message, its sound (`sound`), a view that opens. The panel does all
  // three; the Bridge only tells it that the rule came true (its message
  // "rule_<n>" arrives as the new one).
  bool message;
  // A timer_chime id; kRuleChimeDefault: the sound chosen for all messages.
  int8_t chime;
  // The view that opens; empty: none.
  char open[kMaxOpenChars + 1];
  // Seconds without a touch after which that view closes again; 0: it stays.
  uint16_t close_s;
};

// "rule_<n>", the id of rule n's message: n, or -1 for any other id.
inline int ruleIndex(const char* id) {
  if (!id || strncmp(id, "rule_", 5) != 0 || !id[5]) return -1;
  int index = 0;
  for (const char* p = id + 5; *p; ++p) {
    if (*p < '0' || *p > '9' || index > 999) return -1;
    index = index * 10 + (*p - '0');
  }
  return index;
}

// "home", or "folder:", "tile:" or "full:" with an id of at most 65535.
inline bool validOpenTarget(const char* target) {
  if (!target) return false;
  if (strcmp(target, "home") == 0) return true;
  const char* id = nullptr;
  if (strncmp(target, "folder:", 7) == 0) id = target + 7;
  else if (strncmp(target, "tile:", 5) == 0 || strncmp(target, "full:", 5) == 0) id = target + 5;
  if (!id || !*id) return false;
  uint32_t value = 0;
  size_t digits = 0;
  for (const char* p = id; *p; ++p, ++digits) {
    if (*p < '0' || *p > '9' || digits >= 5) return false;
    value = value * 10 + static_cast<uint32_t>(*p - '0');
  }
  return value <= 65535;
}

inline Source parseSource(const char* name) {
  if (name && strcmp(name, "ha") == 0) return Source::HomeAssistant;
  if (name && strcmp(name, "rule") == 0) return Source::Rule;
  return Source::Panel;
}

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

// domain.object_id: lower case, digits and underscores around one dot.
inline bool validEntityId(const char* id) {
  if (!id || !*id) return false;
  size_t length = 0;
  int dots = 0;
  char previous = '.';
  for (const char* p = id; *p; ++p, ++length) {
    const char c = *p;
    if (length >= kMaxEntityChars) return false;
    if (c == '.') {
      if (previous == '.' || ++dots > 1) return false;
    } else if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
      return false;
    }
    previous = c;
  }
  return dots == 1 && previous != '.';
}

// A number as the Bridge reads it: optional sign, digits, one comma or point.
inline bool validNumber(const char* text) {
  if (!text) return false;
  const char* p = text;
  if (*p == '-' || *p == '+') ++p;
  int digits = 0;
  int marks = 0;
  for (; *p; ++p) {
    if (*p >= '0' && *p <= '9') {
      ++digits;
    } else if ((*p == '.' || *p == ',') && marks == 0) {
      ++marks;
    } else {
      return false;
    }
  }
  return digits > 0;
}

// "RRGGBB" as a rule keeps it.
inline bool validRuleColor(const char* color) {
  if (!color) return false;
  size_t length = 0;
  for (const char* p = color; *p; ++p, ++length) {
    const bool hex = (*p >= '0' && *p <= '9') || (*p >= 'A' && *p <= 'F') || (*p >= 'a' && *p <= 'f');
    if (!hex || length >= 6) return false;
  }
  return length == 6;
}

inline bool validRule(const Rule& rule) {
  if (!validEntityId(rule.entity) || !rule.value[0] || !rule.text[0]) return false;
  if (rule.icon[0] && !validIcon(rule.icon)) return false;
  if (rule.color[0] && !validRuleColor(rule.color)) return false;
  if (rule.when >= When::Count || rule.delay_s > kMaxRuleDelaySeconds) return false;
  if ((rule.when == When::Above || rule.when == When::Below) && !validNumber(rule.value)) return false;
  if (rule.open[0] && !validOpenTarget(rule.open)) return false;
  if (rule.close_s > kMaxRuleCloseSeconds) return false;
  // A rule does at least one thing.
  if (!rule.message && !rule.sound && !rule.open[0]) return false;
  return true;
}

// True when minute-of-day `now` lies in the quiet time [from, to), which may
// run over midnight. A negative value: no quiet time, or no clock yet.
inline bool inQuietTime(int from, int to, int now) {
  if (from < 0 || to < 0 || now < 0 || from == to) return false;
  return from < to ? (now >= from && now < to) : (now >= from || now < to);
}

// Appends `text` as a JSON string at out[*at]; false when it does not fit.
inline bool appendJsonString(char* out, size_t size, size_t* at, const char* text) {
  static const char kHex[] = "0123456789abcdef";
  size_t i = *at;
  const auto put = [&](char c) {
    if (i + 1 >= size) return false;
    out[i++] = c;
    return true;
  };
  if (!put('"')) return false;
  for (const char* p = text ? text : ""; *p; ++p) {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c == '"' || c == '\\') {
      if (!put('\\') || !put(static_cast<char>(c))) return false;
    } else if (c < 0x20) {
      if (!put('\\') || !put('u') || !put('0') || !put('0') || !put(kHex[c >> 4]) || !put(kHex[c & 15])) {
        return false;
      }
    } else if (!put(static_cast<char>(c))) {
      return false;
    }
  }
  if (!put('"')) return false;
  out[i] = '\0';
  *at = i;
  return true;
}

inline size_t buildClearRequest(char* out, size_t size) {
  if (!out || !size) return 0;
  const int written = snprintf(out, size, "{\"v\":%d,\"op\":\"clear\"}", kProtocolVersion);
  return written > 0 && static_cast<size_t>(written) < size ? static_cast<size_t>(written) : 0;
}

// Which sources the Bridge feeds and how many rules follow.
inline size_t buildConfigRequest(bool home_assistant, size_t rules, char* out, size_t size) {
  if (!out || !size || rules > kMaxRules) return 0;
  const int written = snprintf(out, size, "{\"v\":%d,\"op\":\"config\",\"ha\":%s,\"rules\":%u}", kProtocolVersion,
                               home_assistant ? "true" : "false", static_cast<unsigned>(rules));
  return written > 0 && static_cast<size_t>(written) < size ? static_cast<size_t>(written) : 0;
}

inline size_t buildRuleRequest(size_t index, const Rule& rule, char* out, size_t size) {
  if (!out || !size || index >= kMaxRules || !validRule(rule)) return 0;
  const int written =
      snprintf(out, size, "{\"v\":%d,\"op\":\"rule\",\"n\":%u,\"when\":\"%s\",\"for\":%lu,\"quiet\":%s,\"entity\":",
               kProtocolVersion, static_cast<unsigned>(index), whenName(rule.when),
               static_cast<unsigned long>(rule.delay_s), rule.sound ? "false" : "true");
  if (written <= 0 || static_cast<size_t>(written) >= size) return 0;
  size_t at = static_cast<size_t>(written);
  const auto key = [&](const char* name) {
    const int n = snprintf(out + at, size - at, ",\"%s\":", name);
    if (n <= 0 || static_cast<size_t>(n) >= size - at) return false;
    at += static_cast<size_t>(n);
    return true;
  };
  if (!appendJsonString(out, size, &at, rule.entity)) return 0;
  if (!key("value") || !appendJsonString(out, size, &at, rule.value)) return 0;
  if (!key("text") || !appendJsonString(out, size, &at, rule.text)) return 0;
  if (rule.icon[0] && (!key("icon") || !appendJsonString(out, size, &at, rule.icon))) return 0;
  if (rule.color[0] && (!key("color") || !appendJsonString(out, size, &at, rule.color))) return 0;
  if (rule.fill && rule.color[0]) {
    if (!key("fill") || at + 5 > size) return 0;
    memcpy(out + at, "true", 4);
    at += 4;
  }
  if (at + 2 > size) return 0;
  out[at++] = '}';
  out[at] = '\0';
  return at;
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
