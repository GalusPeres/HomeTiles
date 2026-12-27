#pragma once

#include <lvgl.h>
#include <stdint.h>

// A control that is dragged (every slider and bar, the graph's cursor) moves
// evenly on every device (user 2026-12-23: the cursor is smooth now, the
// sliders are not): while a finger is on it, its frames keep step with the
// panel (frame_pace.h) and LVGL gets one place for each of them, which goes
// with the finger at a speed of its own (drag_point.h). One way for all: no
// device, chip or panel has a rule of its own here (user 2026-12-23: "wenn wir
// jetzt jedes einzelne Geraet anpassen muessen"). Taps and swipes keep LVGL's
// own points, and so does a list, unless the panel moves it (list_glide.h).
namespace drag_frames {

// The display whose frames are paced; once, when it is set up.
void init(lv_display_t* display);

// A control that is dragged, once when it is created.
void attach(lv_obj_t* control);

// From the touch reading: where LVGL would see the finger. True: `x`, `y` are
// its place for the next frame.
bool touched(int32_t& x, int32_t& y);
// A reading without a finger. True: a control is dragged and the finger was
// seen a moment ago; the chip may only have nothing new yet.
bool may_be_down();
void released();

// A list the panel moves takes the finger over from here on; its frames keep
// their own time.
void list_begins();
// The next reading is the one for a frame that takes a picture of so long.
void list_frame(uint32_t period_us);

}  // namespace drag_frames
