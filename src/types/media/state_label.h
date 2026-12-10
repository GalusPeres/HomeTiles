#pragma once

#include <Arduino.h>

#include "src/core/config/config_manager.h"
#include "src/core/i18n/i18n.h"

// A media player's state as Home Assistant names it, in the panel's language:
// the Media tile's state line beside its disc and the Media popup's value line
// under its title show the same words (user 2026-12-10, #156/#169). An unknown
// state gives an empty text.
namespace media_state_label {

inline const char* text(const String& raw_state) {
  String state = raw_state;
  state.trim();
  state.toLowerCase();
  const char* language = configManager.getConfig().language;
  const i18n::Strings& tr = i18n::strings(language);
  if (state == "playing") return tr.media_state_playing;
  if (state == "paused") return tr.media_state_paused;
  if (state == "idle") return tr.media_state_idle;
  if (state == "standby") return tr.media_state_standby;
  if (state == "off") return tr.media_state_off;
  if (state == "on") return tr.light_on;
  return i18n::entity_state_label(language, state);
}

}  // namespace media_state_label
