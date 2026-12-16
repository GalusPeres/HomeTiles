#pragma once

#include <Arduino.h>
#include <stddef.h>
#include <stdint.h>

#include "src/ui/status/panel_message_contract.h"

// What the Web Admin page "Notifications" sets: where the panel's messages
// come from (Home Assistant notifications, the panel's own rules), their
// sound and how they ask for attention. Kept in one small file and in PSRAM.
// The rules are checked by the Bridge; the panel only stores them and sends
// them on every connect and after every change (panel_message_contract.h).
// Loop task only.
namespace message_settings {

constexpr uint8_t kDefaultVolume = 50;
constexpr uint16_t kDefaultShakeSeconds = 6;
constexpr uint16_t kMaxShakeSeconds = 3600;
// A new message's card in the middle of the screen (message_banner.h).
constexpr int16_t kDefaultCardSeconds = 10;
constexpr int16_t kMaxCardSeconds = 3600;
constexpr int16_t kCardUntilTap = 0;
constexpr int16_t kCardOff = -1;
constexpr int16_t kNoQuietTime = -1;
constexpr int16_t kMinutesPerDay = 24 * 60;

struct Settings {
  // Messages sent to the panel's notify entity are shown.
  bool panel;
  // Home Assistant's own notifications reach the panel too.
  bool home_assistant;
  // The rules below are in force.
  bool rules_on;
  bool sound;
  // A timer_chime id.
  uint8_t chime;
  // Percent.
  uint8_t volume;
  // Minutes of the day; kNoQuietTime: none. A message in between is silent.
  int16_t quiet_from;
  int16_t quiet_to;
  bool shake;
  uint16_t shake_s;
  // A new message ends the display's sleep.
  bool wake;
  // How long a new message stands as a card in the middle; kCardUntilTap:
  // until tapped; kCardOff: no card, the message only comes to the head.
  int16_t card_s;
  uint8_t rule_count;
  panel_message::Rule rules[panel_message::kMaxRules];
};

// Reads the stored settings; defaults without a file.
void begin();
const Settings& get();
// How often an unseen message's icon shakes; 0: never.
uint32_t shakeEveryMs();

// The settings as JSON for the Web Admin.
void appendJson(String& out);
// The Web Admin's whole settings object. Nothing is stored unless every value
// is valid; `error` then names the first bad one (English, for the log).
bool applyJson(const char* json, size_t length, const char** error);
// Plays the chosen sound once, for the page's Listen button.
bool preview(uint8_t chime, uint8_t volume);
// The Test button's part beyond the message: the rule's sound and view as
// its fields stand. False when the view could not be opened.
bool testRule(bool sound, int8_t own_chime, const char* open, uint16_t close_s);

// Sends the sources to the Bridge when due and gives a new message its sound.
void service();
// The same while the display sleeps; true when a message woke it.
bool serviceSleep();

}  // namespace message_settings
