#pragma once

#include <stdint.h>

#include "src/audio/voice_timer_contract.h"
#include "src/ui/status/panel_message_contract.h"
#include "src/ui/status/panel_messages.h"
#include "src/ui/timers/voice_timers.h"

// One order for what goes on (user 2026-12-09: the head's pile and the status
// card sorted differently and a test message always stood first): messages
// and timers together, the newest first. A message's age is the time since it
// arrived, a timer's the time it has run. Loop task only.
namespace status_order {

struct Item {
  bool timer;
  // Its place in voice_timers or panel_messages.
  uint8_t index;
};

constexpr uint8_t kMaxItems = panel_message::kMaxMessages + voice_timer::kMaxTimers;

// Fills `out` with at most `max` items, the newest first; of two of one age
// the message stands before the timer. Returns how many.
inline uint8_t collect(Item* out, uint8_t max, bool messages, bool timers) {
  Item all[kMaxItems];
  uint32_t age[kMaxItems] = {};
  uint8_t count = 0;
  const auto put = [&](bool timer, uint8_t index, uint32_t age_s) {
    if (count >= kMaxItems) return;
    uint8_t at = count;
    while (at > 0 && age[at - 1] > age_s) {
      all[at] = all[at - 1];
      age[at] = age[at - 1];
      --at;
    }
    all[at] = {timer, index};
    age[at] = age_s;
    ++count;
  };
  for (uint8_t i = 0; messages && i < panel_messages::count(); ++i) {
    panel_message::Message message;
    if (panel_messages::at(i, &message)) put(false, i, message.age_s);
  }
  for (uint8_t i = 0; timers && i < voice_timers::count(); ++i) {
    voice_timer::Timer timer;
    uint32_t left_s = 0;
    if (!voice_timers::timerAt(i, &timer, &left_s)) continue;
    put(true, i, timer.total_s > left_s ? timer.total_s - left_s : 0);
  }
  if (count > max) count = max;
  for (uint8_t i = 0; i < count; ++i) out[i] = all[i];
  return count;
}

}  // namespace status_order
