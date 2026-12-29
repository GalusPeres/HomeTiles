#pragma once

#include <stddef.h>

// The panel's clock without the internet (issue #211: a panel kept off the
// internet by its owner showed no time after a power cut). The time servers
// stay the first choice; when none answers, the panel asks Home Assistant
// through the Bridge. Nothing to set.
namespace bridge_clock {

// Hears from now on when a time server answers. Before the servers are set.
void begin();

// Main loop, every few seconds: asks when it is time to.
void service();

// Main loop as well (processMqttMessage): the Bridge's answer.
void take(const char* json, size_t length);

}  // namespace bridge_clock
