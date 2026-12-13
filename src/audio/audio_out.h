#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

#include "src/audio/audio_out_contract.h"
#include "src/audio/voice_timer_contract.h"
#include "src/core/i18n/i18n.h"

// The Web Admin settings page "Audio" (user 2026-12-12): one list of
// speakers, each with its volume and three switches (audio_out_contract.h
// kRole*): message and timer sounds, Assist (the wake word's sound and the
// spoken answers), and lowering while those sounds play or Assist listens.
// "This panel" is the panel's own speaker (only on boards with one; its
// volume is the panel's volume), the others are Home Assistant media
// players the Bridge plays on and lowers. Every sound plays at the volume of
// the speaker it plays on. Stored in one small file; loop task only.
namespace audio_out {

struct Settings {
  // The panel's own speaker is on the list (where there is one), with its
  // switches.
  bool panel;
  uint8_t panel_roles;
  uint8_t count;
  Speaker speakers[kMaxSpeakers];
  // The sound right after the wake word (a timer_chime id,
  // speaker::kNoWakeChime for none), on the Assist speakers.
  uint8_t wake_chime;
  // The lowered music's volume, in percent of its own (the page shows how
  // much lower: 100 - duck).
  uint8_t duck;
  // The finished timer's sound (user 2026-12-13, Tones section): a
  // voice_timer::kSoundIds index; kSoundBridge plays timer_file, one of the
  // user's own sounds the Bridge lists. Home Assistant's Timer sound and
  // Timer volume went away with this.
  uint8_t timer_sound;
  // The timer's volume: the speakers' own volume times this percent
  // (voice_timer::kMinBoostPercent..kMaxBoostPercent), at most full volume.
  uint8_t timer_boost;
  char timer_file[voice_timer::kFileBytes];
};

// Reads the stored settings; defaults without a file (the panel's own
// speaker with every switch, no media player).
void begin();
const Settings& get();

// The board has a speaker of its own.
bool panelAvailable();
// The panel's own speaker plays the message and timer sounds.
bool panelPlays();
// The panel's own speaker plays Assist's spoken answers.
bool panelAssist();
// The panel's own speaker plays the wake word's sound.
bool panelWake();
// Somewhere plays the message and timer sounds.
bool anyOutput();

// The page's state as JSON: the settings, the panel's speaker and volume.
void appendJson(String& out);
// The page's whole settings object. Nothing is stored unless every value is
// valid; `error` then names the first bad one (English, for the log). A
// "panel_volume" sets the panel's volume, a "panel_limit" its highest volume
// (speaker.h, #182).
bool applyJson(const char* json, size_t length, const char** error);
// A row's Listen button: the test chime once on `target` (kPanelTarget or a
// media player) at `volume` percent. False when it cannot play.
bool test(const char* target, uint8_t volume);
// The Tones section's Listen: the wake word's sound `chime` once on the
// Assist speakers, as after a wake word.
bool testWakeChime(uint8_t chime);
// The lowering's Test button: the test chime on the message speakers while
// the Bridge lowers the lowering speakers.
bool testDuck();

// A message or timer chime (timer_chime.h) on the message speakers, each at
// its own volume times `factor` (0..1) times `boost` percent (a timer's,
// kNoBoost..kMaxBoost; at most full volume): the panel's own plays it here,
// the media players through the Bridge, which also lowers the lowering
// speakers meanwhile. True when it plays anywhere.
bool playChime(uint8_t chime, uint8_t repeats, float factor, uint8_t boost = kNoBoost);
// The Tones section's Timer Listen: the stored timer sound once, as a
// finished timer plays it. False when it cannot play.
bool testTimer();

// The settings list's short line: "Panel · Living room", or "Silent".
String summary(const i18n::Strings& tr);

// Sends the speaker list to the Bridge on its connect and after a change,
// and the wake word's sound to the Assist media players. Awake and sleep
// loop.
void service();

}  // namespace audio_out
