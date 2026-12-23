#pragma once

#include <lvgl.h>
#include <stdint.h>

// A control that is dragged (every slider and bar, the graph's cursor) moves
// evenly on every device (user 2026-12-23: the cursor is smooth now, the
// sliders are not): while a finger is on it, its frames keep step with the
// panel (frame_pace.h) and LVGL gets the finger's place at the time of the
// next frame (drag_point.h). Taps, lists and swipes keep LVGL's own points.
namespace drag_frames {

// The display whose frames are paced; once, when it is set up.
void init(lv_display_t* display);

// A control that is dragged, once when it is created.
void attach(lv_obj_t* control);

// From the touch reading: where LVGL would see the finger. True: `x`, `y` are
// its place for the next frame.
bool touched(int32_t& x, int32_t& y);
void released();

// A control is dragged now: what moves beside it on its own and takes long to
// draw (a line of text) waits.
bool active();

}  // namespace drag_frames
