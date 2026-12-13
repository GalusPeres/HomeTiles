#pragma once

// Where the panel's sounds play (Web Admin settings page "Audio", user
// 2026-12-12): its own speaker and up to kMaxSpeakers Home Assistant media
// players, each with its volume. Every sound goes there: Assist's spoken
// answers, the timer alarm and the message sound. Pure and host-testable.
//
// MQTT contract, {base}/stat/sound, panel -> Bridge, QoS 0, not retained
// (HomeTiles Bridge sound_targets.py). Keys a word-only icon scan could take
// for icon names are written unquoted here (tools/generate-icon-files.mjs).
//   {"v":1,"op":"speakers","panel":true,"panel_notify":true,
//    "panel_assist":false,"panel_lower":true,"panel_wake":true,duck:30,
//    "speakers":[{"entity":"media_player.living_room","volume":40,
//    "notify":true,"assist":true,"lower":true,"wake":false}]}
//       on every connect and after every change. Each speaker, the panel
//       too, has four switches (user 2026-12-13): message and timer sounds,
//       the wake word's sound, Assist's spoken answers, and lowering: while
//       any of these sounds plays and while Assist listens, the lowering
//       speakers that play music go to duck percent of their volume (100:
//       unchanged) and come back afterwards. "panel" repeats panel_notify for
//       a Bridge without the switches, which then plays everything
//       everywhere; a Bridge without the wake switch plays the wake sound
//       where Assist answers.
//   {"v":1,"op":"chime","chime":3,"repeats":2,"volume":75,"role":"notify"}
//       a built-in chime (timer_chime.h id) `repeats` times on the speakers
//       with that switch, at the speaker's volume times "volume" percent:
//       role notify for the message and timer sounds, role assist for the
//       wake word's sound (the wake switch; Bridges up to 0.9.11b10 take the
//       Assist switch). The panel plays its own part itself. A timer adds
//       "boost":150 (100..200, user 2026-12-13): louder than the other
//       sounds, at most the speaker's full volume; Bridges before 0.9.11b13
//       ignore it and play the timer like a message.
//   {"v":1,"op":"test","entity":"media_player.living_room","volume":40}
//       a row's Listen button: the test chime once on this one speaker at
//       this volume.
//   {"v":1,"op":"duck_test"}
//       the lowering's Test button: the lowering speakers go down while the
//       test chime plays on the message speakers, then back.

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace audio_out {

constexpr uint8_t kProtocolVersion = 1;
constexpr size_t kMaxSpeakers = 4;
// "media_player." and an object id; Home Assistant's own ids stay far below.
constexpr size_t kEntityBytes = 96;
// The name the picker showed, for the page and the settings list.
constexpr size_t kNameBytes = 64;
constexpr uint8_t kDefaultVolume = 50;
// The music's volume while Assist listens, in percent of its own.
constexpr uint8_t kDefaultDuck = 30;
// The Listen button's sound: timer_chime::Chime::Marimba.
constexpr uint8_t kTestChime = 3;
constexpr uint8_t kMaxRepeats = 4;
// A chime's boost on the speakers' volume: none, and the timer's highest.
constexpr uint8_t kNoBoost = 100;
constexpr uint8_t kMaxBoost = 200;
// The longest request: four speakers with the longest ids and four switches
// each (about 860 bytes); the Bridge takes up to 1024.
constexpr size_t kRequestBytes = 1024;
constexpr const char* kPanelTarget = "panel";

// What a speaker of the list does (user 2026-12-12, one list; 2026-12-13,
// four switches): the message and timer sounds, Assist's spoken answers,
// being lowered while those play or Assist listens, and the wake word's sound.
constexpr uint8_t kRoleNotify = 1u << 0;
constexpr uint8_t kRoleAssist = 1u << 1;
constexpr uint8_t kRoleDuck = 1u << 2;
constexpr uint8_t kRoleWake = 1u << 3;
constexpr uint8_t kAllRoles = kRoleNotify | kRoleAssist | kRoleDuck | kRoleWake;

struct Speaker {
  char entity[kEntityBytes];
  char name[kNameBytes];
  uint8_t volume;  // percent
  uint8_t roles;   // kRole* bits
};

// "media_player.<object id>" with Home Assistant's object id characters.
inline bool validEntity(const char* entity) {
  static constexpr const char kPrefix[] = "media_player.";
  constexpr size_t kPrefixLength = sizeof(kPrefix) - 1;
  if (!entity || strncmp(entity, kPrefix, kPrefixLength) != 0) return false;
  const size_t length = strlen(entity);
  if (length <= kPrefixLength || length >= kEntityBytes) return false;
  for (size_t i = kPrefixLength; i < length; ++i) {
    const char c = entity[i];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) return false;
  }
  return true;
}

// Copies `name` into `out` (kNameBytes), cut at a UTF-8 character boundary;
// control characters end it. False for an empty result.
inline bool copyName(const char* name, char* out) {
  out[0] = '\0';
  if (!name) return false;
  size_t length = 0;
  while (name[length] && static_cast<unsigned char>(name[length]) >= 0x20 && length < kNameBytes - 1) ++length;
  // Never half a character: step back over continuation bytes.
  if (name[length] && static_cast<unsigned char>(name[length]) >= 0x20) {
    while (length && (static_cast<unsigned char>(name[length]) & 0xC0) == 0x80) --length;
  }
  memcpy(out, name, length);
  out[length] = '\0';
  return length > 0;
}

