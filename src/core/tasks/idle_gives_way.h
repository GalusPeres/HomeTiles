#pragma once

#include <stdint.h>

// The core beside LVGL: the network worker, the camera's tasks, the picture
// decoder, and below them the idle task, which feeds the watchdog.
//
// Until b61 all of them ran at idle priority. In arduino-esp32 4.0 the idle
// task never gives its turn up (configIDLE_SHOULD_YIELD 0) and sleeps through
// it, half the core was gone. b62 put them one above it: 14 instead of 10
// camera pictures a second on the S3, until none of them was ever asleep at the
// same time as the others and the watchdog restarted the panel (core dump
// 2026-12-25). b63 had them beside an idle task that yields: safe, but its many
// short turns cost 11 instead of 14 pictures.
//
// So they stand above it and rest together: once the idle task has been out for
// kMostAwayMs, every one of them sleeps at the end of its round until it was on
// (rest()). Whoever runs above the idle task on this core calls rest() in its
// loop.
namespace idle_gives_way {

// Watches this core's idle task from now on. Once, before the tasks start.
void begin(int core);

// At the end of a round. Returns at once while the idle task had its turns.
void rest();

// The longest time the idle task was not on since the last call, in ms (the
// watchdog's limit is 5000).
uint32_t takeLongestAwayMs();

}  // namespace idle_gives_way
