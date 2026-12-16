#pragma once

// Voice timers on screen (voice_timers.h holds the timers):
//   - in the head bar a running or paused timer is a pill of the pile of
//     what goes on (head_stack.h).
//   - the timers themselves, with pause/resume, +1 min and cancel, a length
//     to start and presets, are the status card's Timer tab (status_menu.h,
//     user 2026-12-07; the Timers popup before).
//   - the alert card when a timer finishes: a swinging bell, the timer's
//     name, Stop and +1 min. It wakes the display, closes the screensaver,
//     rings the chosen sound (twice, then Home Assistant says which timer
//     finished, then again every few seconds for at most two minutes).
// Loop task only.

#include <lvgl.h>
#include <stddef.h>

#include "src/audio/voice_timer_contract.h"

namespace timer_ui {

// Awake loop: alerts, ringing, the timer tiles' countdowns.
void service();
// Sleep loop: true when a finished timer woke the display.
bool serviceSleep();

// The timer amber; its circles, pills and rows take tones of it.
constexpr uint32_t kAmber = 0xF5A524;
// The status card's Timer tab (speaker boards only), and the card away.
void open_popup();
// A timer's name to show: its own, else its length ("15 min timer").
void timer_label(const voice_timer::Timer& timer, char* out, size_t size);
void hide_popup();
bool popup_visible();
// A finished timer's alert card is on the screen.
bool alert_showing();
// Theme change: the alert card was built in the old colors; it is built
// again (and shown again while a timer rings).
void theme_changed();

}  // namespace timer_ui