// Appends to out[*used]; false (and nothing more) once it does not fit.
inline bool appendText(char* out, size_t size, size_t* used, const char* text) {
  const size_t length = strlen(text);
  if (*used + length >= size) return false;
  memcpy(out + *used, text, length + 1);
  *used += length;
  return true;
}

inline bool appendNumber(char* out, size_t size, size_t* used, unsigned value) {
  char number[12];
  snprintf(number, sizeof(number), "%u", value);
  return appendText(out, size, used, number);
}

inline bool appendRoles(char* out, size_t size, size_t* used, const char* prefix, uint8_t roles) {
  return appendText(out, size, used, prefix) && appendText(out, size, used, "notify\":") &&
         appendText(out, size, used, (roles & kRoleNotify) ? "true" : "false") &&
         appendText(out, size, used, prefix) && appendText(out, size, used, "assist\":") &&
         appendText(out, size, used, (roles & kRoleAssist) ? "true" : "false") &&
         appendText(out, size, used, prefix) && appendText(out, size, used, "lower\":") &&
         appendText(out, size, used, (roles & kRoleDuck) ? "true" : "false") &&
         appendText(out, size, used, prefix) && appendText(out, size, used, "wake\":") &&
         appendText(out, size, used, (roles & kRoleWake) ? "true" : "false");
}

// The "speakers" request; 0 when it does not fit or an entity is invalid.
// "panel" stays the panel's message sounds for a Bridge without the roles.
inline size_t buildSpeakersRequest(bool panel, uint8_t panel_roles, const Speaker* speakers, size_t count,
                                   uint8_t duck, char* out, size_t size) {
  if (!out || !size || count > kMaxSpeakers || (count && !speakers) || duck > 100) return 0;
  const uint8_t own = panel ? panel_roles : 0;
  size_t used = 0;
  out[0] = '\0';
  bool ok = appendText(out, size, &used, "{\"v\":") && appendNumber(out, size, &used, kProtocolVersion) &&
            appendText(out, size, &used, ",\"op\":\"speakers\",\"panel\":") &&
            appendText(out, size, &used, (own & kRoleNotify) ? "true" : "false") &&
            appendRoles(out, size, &used, ",\"panel_", own) && appendText(out, size, &used, ",\"duck\":") &&
            appendNumber(out, size, &used, duck) && appendText(out, size, &used, ",\"speakers\":[");
  for (size_t i = 0; ok && i < count; ++i) {
    if (!validEntity(speakers[i].entity) || speakers[i].volume > 100) return 0;
    ok = (i == 0 || appendText(out, size, &used, ",")) && appendText(out, size, &used, "{\"entity\":\"") &&
         appendText(out, size, &used, speakers[i].entity) && appendText(out, size, &used, "\",\"volume\":") &&
         appendNumber(out, size, &used, speakers[i].volume) &&
         appendRoles(out, size, &used, ",\"", speakers[i].roles) && appendText(out, size, &used, "}");
  }
  ok = ok && appendText(out, size, &used, "]}");
  return ok ? used : 0;
}

// The "chime" request for the speakers with `role` (kRoleNotify: message
// and timer sounds, kRoleWake: the wake word's sound, "assist" on the wire
// as Bridge 0.9.11b9 named it); 0 for an invalid value. The Bridge also lowers the kRoleDuck speakers while it plays.
inline size_t buildChimeRequest(uint8_t chime, uint8_t repeats, uint8_t volume, uint8_t chime_count, uint8_t role,
                                uint8_t boost, char* out, size_t size) {
  if (!out || !size || chime >= chime_count || repeats == 0 || repeats > kMaxRepeats || volume > 100) return 0;
  if (role != kRoleNotify && role != kRoleWake) return 0;
  if (boost < kNoBoost || boost > kMaxBoost) return 0;
  char extra[16] = "";
  if (boost != kNoBoost) snprintf(extra, sizeof(extra), ",\"boost\":%u", boost);
  const int length =
      snprintf(out, size, "{\"v\":%u,\"op\":\"chime\",\"chime\":%u,\"repeats\":%u,\"volume\":%u,\"role\":\"%s\"%s}",
               kProtocolVersion, chime, repeats, volume, role == kRoleWake ? "assist" : "notify", extra);
  return length > 0 && static_cast<size_t>(length) < size ? static_cast<size_t>(length) : 0;
}

// The lowering's Test button: the Bridge lowers the kRoleDuck speakers and
// plays the test chime on the kRoleNotify ones meanwhile.
inline size_t buildDuckTestRequest(char* out, size_t size) {
  if (!out || !size) return 0;
  const int length = snprintf(out, size, "{\"v\":%u,\"op\":\"duck_test\"}", kProtocolVersion);
  return length > 0 && static_cast<size_t>(length) < size ? static_cast<size_t>(length) : 0;
}

// The "test" request; 0 for an invalid entity or volume.
inline size_t buildTestRequest(const char* entity, uint8_t volume, char* out, size_t size) {
  if (!out || !size || !validEntity(entity) || volume > 100) return 0;
  const int length =
      snprintf(out, size, "{\"v\":%u,\"op\":\"test\",\"entity\":\"%s\",\"volume\":%u}", kProtocolVersion, entity, volume);
  return length > 0 && static_cast<size_t>(length) < size ? static_cast<size_t>(length) : 0;
}

// Percent of a 0..1 volume, rounded and clamped.
inline uint8_t percentOf(float volume) {
  if (!(volume > 0.0f)) return 0;
  if (volume >= 1.0f) return 100;
  return static_cast<uint8_t>(volume * 100.0f + 0.5f);
}

}  // namespace audio_out
