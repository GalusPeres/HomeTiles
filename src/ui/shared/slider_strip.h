#pragma once

#include <lvgl.h>
#include <lvgl_private.h>
#include <stdint.h>

#include <initializer_list>

// A dragged lv_slider is drawn again only where its knob was and where it is
// now. LVGL marks the whole slider with every step: the Media popup's position
// bar went out in two bands of 467 rows on a panel the UI is turned on, each
// waited for the panel's read-out, and the bar got a new place in every second
// picture only (V2 log 2026-12-23: 140 frames, 104 not in the next picture,
// 19.9 ms each; the narrower volume bar took 7.5 ms and missed none).
//
// LVGL's own mark is taken back right after it came and the strip marked
// instead. Whatever is not certain keeps LVGL's mark: another mode, a slider
// that is upright, reversed, animated, has moved or was not drawn yet, a
// gradient or a picture along the bar.
namespace slider_strip {

// How many areas are marked: before LVGL steps the slider.
inline uint32_t mark(lv_obj_t* slider) {
  const lv_display_t* display = lv_obj_get_display(slider);
  return display ? display->inv_p : 0;
}

// The slider's strip between the value drawn last and its value now. False:
// the whole slider has to be drawn.
inline bool strip_of(lv_obj_t* slider, lv_area_t& strip) {
  if (!slider->rendered || !lv_obj_check_type(slider, &lv_slider_class)) return false;
  const lv_slider_t* s = reinterpret_cast<const lv_slider_t*>(slider);
  const lv_bar_t& bar = s->bar;
  const int32_t range = bar.max_value - bar.min_value;
  if (bar.mode != LV_BAR_MODE_NORMAL || bar.val_reversed || bar.start_value != bar.min_value || range <= 0 ||
      bar.cur_value_anim.anim_state >= 0 || bar.start_value_anim.anim_state >= 0 ||
      bar.orientation == LV_BAR_ORIENTATION_VERTICAL || lv_obj_get_width(slider) < lv_obj_get_height(slider) ||
      lv_obj_get_style_base_dir(slider, LV_PART_MAIN) == LV_BASE_DIR_RTL ||
      lv_obj_get_style_bg_grad_dir(slider, LV_PART_INDICATOR) != LV_GRAD_DIR_NONE ||
      lv_obj_get_style_bg_grad(slider, LV_PART_INDICATOR) != nullptr ||
      lv_obj_get_style_bg_image_src(slider, LV_PART_INDICATOR) != nullptr) {
    return false;
  }
  // The used part as draw_indic (lv_bar.c) places it, then and now.
  const lv_area_t& drawn = bar.indic_area;
  const int32_t left = slider->coords.x1 + lv_obj_get_style_pad_left(slider, LV_PART_MAIN);
  const int32_t length = slider->coords.x2 - lv_obj_get_style_pad_right(slider, LV_PART_MAIN) - left + 1;
  if (drawn.x1 != left || length <= 0) return false;
  const int32_t end = left + length * (bar.cur_value - bar.min_value) / range - 1;
  const lv_area_t& knob = s->right_knob_area;
  if (knob.x1 > drawn.x2 || knob.x2 < drawn.x2) return false;  // its middle is the used part's end
  const int32_t first = LV_MIN(drawn.x2, end);
  const int32_t last = LV_MAX(drawn.x2, end);
  // The used part's round end lies before its end, within its height; one
  // shorter than that changes as a whole.
  const int32_t height = lv_area_get_height(&drawn);
  const int32_t reach = LV_MAX(lv_obj_calculate_ext_draw_size(slider, LV_PART_KNOB),
                               lv_obj_calculate_ext_draw_size(slider, LV_PART_INDICATOR)) + 1;
  const int32_t edge = lv_obj_get_ext_draw_size(slider);
  strip.x1 = LV_MIN(first - (drawn.x2 - knob.x1), first - height) - reach;
  strip.x2 = last + (knob.x2 - drawn.x2) + reach;
  strip.x1 = LV_MAX(strip.x1, slider->coords.x1 - edge);
  strip.x2 = LV_MIN(strip.x2, slider->coords.x2 + edge);
  strip.y1 = slider->coords.y1 - edge;
  strip.y2 = slider->coords.y2 + edge;
  return strip.x1 <= strip.x2;
}

// Right after LVGL changed the value: `marked` is what mark() said before.
inline void narrow(lv_obj_t* slider, uint32_t marked) {
  lv_display_t* display = lv_obj_get_display(slider);
  if (!display || display->inv_p != marked + 1) return;  // nothing new, or more than the slider
  const int32_t edge = lv_obj_get_ext_draw_size(slider);
  lv_area_t whole = {slider->coords.x1 - edge, slider->coords.y1 - edge, slider->coords.x2 + edge,
                     slider->coords.y2 + edge};
  const lv_area_t screen = {0, 0, lv_display_get_horizontal_resolution(display) - 1,
                            lv_display_get_vertical_resolution(display) - 1};
  if (!lv_obj_area_is_visible(slider, &whole) || !lv_area_intersect(&whole, &whole, &screen) ||
      !lv_area_is_equal(&whole, &display->inv_areas[marked])) {
    return;
  }
  lv_area_t strip;
  if (!strip_of(slider, strip)) return;
  display->inv_p = marked;
  lv_obj_invalidate_area(slider, &strip);
}

// For an lv_slider without slider_follow.h; before its own handlers.
inline void on_step(lv_event_t* e) {
  uint32_t* marked = static_cast<uint32_t*>(lv_event_get_user_data(e));
  lv_obj_t* slider = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_DELETE) delete marked;
  else if (code == LV_EVENT_PRESSING) *marked = mark(slider);
  else narrow(slider, *marked);
}

inline void attach(lv_obj_t* slider) {
  if (!slider) return;
  uint32_t* marked = new uint32_t(UINT32_MAX - 1);
  for (int code : {LV_EVENT_PRESSING | LV_EVENT_PREPROCESS, LV_EVENT_VALUE_CHANGED | LV_EVENT_PREPROCESS,
                   static_cast<int>(LV_EVENT_DELETE)}) {
    lv_obj_add_event_cb(slider, on_step, static_cast<lv_event_code_t>(code), marked);
  }
}

}  // namespace slider_strip
