#pragma once

#include <lvgl.h>
#include <lvgl_private.h>

// What a touched control does with a moving finger itself, so a swipe that
// starts on it is its own and no gesture of the screen: a slider, an arc or
// a roller, a control that follows the finger through its own pressing
// handler (the Light popup's color field, a cover's bar), one that takes no
// part in gestures (level_bar.h, slider_follow.h), and a list that scrolls
// that way. Looked up from the pressed object to `root` (not included).
namespace touch_drag {

struct Owned {
  bool sideways = false;
  bool upright = false;
};

// `watcher` is the screen's own pressing handler on a pressed object
// (UIManager), which is no control's.
inline bool follows_finger(lv_obj_t* object, lv_event_cb_t watcher) {
  const uint32_t count = lv_obj_get_event_count(object);
  for (uint32_t i = 0; i < count; ++i) {
    lv_event_dsc_t* dsc = lv_obj_get_event_dsc(object, i);
    if (!dsc || lv_event_dsc_get_cb(dsc) == watcher) continue;
    // Without the flag bits above the code (LV_EVENT_PREPROCESS and later).
    if (static_cast<lv_event_code_t>(dsc->filter & 0x7FFF) == LV_EVENT_PRESSING) return true;
  }
  return false;
}

inline bool is_drag_widget(lv_obj_t* object) {
#if LV_USE_SLIDER
  if (lv_obj_check_type(object, &lv_slider_class)) return true;
#endif
#if LV_USE_ARC
  if (lv_obj_check_type(object, &lv_arc_class)) return true;
#endif
#if LV_USE_ROLLER
  if (lv_obj_check_type(object, &lv_roller_class)) return true;
#endif
  return false;
}

inline Owned owned(lv_obj_t* pressed, lv_obj_t* root, lv_event_cb_t watcher) {
  Owned result;
  for (lv_obj_t* object = pressed; object && object != root; object = lv_obj_get_parent(object)) {
    if (!lv_obj_has_flag(object, LV_OBJ_FLAG_GESTURE_BUBBLE) || is_drag_widget(object) ||
        follows_finger(object, watcher)) {
      result.sideways = true;
      result.upright = true;
      return result;
    }
    if (!lv_obj_has_flag(object, LV_OBJ_FLAG_SCROLLABLE)) continue;
    const lv_dir_t dir = lv_obj_get_scroll_dir(object);
    if ((dir & LV_DIR_HOR) && (lv_obj_get_scroll_left(object) > 0 || lv_obj_get_scroll_right(object) > 0)) {
      result.sideways = true;
    }
    if ((dir & LV_DIR_VER) && (lv_obj_get_scroll_top(object) > 0 || lv_obj_get_scroll_bottom(object) > 0)) {
      result.upright = true;
    }
  }
  return result;
}

}  // namespace touch_drag
