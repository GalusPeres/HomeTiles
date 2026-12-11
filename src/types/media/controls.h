#pragma once

#include <stdint.h>

// Which transport buttons a media player shows, the same rule as Home
// Assistant's own media card (frontend src/data/media-player.ts
// computeMediaControls; user 2026-12-03: "alles zusammenpassen zu HA"), for
// the Media tile, its popup and the Web Admin preview (media/admin.js
// mediaPreviewControls):
// - shuffle, previous, stop, next and repeat only while the player plays or
//   is paused, each with its feature bit;
// - play while paused or idle (PLAY), pause while playing (PAUSE), play/pause
//   while "on"; nothing while off, standby, buffering or unknown.
// An older Bridge sends no features: previous, play and next as before. A
// player without a state yet or an unavailable one (the callers dim its
// buttons) shows what its features offer.
namespace media_controls {

constexpr uint32_t kPause = 1;
constexpr uint32_t kPrevious = 16;
constexpr uint32_t kNext = 32;
constexpr uint32_t kStop = 4096;
constexpr uint32_t kPlay = 16384;
constexpr uint32_t kShuffle = 32768;
constexpr uint32_t kRepeat = 262144;
constexpr uint32_t kVolumeSet = 4;
constexpr uint32_t kTurnOn = 128;
constexpr uint32_t kTurnOff = 256;

struct Shown {
  bool shuffle = false;
  bool previous = true;
  bool play_pause = true;
  bool stop = false;
  bool next = true;
  bool repeat = false;
};

inline bool state_is(const char* state, const char* name) {
  if (!state || !name) return false;
  for (; *state && *name; ++state, ++name) {
    const char a = (*state >= 'A' && *state <= 'Z') ? static_cast<char>(*state + 32) : *state;
    if (a != *name) return false;
  }
  return !*state && !*name;
}

inline Shown shown(const char* state, bool has_features, uint32_t features) {
  Shown s;
  if (!has_features) return s;
  const bool any_state = !state || !*state || state_is(state, "unavailable");
  const bool playing = any_state || state_is(state, "playing");
  const bool paused = any_state || state_is(state, "paused");
  const bool transport = playing || paused;
  s.shuffle = transport && (features & kShuffle);
  s.previous = transport && (features & kPrevious);
  s.stop = transport && (features & kStop);
  s.next = transport && (features & kNext);
  s.repeat = transport && (features & kRepeat);
  s.play_pause = any_state ? (features & (kPlay | kPause)) != 0
                           : (playing && (features & kPause)) ||
                                 ((paused || state_is(state, "idle")) && (features & kPlay)) ||
                                 (state_is(state, "on") && (features & (kPlay | kPause)));
  return s;
}

// The volume can be set (VOLUME_SET); an older Bridge without features may.
inline bool sets_volume(bool has_features, uint32_t features) { return !has_features || (features & kVolumeSet) != 0; }

// Home Assistant's inactive player (frontend stateActive): off or standby. It
// reports no volume and no title; its only control is "turn on".
inline bool is_off(const char* state) { return state_is(state, "off") || state_is(state, "standby"); }

// On/off like Home Assistant's media dialog (computeMediaControls, #179):
// turn on while the player is off and offers TURN_ON, turn off while it runs
// and offers TURN_OFF; none without features, a state or while unavailable.
enum class Power : uint8_t { None, TurnOn, TurnOff };
inline Power power(const char* state, bool has_features, uint32_t features) {
  if (!has_features || !state || !*state || state_is(state, "unavailable")) return Power::None;
  if (is_off(state)) return (features & kTurnOn) ? Power::TurnOn : Power::None;
  return (features & kTurnOff) ? Power::TurnOff : Power::None;
}

}  // namespace media_controls
