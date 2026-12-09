#pragma once

#include <lvgl.h>

// Text that does not fit scrolls back and forth (LVGL's scroll long mode): a
// 2 s pause at each end, then about 18 px/s, at least 0.3 s and at most 12 s
// per pass. The media popup's title and artist and the Settings pairing line
// move alike. A label whose text fits stays still.
namespace ui_text_scroll {

inline const lv_anim_t* animation() {
  static lv_anim_t anim;
  static bool initialized = false;
  if (!initialized) {
    lv_anim_init(&anim);
    lv_anim_set_delay(&anim, 2000);
    lv_anim_set_repeat_count(&anim, LV_ANIM_REPEAT_INFINITE);
    lv_anim_set_repeat_delay(&anim, 2000);
    lv_anim_set_reverse_delay(&anim, 2000);
    lv_anim_set_path_cb(&anim, lv_anim_path_linear);
    initialized = true;
  }
  return &anim;
}

inline void apply(lv_obj_t* label) {
  if (!label) return;
  lv_label_set_long_mode(label, LV_LABEL_LONG_SCROLL);
  lv_obj_set_style_anim(label, animation(), LV_PART_MAIN);
  lv_obj_set_style_anim_duration(label, lv_anim_speed_clamped(18, 300, 12000), LV_PART_MAIN);
}

// A text of any length at the same pace (user 2026-12-09: a long message
// ran far too fast). The speed form above holds a run to 10 s at most
// (lv_anim_speed_clamped keeps 0..10230 ms), so a text 400 px too long ran
// at 40 px/s; here the run's time comes from how far the text stands over.
// `width` is the label's, set by the caller.
// 20 px/s was still too fast on the panel (user 2026-12-10, b774).
constexpr int32_t kPacePxPerSecond = 12;

inline void apply_paced(lv_obj_t* label, const char* text, const lv_font_t* font, int32_t width) {
  if (!label) return;
  lv_point_t size{};
  lv_text_get_size(&size, text ? text : "", font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  const int32_t over = size.x - width;
  lv_label_set_long_mode(label, LV_LABEL_LONG_SCROLL);
  lv_obj_set_style_anim(label, animation(), LV_PART_MAIN);
  // A plain time in ms (no speed mark); a text that fits never runs.
  const uint32_t run_ms = over > 0 ? static_cast<uint32_t>(over) * 1000U / kPacePxPerSecond : 1000U;
  lv_obj_set_style_anim_duration(label, run_ms < 300U ? 300U : run_ms, LV_PART_MAIN);
}

}  // namespace ui_text_scroll
