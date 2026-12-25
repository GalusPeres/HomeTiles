#pragma once

#include <stdint.h>

// The network worker, the camera's tasks and the picture decoder run at idle
// priority on the core beside LVGL. In arduino-esp32 4.0 the idle task never
// gives its turn up (configIDLE_SHOULD_YIELD 0) and sleeps through it until the
// next interrupt, so a task beside it got every other millisecond at best: a
// camera picture took the S3 79 ms to decode (user log 2026-12-25).
// Above the idle task (b62) they shared the core so well that it was never idle:
// the watchdog restarted the S3 while it showed a video (core dump 2026-12-25).
//
// So the idle task gives way instead: its turn ends at once while another task
// is ready, and it still comes round with every tick, which is all the
// watchdog and the clearing up of ended tasks need.
namespace idle_gives_way {

// From now on for this core's idle task. Once, before the tasks start.
void begin(int core);

// The longest time the idle task was not on since the last call, in ms (the
// watchdog's limit is 5000).
uint32_t takeLongestAwayMs();

}  // namespace idle_gives_way
