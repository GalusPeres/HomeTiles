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

// Whether a control that follows the finger lies right beside `point`: as far
// as it is high, at most `most`. A finger that comes down there meant the
// control and slides on beside it, which is no gesture of the screen (user
// 2026-12-24: a slider missed by a little closed the popup).
inline bool missed_control(const lv_point_t& point, lv_obj_t* root, lv_event_cb_t watcher, int32_t most) {
  struct Search {
    lv_point_t point;
    lv_obj_t* root;
    lv_event_cb_t watcher;
    int32_t most;
    bool found;
  } search{point, root, watcher, most, false};
  if (!root) return false;
  lv_obj_tree_walk(root, [](lv_obj_t* object, void* data) {
    Search& s = *static_cast<Search*>(data);
    if (lv_obj_has_flag(object, LV_OBJ_FLAG_HIDDEN)) return LV_OBJ_TREE_WALK_SKIP_CHILDREN;
    if (object == s.root || !lv_obj_has_flag(object, LV_OBJ_FLAG_CLICKABLE) ||
        (lv_obj_has_flag(object, LV_OBJ_FLAG_GESTURE_BUBBLE) && !is_drag_widget(object) &&
         !follows_finger(object, s.watcher))) {
      return LV_OBJ_TREE_WALK_NEXT;
    }
    lv_area_t area;
    lv_obj_get_click_area(object, &area);
    const int32_t thin = LV_MIN(lv_area_get_width(&area), lv_area_get_height(&area));
    lv_area_increase(&area, LV_CLAMP(s.most / 2, thin, s.most), LV_CLAMP(s.most / 2, thin, s.most));
    s.found = lv_area_is_point_on(&area, &s.point, 0);
    return s.found ? LV_OBJ_TREE_WALK_END : LV_OBJ_TREE_WALK_NEXT;
  }, &search);
  return search.found;
}

}  // namespace touch_drag
