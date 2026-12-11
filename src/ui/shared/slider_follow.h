#pragma once

#include <lvgl.h>
#include <stdint.h>

// An lv_slider whose knob follows the finger's way instead of jumping to the
// finger (user 2026-12-11, Media volume: "springt am Anfang"). LVGL sets the
// value to the finger's place as soon as a drag starts and again on release,
// even after a plain tap (lv_slider.c update_knob_pos), so a knob taken a
// little beside its middle jumped by that much (up to ~14 % on the popup's
// volume bar). Attached before the slider's own handlers, this moves the
// value by the finger's way from where it was pressed; a tap changes nothing.
namespace slider_follow {

struct State {
  int32_t press_x = 0;
  int32_t press_value = 0;
  bool pressed = false;
};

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
    return;
  }
  if (code == LV_EVENT_VALUE_CHANGED && state->pressed && indev) {
    // The knob's middle travels over the content width (the padding is the
    // knob's radius).
    const int32_t width = lv_obj_get_content_width(slider);
    if (width <= 0) return;
    const int32_t min = lv_slider_get_min_value(slider);
    const int32_t max = lv_slider_get_max_value(slider);
    int32_t value = state->press_value +
                    static_cast<int32_t>(static_cast<int64_t>(point.x - state->press_x) * (max - min) / width);
    if (value < min) value = min;
    if (value > max) value = max;
    if (value != lv_slider_get_value(slider)) lv_slider_set_value(slider, value, LV_ANIM_OFF);
    return;
  }
  if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) state->pressed = false;
}

// Call right after lv_slider_create, before adding the slider's own handlers
// (LVGL calls them in the order they were added).
inline void attach(lv_obj_t* slider) {
  if (!slider) return;
  State* state = new State();
  for (lv_event_code_t code : {LV_EVENT_PRESSED, LV_EVENT_VALUE_CHANGED, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST,
                               LV_EVENT_DELETE}) {
    lv_obj_add_event_cb(slider, on_event, code, state);
  }
}

}  // namespace slider_follow
