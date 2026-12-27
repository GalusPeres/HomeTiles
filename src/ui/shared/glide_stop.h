#pragma once

#include <lvgl.h>
#include <lvgl_private.h>

// A finger that comes down on a list while it still glides stops it, and that
// is all: it goes on scrolling from there, but nothing under it is pressed, as
// on a phone. LVGL stops the list, too, but the touch counted for whatever just
// passed under the finger: in Settings > Display it switched the swipe
// animation off, unnoticed (S3, user 2026-12-27), and a slider jumped there.
namespace glide_stop {
namespace detail {

inline lv_obj_t* g_gliding = nullptr;  // when the finger came down
inline bool g_stops = false;           // this touch does

inline bool holds(lv_obj_t* list, lv_obj_t* object) {
  for (; object; object = lv_obj_get_parent(object)) {
    if (object == list) return true;
  }
  return false;
}

inline void on_event(lv_event_t* e) {
  lv_indev_t* const input = static_cast<lv_indev_t*>(lv_event_get_user_data(e));
  switch (static_cast<int>(lv_event_get_code(e))) {
    case LV_EVENT_PRESSED: {
      lv_obj_t* const list = g_gliding;
      lv_obj_t* const pressed = static_cast<lv_obj_t*>(lv_event_get_param(e));
      g_gliding = nullptr;
      // Beside the list, or on something that lies over it: a touch like any.
      g_stops = list && holds(list, pressed);
      if (!g_stops || pressed == list) return;
      // It came down on the list itself, between everything in it.
      lv_indev_stop_processing(input);
      input->pointer.act_obj = list;
      lv_obj_send_event(list, LV_EVENT_PRESSED, input);
      return;
    }
    case LV_EVENT_SHORT_CLICKED:
    case LV_EVENT_CLICKED:
    case LV_EVENT_LONG_PRESSED:
    case LV_EVENT_LONG_PRESSED_REPEAT:
      if (g_stops) lv_indev_stop_processing(input);
      return;
    default:
      return;
  }
}

}  // namespace detail

inline void attach(lv_indev_t* input) { lv_indev_add_event_cb(input, detail::on_event, LV_EVENT_ALL, input); }

// The finger is down, before LVGL hears of it. The list that glides at its
// first place is the one it stops.
inline void touched(lv_indev_t* input) {
  if (!input->pointer.act_obj) detail::g_gliding = input->pointer.scroll_obj;
}

}  // namespace glide_stop
