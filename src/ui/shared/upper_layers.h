#pragma once

#include <lvgl.h>

// Whether something on LVGL's layers above the screen is painted over `obj`:
// the status card, the pages' overview, a message, the Assist or timer card.
// A P4's camera frames go to the panel past LVGL, so they would paint over all
// of these (user 2026-12-25: the status card, pulled down over the camera
// popup, was gone under every new picture). The cards bring their own dim or
// surface, so an object with a background or one that draws by itself counts;
// the clear holders of hidden popups on the same layer do not.
namespace upper_layers {

inline bool paints(lv_obj_t* part, const lv_area_t& area) {
  if (lv_obj_has_flag(part, LV_OBJ_FLAG_HIDDEN) || lv_obj_get_style_opa(part, LV_PART_MAIN) == LV_OPA_TRANSP) return false;
  lv_area_t own;
  lv_obj_get_coords(part, &own);
  const bool over = own.x1 <= area.x2 && own.x2 >= area.x1 && own.y1 <= area.y2 && own.y2 >= area.y1;
  if (over && (lv_obj_get_style_bg_opa(part, LV_PART_MAIN) > LV_OPA_TRANSP || !lv_obj_check_type(part, &lv_obj_class))) {
    return true;
  }
  // A child lies inside its parent unless that one lets it out.
  if (!over && !lv_obj_has_flag(part, LV_OBJ_FLAG_OVERFLOW_VISIBLE)) return false;
  const uint32_t count = lv_obj_get_child_count(part);
  for (uint32_t i = 0; i < count; ++i) {
    if (paints(lv_obj_get_child(part, static_cast<int32_t>(i)), area)) return true;
  }
  return false;
}

inline bool cover(lv_obj_t* obj) {
  if (!obj) return false;
  lv_area_t area;
  lv_obj_get_coords(obj, &area);
  // The branch `obj` itself is in: a popup over the screensaver lies on the
  // top layer too, there only what comes after it is above it.
  lv_obj_t* branch = obj;
  while (lv_obj_t* parent = lv_obj_get_parent(branch)) {
    if (!lv_obj_get_parent(parent)) break;
    branch = parent;
  }
  lv_obj_t* const root = lv_obj_get_screen(obj);
  bool above = root != lv_layer_top() && root != lv_layer_sys();
  for (lv_obj_t* layer : {lv_layer_top(), lv_layer_sys()}) {
    const uint32_t count = lv_obj_get_child_count(layer);
    const uint32_t first = above ? 0 : layer == root ? static_cast<uint32_t>(lv_obj_get_index(branch)) + 1 : count;
    for (uint32_t i = first; i < count; ++i) {
      if (paints(lv_obj_get_child(layer, static_cast<int32_t>(i)), area)) return true;
    }
    if (layer == root) above = true;
  }
  return false;
}

}  // namespace upper_layers
