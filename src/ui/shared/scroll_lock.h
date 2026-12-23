#pragma once

#include <lvgl.h>

// A finger that scrolls a list up or down does only that until it lifts: no
// page, no way back and no popup's closing by a sideways move after it (user
// 2026-12-24: in Settings the list scrolled and the page went back at once).
// Asked before every swipe, wherever the list lies. LVGL forgets the list at
// the next touch, also while it still glides on.
namespace scroll_lock {

inline bool scrolls_upright(const lv_indev_t* input) {
  return input && lv_indev_get_scroll_obj(input) && lv_indev_get_scroll_dir(input) == LV_DIR_VER;
}

}  // namespace scroll_lock
