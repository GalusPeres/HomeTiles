#pragma once

#include <lvgl.h>
#include <stdint.h>

#include <initializer_list>

#include "src/ui/shared/drag_frames.h"
#include "src/ui/shared/slider_strip.h"

// An lv_slider whose knob follows the finger's way from the first pixel
// (user 2026-12-11, Media volume: "springt am Anfang", b799: "bewegt sich am
// Anfang nicht fließend"). LVGL itself sets the value to the finger's place
// (so a knob taken beside its middle jumped by that much) and only after the
// finger moved the indev's scroll limit (10 px), so the knob stood still and
// then jumped 10 px (lv_slider.c update_knob_pos; reproduced with LVGL 9.6 in
// test-slider-follow-lvgl.mjs). Attached before the slider's own handlers,
// this moves the value by the finger's way from where it was pressed on every
// read and sends LV_EVENT_VALUE_CHANGED for it; LVGL's own steps are set back
// to that value. A press away from the knob (further than its width from its
// middle) puts the knob there at once and drags on from there (user
// 2026-12-11 on b800: a tap on the bar must move it); a tap on the knob
// changes nothing. Every step draws only the knob's old and new place
// (slider_strip.h).
namespace slider_follow {

struct State {
  int32_t press_x = 0;
  int32_t press_value = 0;
  bool pressed = false;
  uint32_t marked = 0;  // slider_strip::mark before LVGL's step
};

// The value for the finger at `x`: the press value moved by the finger's way.
// The knob's middle travels over the content width (the padding is the
// knob's radius).
inline int32_t value_at(const State& state, lv_obj_t* slider, int32_t x) {
  const int32_t width = lv_obj_get_content_width(slider);
  const int32_t min = lv_slider_get_min_value(slider);
  const int32_t max = lv_slider_get_max_value(slider);
  if (width <= 0) return lv_slider_get_value(slider);
  int32_t value = state.press_value + static_cast<int32_t>(static_cast<int64_t>(x - state.press_x) * (max - min) / width);
  if (value < min) value = min;
  if (value > max) value = max;
  return value;
}

inline void on_event(lv_event_t* e) {
  State* state = static_cast<State*>(lv_event_get_user_data(e));
  lv_obj_t* slider = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_DELETE) {
    delete state;
    return;
  }
  if (!state || !slider) return;
  lv_indev_t* indev = lv_indev_active();
  lv_point_t point{};
  if (indev) lv_indev_get_point(indev, &point);
  if (code == LV_EVENT_PRESSED) {
    state->press_x = point.x;
    state->press_value = lv_slider_get_value(slider);
    state->pressed = indev != nullptr;
    if (!indev) return;
    // The knob's middle and width: the content area runs from the knob's
    // middle at the minimum to its middle at the maximum (the padding is its
    // radius); LVGL makes it as high as the bar plus its padding.
    lv_area_t content;
    lv_obj_get_content_coords(slider, &content);
    const int32_t width = lv_area_get_width(&content);
    const int32_t min = lv_slider_get_min_value(slider);
    const int32_t max = lv_slider_get_max_value(slider);
    if (width <= 0 || max <= min) return;
    const int32_t knob_x = content.x1 + static_cast<int32_t>(static_cast<int64_t>(state->press_value - min) * width /
                                                             (max - min));
    const int32_t knob = lv_obj_get_height(slider) + 2 * lv_obj_get_style_pad_left(slider, LV_PART_KNOB);
    if (LV_ABS(point.x - knob_x) <= knob) return;
    // Away from the knob: the knob goes under the finger.
    int32_t value = min + static_cast<int32_t>(static_cast<int64_t>(point.x - content.x1) * (max - min) / width);
    if (value < min) value = min;
    if (value > max) value = max;
    state->press_value = value;
    if (value == lv_slider_get_value(slider)) return;
    lv_slider_set_value(slider, value, LV_ANIM_OFF);
    lv_obj_send_event(slider, LV_EVENT_VALUE_CHANGED, nullptr);
    return;
  }
  if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
    state->pressed = false;
    return;
  }
  if (!state->pressed || !indev) return;
  if (code == LV_EVENT_PRESSING) {
    // LVGL leaves a scrolling parent the gesture; the knob stays then.
    if (lv_indev_get_scroll_obj(indev)) return;
    const int32_t value = value_at(*state, slider, point.x);
    if (value == lv_slider_get_value(slider)) return;
    state->marked = slider_strip::mark(slider);
    lv_slider_set_value(slider, value, LV_ANIM_OFF);
    slider_strip::narrow(slider, state->marked);
    lv_obj_send_event(slider, LV_EVENT_VALUE_CHANGED, nullptr);
    return;
  }
  if (code == LV_EVENT_VALUE_CHANGED) {
    // LVGL's own step (its absolute place after 10 px and on release): back
    // to the finger's way.
    const int32_t value = value_at(*state, slider, point.x);
    if (value != lv_slider_get_value(slider)) lv_slider_set_value(slider, value, LV_ANIM_OFF);
    slider_strip::narrow(slider, state->marked);
  }
}

// Before LVGL's own step.
inline void on_pressing(lv_event_t* e) {
  static_cast<State*>(lv_event_get_user_data(e))->marked =
      slider_strip::mark(static_cast<lv_obj_t*>(lv_event_get_current_target(e)));
}

// Call right after lv_slider_create, before adding the slider's own handlers
// (LVGL calls them in the order they were added). The slider drags itself
// like a level bar (level_bar.h): a vertical wobble never hands the drag to
// a parent (LVGL drops that flag only once the value moved) and a quick drag
// turns no page (user 2026-12-11 on b799: the tile's volume bar swiped;
// ui_manager.cpp leaves a press without gesture bubbling to its control).
inline void attach(lv_obj_t* slider) {
  if (!slider) return;
  drag_frames::attach(slider);
  lv_obj_remove_flag(slider, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLL_CHAIN | LV_OBJ_FLAG_GESTURE_BUBBLE));
  State* state = new State();
  lv_obj_add_event_cb(slider, on_pressing, static_cast<lv_event_code_t>(LV_EVENT_PRESSING | LV_EVENT_PREPROCESS), state);
  for (lv_event_code_t code : {LV_EVENT_PRESSED, LV_EVENT_PRESSING, LV_EVENT_VALUE_CHANGED, LV_EVENT_RELEASED,
                               LV_EVENT_PRESS_LOST, LV_EVENT_DELETE}) {
    lv_obj_add_event_cb(slider, on_event, code, state);
  }
}

}  // namespace slider_follow
