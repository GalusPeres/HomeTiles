#pragma once

#include <lvgl.h>
#include <stdint.h>

// Lists that scroll without a tear (user 2026-12-16 and 2026-12-27: in Settings
// > Display the sliders came up in steps, one part ahead of the other). For
// every step LVGL draws the whole list again. On the Guition V2 that takes 19
// ms, the panel reads its picture in 14.6 and across the bands that are being
// written, so it caught each of them at another place.
//
// While a list is scrolled, the panel shows it out of a memory of its own
// (display_slide.h, begin_list()). LVGL draws only the rows that come in; what
// was there already stays where it is, and the panel begins to read somewhere
// else with its next picture. Before and after that everything is as always.
//
// Every list that goes up and down has this by itself, wherever it lies: in
// Settings, in a popup, in a menu. One where something lies over it, or whose
// background is a picture or a gradient, is drawn as before: plain() says so.
// It uses the engine of the pages that go with the finger and comes with its
// switch (Settings > Display).
//
// The loop's task only.
namespace list_glide {

// Once, with the display's other callbacks; before those that look at a frame's
// areas (area_join.h).
void init(lv_display_t* display, lv_indev_t* input);

// The switch. Off, a list on its way arrives first.
void allow(bool on);

// A list is on the panel's way.
bool active();

// For the flush callback: true when the area was the list's and is written.
bool flush(const lv_area_t& area, const uint8_t* pixels, bool last);

// The panel is needed for something else now: the screen takes over.
void let_go();

}  // namespace list_glide
