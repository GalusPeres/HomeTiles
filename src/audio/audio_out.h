#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

#include "src/audio/audio_out_contract.h"
#include "src/core/i18n/i18n.h"

// The Web Admin settings page "Audio" (user 2026-12-12): which speakers play
// the panel's sounds, each with its volume. "This panel" is the panel's own
// speaker (only on boards with one; its volume is the panel's volume), the
// others are Home Assistant media players the Bridge plays on
// (audio_out_contract.h). Every sound goes there: Assist's answers (the
// Bridge decides from the list), the timer alarm and the message sound
// (playChime). An empty list keeps the panel silent. Stored in one small
// file; loop task only.
namespace audio_out {

struct Settings {
  // The panel's own speaker plays (where there is one).
  bool panel;
  uint8_t count;
  Speaker speakers[kMaxSpeakers];
  // The voice assistant (boards with a microphone, user 2026-12-12): the
  // sound right after the wake word (a timer_chime id, speaker::kNoWakeChime
  // for none) at the message volume, and the music's volume on the media
  // players while Assist listens, in percent of their own.
  uint8_t wake_chime;
  uint8_t duck;
};

// Reads the stored settings; defaults without a file (the panel's own
// speaker, no media player).
void begin();
const Settings& get();

// The board has a speaker of its own.
bool panelAvailable();
// The panel's own speaker plays the panel's sounds.
bool panelPlays();
// Somewhere plays a sound: the panel's own speaker or a media player.
bool anyOutput();

// The page's state as JSON: the settings, the panel's speaker and volume.
void appendJson(String& out);
// The page's whole settings object. Nothing is stored unless every value is
// valid; `error` then names the first bad one (English, for the log). A
// "panel_volume" sets the panel's volume, a "panel_limit" its highest volume
// (speaker.h, #182).
bool applyJson(const char* json, size_t length, const char** error);
// The Listen button: the test chime once on `target` (kPanelTarget or a
// media player) at `volume` percent. False when it cannot play.
bool test(const char* target, uint8_t volume);
// The voice assistant section's Listen: the wake word's sound `chime` (a
// timer chime or timer_chime::kShortBeep) once on the panel at the message
// volume, where it plays after a wake word.
bool testWakeChime(uint8_t chime);

// A built-in chime (timer_chime.h) on every speaker of the list: the panel's
// own plays it here (speaker::playChime, `volume` 0..1), the media players
// through the Bridge at their volume times `volume`. True when it plays
// anywhere.
bool playChime(uint8_t chime, uint8_t repeats, float volume);

// The settings list's short line: "Panel · Living room", or "Silent".
String summary(const i18n::Strings& tr);

// Sends the speaker list to the Bridge on its connect and after a change.
// Awake and sleep loop.
void service();

}  // namespace audio_out
