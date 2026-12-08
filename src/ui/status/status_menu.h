#pragma once

#include <lvgl.h>
#include <stdint.h>

// The status card (user 2026-12-07, mockup
// build/design-mockups/notifications/interactive.html): a tap on the head's
// right side (home_bar.h) opens a card right there, the mirror of the pages'
// overview on the left (page_preview.h): one grid gap from the screen's right
// and top, its head as high as the X's box with the head's time (and a
// folder's X) drawn again in the same place, its corner the head circle's
// plus the frame around it.
//
// Its Status tab: the brightness and, on speaker boards, the volume as the
// Settings' sliders, then what goes on (the next voice timer and the
// messages). Its Timer tab, on speaker boards, is the Timers popup: every
// timer with pause, +1 min and cancel, a length to set and start, and
// presets. Along the bottom: sleep, the tabs, Settings.
//
// Home Assistant's messages (panel_messages.h) are rows of the Status tab's
// list under the timer, each with its circle, its text over its age and an X
// that dismisses it. Above them, while they record, the microphone's and the
// built-in camera's rows; a tap on one leads to Settings. A message is seen
// once the card closes: it then leaves the head's pile (head_stack.h).
//
// Like the overview it does not dim the screen and has no animation; a tap
// beside it closes it, untouched for a while it closes by itself. Loop task
// only.
namespace status_menu {

enum class Tab : uint8_t { Status, Timer };

// Opens the card on `tab` (Timer falls back to Status without voice timers);
// open on another tab it changes to it.
void open(Tab tab);
void close();
bool is_open();
// The Timer tab shows.
bool timer_tab_open();
// The open card or the screen-wide catcher around it.
bool contains(lv_obj_t* obj);

}  // namespace status_menu
