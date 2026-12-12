#pragma once

// Where the panel's sounds play (Web Admin settings page "Audio", user
// 2026-12-12): its own speaker and up to kMaxSpeakers Home Assistant media
// players, each with its volume. Every sound goes there: Assist's spoken
// answers, the timer alarm and the message sound. Pure and host-testable.
//
// MQTT contract, {base}/stat/sound, panel -> Bridge, QoS 0, not retained
// (HomeTiles Bridge sound_targets.py):
//   {"v":1,"op":"speakers","panel":true,duck:30,
//    "speakers":[{"entity":"media_player.living_room","volume":40}]}
//       on every connect and after every change. The Bridge plays Assist's
//       answers on these speakers and, with "panel":false, no longer on the
//       panel itself. While Assist listens and answers, the speakers that
//       play music go to duck percent of their volume (100: unchanged);
//       the key is written unquoted here so the icon scan of
//       tools/generate-icon-files.mjs does not take it for an icon name.
//   {"v":1,"op":"chime","chime":3,"repeats":2,"volume":75}
//       a built-in chime (timer_chime.h id) `repeats` times on every speaker
//       of the list, at the speaker's volume times "volume" percent. The
//       panel plays its own part itself.
//   {"v":1,"op":"test","entity":"media_player.living_room","volume":40}
//       the page's Listen button: the test chime once on this one speaker
//       at this volume.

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
constexpr size_t kRequestBytes = 640;
constexpr const char* kPanelTarget = "panel";

struct Speaker {
  char entity[kEntityBytes];
  char name[kNameBytes];
  uint8_t volume;  // percent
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

// The "speakers" request; 0 when it does not fit or an entity is invalid.
inline size_t buildSpeakersRequest(bool panel, const Speaker* speakers, size_t count, uint8_t duck, char* out,
                                   size_t size) {
  if (!out || !size || count > kMaxSpeakers || (count && !speakers) || duck > 100) return 0;
  size_t used = 0;
  out[0] = '\0';
  bool ok = appendText(out, size, &used, "{\"v\":") && appendNumber(out, size, &used, kProtocolVersion) &&
            appendText(out, size, &used, ",\"op\":\"speakers\",\"panel\":") &&
            appendText(out, size, &used, panel ? "true" : "false") && appendText(out, size, &used, ",\"duck\":") &&
            appendNumber(out, size, &used, duck) && appendText(out, size, &used, ",\"speakers\":[");
  for (size_t i = 0; ok && i < count; ++i) {
    if (!validEntity(speakers[i].entity) || speakers[i].volume > 100) return 0;
    ok = (i == 0 || appendText(out, size, &used, ",")) && appendText(out, size, &used, "{\"entity\":\"") &&
         appendText(out, size, &used, speakers[i].entity) && appendText(out, size, &used, "\",\"volume\":") &&
         appendNumber(out, size, &used, speakers[i].volume) && appendText(out, size, &used, "}");
  }
  ok = ok && appendText(out, size, &used, "]}");
  return ok ? used : 0;
}

// The "chime" request; 0 for an invalid value.
inline size_t buildChimeRequest(uint8_t chime, uint8_t repeats, uint8_t volume, uint8_t chime_count, char* out,
                                size_t size) {
  if (!out || !size || chime >= chime_count || repeats == 0 || repeats > kMaxRepeats || volume > 100) return 0;
  const int length = snprintf(out, size, "{\"v\":%u,\"op\":\"chime\",\"chime\":%u,\"repeats\":%u,\"volume\":%u}",
                              kProtocolVersion, chime, repeats, volume);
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
