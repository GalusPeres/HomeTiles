// Short answers for the LVGL functions that every widget change and every
// drawn object goes through, counted with callgrind on the Linux build
// (2026-12-22). Each one answers only the case that is certain and otherwise
// calls LVGL's own function, so nothing LVGL does changes. Every build links
// them with -Wl,--wrap=<name> (release workflow and
// tools/build-firmware-local.ps1); without the option LVGL's own functions
// run and this file does nothing.
//
// lv_display_send_event: LVGL sends LV_EVENT_REFR_REQUEST with every
// invalidation and every layout mark, and LV_EVENT_INVALIDATE_AREA with every
// invalidation, through the display's whole callback list, twice each time.
// LVGL 9.6 also puts one entry into that list for every label whose text still
// has to be measured (lv_label.c, LV_EVENT_UPDATE_LAYOUT_COMPLETED). While a
// page or a popup is built, every change therefore walks past every label
// built so far: 30 % of opening Settings, 1,881 sends past up to 40 entries.
// The only receiver of the request is LVGL's own handler, which resumes the
// refresh timer (lv_display.c disp_event_cb), and of the areas a list that
// scrolls (area_hook.h).
//
// lv_obj_get_style_prop_internal: most properties LVGL asks for are set
// nowhere (blur, transform, border side: 19,000 of 28,000 lookups in the same
// run). The object's own bits say so (LV_OBJ_STYLE_CACHE); an inherited
// property needs the parents' bits, too. Those get the default at once
// instead of after four calls.
//
// lv_event_send: an object's callbacks are asked twice for every event, and
// most have none for it.
//
// lv_obj_send_event: every drawn object gets six events, and four of them (the
// begin and the end of its main and post drawing) have a receiver only where
// somebody added one: LVGL's own classes ignore them, but for the QR code, the
// bar code and the LED, and for the blur LVGL 9.6 looks up at the end of every
// object's main drawing, which nothing here uses. The two real drawings are
// left out where they draw nothing: a box without a background, picture,
// border, outline and shadow (rows and columns that only hold others), and the
// second drawing of a box or text without a scrollbar and a late border. LVGL
// looks up 20 and 10 properties to find that out.
//
// lv_obj_refresh_ext_draw_size: with every style change LVGL asks how far an
// object's shadow and outline reach out, by an event through its classes. A box
// or button without either reaches nowhere.
//
// lv_obj_set_local_style_prop, lv_label_set_text: LVGL never looks whether the
// new value is the old one. It marks the object, and what lies in it, for a new
// drawing every time. Opening the Weather or the Media popup set the card's
// color twice and drew the whole popup twice (650,000 of 1,570,000 px), and a
// Home Assistant message that changes nothing redrew its tile. A color, number
// or text that is there already now stays. Pointers (fonts, pictures, grids,
// gradients) always go to LVGL: what they point to may have changed.

#include <lvgl.h>
#include <lvgl_private.h>

#include "src/core/display/area_hook.h"

namespace {

#if LV_OBJ_STYLE_CACHE && !LV_USE_OBJ_PROPERTY
// How a built-in property is answered when no style of the object sets it.
enum Kind : uint8_t { kPlain, kInherited, kAsk };

struct Defaults {
  lv_style_value_t value[LV_STYLE_NUM_BUILT_IN_PROPS];
  uint8_t kind[LV_STYLE_NUM_BUILT_IN_PROPS];
};
Defaults g_defaults;
bool g_defaults_ready = false;

void prepare_defaults() {
  for (uint32_t prop = 0; prop < LV_STYLE_NUM_BUILT_IN_PROPS; ++prop) {
    const lv_style_prop_t id = static_cast<lv_style_prop_t>(prop);
    g_defaults.value[prop] = lv_style_prop_get_default(id);
    // The class gives a width and a height when no style does.
    g_defaults.kind[prop] = id == LV_STYLE_WIDTH || id == LV_STYLE_HEIGHT ? kAsk
                            : lv_style_prop_has_flag(id, LV_STYLE_PROP_FLAG_INHERITABLE) ? kInherited
                                                                                         : kPlain;
  }
  g_defaults_ready = true;
}

// lv_obj_style.c STYLE_PROP_SHIFTED: one bit for eight properties.
inline uint32_t prop_bit(lv_style_prop_t prop) { return static_cast<uint32_t>(1) << (prop >> 3); }
#endif

// How two values of a property are compared; kOther ones are never skipped.
enum Compare : uint8_t { kNumber, kColor, kOther };

Compare compare_of(lv_style_prop_t prop) {
  switch (prop) {
    case LV_STYLE_BG_COLOR:
    case LV_STYLE_BG_GRAD_COLOR:
    case LV_STYLE_BG_IMAGE_RECOLOR:
    case LV_STYLE_BORDER_COLOR:
    case LV_STYLE_OUTLINE_COLOR:
    case LV_STYLE_SHADOW_COLOR:
    case LV_STYLE_IMAGE_RECOLOR:
    case LV_STYLE_LINE_COLOR:
    case LV_STYLE_ARC_COLOR:
    case LV_STYLE_TEXT_COLOR:
    case LV_STYLE_TEXT_OUTLINE_STROKE_COLOR:
    case LV_STYLE_DROP_SHADOW_COLOR:
    case LV_STYLE_RECOLOR:
      return kColor;
    case LV_STYLE_BG_GRAD:
    case LV_STYLE_BG_IMAGE_SRC:
    case LV_STYLE_IMAGE_COLORKEY:
    case LV_STYLE_ARC_IMAGE_SRC:
    case LV_STYLE_TEXT_FONT:
    case LV_STYLE_COLOR_FILTER_DSC:
    case LV_STYLE_ANIM:
    case LV_STYLE_TRANSITION:
    case LV_STYLE_BITMAP_MASK_SRC:
    case LV_STYLE_GRID_COLUMN_DSC_ARRAY:
    case LV_STYLE_GRID_ROW_DSC_ARRAY:
      return kOther;
    default:
      return prop < LV_STYLE_NUM_BUILT_IN_PROPS ? kNumber : kOther;
  }
}

// lv_label.c LV_LABEL_DOT_BEGIN_INV, private to that file.
constexpr uint32_t kNoDots = 0xFFFFFFFF;

// Somebody added a callback for this event to the object.
bool has_receiver(const lv_obj_t* obj, lv_event_code_t event_code) {
  if (!obj->spec_attr) return false;
  const lv_array_t& list = obj->spec_attr->event_list.array;
  lv_event_dsc_t* const* at = reinterpret_cast<lv_event_dsc_t* const*>(list.data);
  for (uint32_t i = 0; i < list.size; ++i) {
    const uint32_t code = at[i]->filter & ~static_cast<uint32_t>(LV_EVENT_PREPROCESS);
    if (code == LV_EVENT_ALL || code == static_cast<uint32_t>(event_code)) return true;
  }
  return false;
}

// LVGL's own class does something at the begin or end of a drawing.
bool class_draws_at_edges(const lv_obj_t* obj) {
#if LV_USE_QRCODE
  if (obj->class_p == &lv_qrcode_class) return true;
#endif
#if LV_USE_BARCODE
  if (obj->class_p == &lv_barcode_class) return true;
#endif
#if LV_USE_LED
  if (obj->class_p == &lv_led_class) return true;
#endif
#if LV_OBJ_STYLE_CACHE && !LV_USE_OBJ_PROPERTY
  return (obj->style_main_prop_is_set & prop_bit(LV_STYLE_BLUR_RADIUS)) != 0;
#else
  return true;
#endif
}

#if LV_OBJ_STYLE_CACHE && !LV_USE_OBJ_PROPERTY
// A box draws nothing by itself (lv_obj.c lv_obj_draw, LV_EVENT_DRAW_MAIN).
bool draws_nothing(lv_obj_t* obj) {
  if (obj->class_p != &lv_obj_class) return false;
  const uint32_t own = obj->style_main_prop_is_set;
  if (own & prop_bit(LV_STYLE_BLUR_RADIUS)) return false;
  if (!(own & (prop_bit(LV_STYLE_BG_OPA) | prop_bit(LV_STYLE_BG_IMAGE_SRC) | prop_bit(LV_STYLE_BORDER_WIDTH) |
               prop_bit(LV_STYLE_OUTLINE_WIDTH) | prop_bit(LV_STYLE_SHADOW_WIDTH) | prop_bit(LV_STYLE_DROP_SHADOW_OPA)))) {
    return true;  // none of them set: LVGL's defaults are "nothing"
  }
  return lv_obj_get_style_bg_opa(obj, LV_PART_MAIN) == LV_OPA_TRANSP &&
         lv_obj_get_style_border_width(obj, LV_PART_MAIN) == 0 &&
         lv_obj_get_style_outline_width(obj, LV_PART_MAIN) == 0 &&
         lv_obj_get_style_shadow_width(obj, LV_PART_MAIN) == 0 &&
         lv_obj_get_style_bg_image_src(obj, LV_PART_MAIN) == nullptr;
}

// Nothing follows after its children (LV_EVENT_DRAW_POST): no scrollbar, no
// border drawn last. Only classes that add nothing there themselves.
bool draws_nothing_after(lv_obj_t* obj) {
  const lv_obj_class_t* kind = obj->class_p;
  if (kind != &lv_obj_class && kind != &lv_label_class && kind != &lv_button_class) return false;
  if (obj->style_main_prop_is_set & prop_bit(LV_STYLE_BORDER_POST) &&
      lv_obj_get_style_border_post(obj, LV_PART_MAIN)) {
    return false;
  }
  if (!lv_obj_is_scrollable(obj) || lv_obj_get_scrollbar_mode(obj) == LV_SCROLLBAR_MODE_OFF) return true;
  // Every text is scrollable by default, and LVGL measures it for a scrollbar
  // that has no background, border or shadow and is never seen.
  return !(obj->style_other_prop_is_set & (prop_bit(LV_STYLE_BG_OPA) | prop_bit(LV_STYLE_BORDER_WIDTH) |
                                           prop_bit(LV_STYLE_SHADOW_WIDTH) | prop_bit(LV_STYLE_BLUR_RADIUS)));
}
// A box or button has nothing beyond its edges and had nothing before
// (lv_obj_draw.c lv_obj_calculate_ext_draw_size).
bool stays_inside(const lv_obj_t* obj) {
  if (obj->class_p != &lv_obj_class && obj->class_p != &lv_button_class) return false;
  if (obj->spec_attr && obj->spec_attr->ext_draw_size) return false;
  return !(obj->style_main_prop_is_set & (prop_bit(LV_STYLE_SHADOW_WIDTH) | prop_bit(LV_STYLE_OUTLINE_WIDTH) |
                                          prop_bit(LV_STYLE_DROP_SHADOW_OPA) | prop_bit(LV_STYLE_TRANSFORM_WIDTH) |
                                          prop_bit(LV_STYLE_TRANSFORM_HEIGHT)));
}
#else
bool stays_inside(const lv_obj_t*) { return false; }
bool draws_nothing(lv_obj_t*) { return false; }
bool draws_nothing_after(lv_obj_t*) { return false; }
#endif

// The object's own style for this selector has exactly this value.
bool has_local_value(const lv_obj_t* obj, lv_style_prop_t prop, const lv_style_value_t& value,
                     lv_style_selector_t selector) {
  const Compare compare = compare_of(prop);
  if (compare == kOther) return false;
  for (uint32_t i = 0; i < obj->style_cnt; ++i) {
    const lv_obj_style_t& style = obj->styles[i];
    // A running transition covers the local value; setting it ends that.
    if (style.is_trans || style.is_disabled) return false;
    if (!style.is_local) return false;  // local styles come before the others
    if (style.selector != selector) continue;
    lv_style_value_t now;
    if (lv_style_get_prop(style.style, prop, &now) != LV_STYLE_RES_FOUND) return false;
    return compare == kColor ? lv_color_eq(now.color, value.color) : now.num == value.num;
  }
  return false;
}

}  // namespace

extern "C" {

// Weak: a build without the linker options has no such names.
lv_result_t __real_lv_display_send_event(lv_display_t* disp, lv_event_code_t code, void* param)
    __attribute__((weak));
lv_style_value_t __real_lv_obj_get_style_prop_internal(const lv_obj_t* obj, lv_part_t part, lv_style_prop_t prop)
    __attribute__((weak));
lv_result_t __real_lv_event_send(lv_event_list_t* list, lv_event_t* e, bool preprocess)
    __attribute__((weak));
lv_result_t __real_lv_obj_send_event(lv_obj_t* obj, lv_event_code_t event_code, void* param)
    __attribute__((weak));
void __real_lv_obj_set_local_style_prop(lv_obj_t* obj, lv_style_prop_t prop, lv_style_value_t value,
                                        lv_style_selector_t selector) __attribute__((weak));
void __real_lv_label_set_text(lv_obj_t* obj, const char* text) __attribute__((weak));
void __real_lv_obj_refresh_ext_draw_size(lv_obj_t* obj) __attribute__((weak));

lv_result_t __wrap_lv_display_send_event(lv_display_t* disp, lv_event_code_t code, void* param) {
  if (disp) {
    if (code == LV_EVENT_REFR_REQUEST) {
      if (disp->refr_timer) lv_timer_resume(disp->refr_timer);
      return LV_RESULT_OK;
    }
    if (code == LV_EVENT_INVALIDATE_AREA) {
      area_hook::marking(param);
      return LV_RESULT_OK;
    }
  }
  return __real_lv_display_send_event(disp, code, param);
}

lv_style_value_t LV_ATTRIBUTE_FAST_MEM __wrap_lv_obj_get_style_prop_internal(const lv_obj_t* obj, lv_part_t part,
                                                                             lv_style_prop_t prop) {
#if LV_OBJ_STYLE_CACHE && !LV_USE_OBJ_PROPERTY
  if (prop < LV_STYLE_NUM_BUILT_IN_PROPS) {
    if (!g_defaults_ready) prepare_defaults();
    const uint8_t kind = g_defaults.kind[prop];
    const uint32_t bit = prop_bit(prop);
    const uint32_t own = part == LV_PART_MAIN ? obj->style_main_prop_is_set : obj->style_other_prop_is_set;
    if (!(own & bit) && kind != kAsk) {
      if (kind == kPlain) return g_defaults.value[prop];
      // Inherited: another part asks its object's main part first, then up.
      const lv_obj_t* from = part == LV_PART_MAIN ? obj->parent : obj;
      while (from && !(from->style_main_prop_is_set & bit)) from = from->parent;
      if (!from) return g_defaults.value[prop];
    }
  }
#endif
  return __real_lv_obj_get_style_prop_internal(obj, part, prop);
}

lv_result_t LV_ATTRIBUTE_FAST_MEM __wrap_lv_event_send(lv_event_list_t* list, lv_event_t* e, bool preprocess) {
  if (!list) return LV_RESULT_OK;
  if (e && !e->deleted) {
    lv_event_dsc_t* const* at = reinterpret_cast<lv_event_dsc_t* const*>(list->array.data);
    const uint32_t size = list->array.size;
    uint32_t i = 0;
    for (; i < size; ++i) {
      const uint32_t filter = at[i]->filter;
      if (((filter & LV_EVENT_PREPROCESS) != 0) != preprocess) continue;
      const uint32_t code = filter & ~static_cast<uint32_t>(LV_EVENT_PREPROCESS);
      if (code == LV_EVENT_ALL || code == static_cast<uint32_t>(e->code)) break;
    }
    if (i == size) return LV_RESULT_OK;
  }
  return __real_lv_event_send(list, e, preprocess);
}

lv_result_t LV_ATTRIBUTE_FAST_MEM __wrap_lv_obj_send_event(lv_obj_t* obj, lv_event_code_t event_code, void* param) {
  switch (event_code) {
    case LV_EVENT_DRAW_MAIN_BEGIN:
    case LV_EVENT_DRAW_MAIN_END:
    case LV_EVENT_DRAW_POST_BEGIN:
    case LV_EVENT_DRAW_POST_END:
      if (obj && !has_receiver(obj, event_code) && !class_draws_at_edges(obj)) return LV_RESULT_OK;
      break;
    case LV_EVENT_DRAW_MAIN:
      if (obj && draws_nothing(obj) && !has_receiver(obj, event_code)) return LV_RESULT_OK;
      break;
    case LV_EVENT_DRAW_POST:
      if (obj && draws_nothing_after(obj) && !has_receiver(obj, event_code)) return LV_RESULT_OK;
      break;
    default:
      break;
  }
  return __real_lv_obj_send_event(obj, event_code, param);
}

void __wrap_lv_obj_refresh_ext_draw_size(lv_obj_t* obj) {
  if (obj && stays_inside(obj) && !has_receiver(obj, LV_EVENT_REFR_EXT_DRAW_SIZE)) return;
  __real_lv_obj_refresh_ext_draw_size(obj);
}

void __wrap_lv_obj_set_local_style_prop(lv_obj_t* obj, lv_style_prop_t prop, lv_style_value_t value,
                                        lv_style_selector_t selector) {
  if (obj && has_local_value(obj, prop, value, selector)) return;
  __real_lv_obj_set_local_style_prop(obj, prop, value, selector);
}

void __wrap_lv_label_set_text(lv_obj_t* obj, const char* text) {
  if (obj && text && lv_obj_check_type(obj, &lv_label_class)) {
    const lv_label_t* label = reinterpret_cast<const lv_label_t*>(obj);
    // A text shortened with dots holds the dots, not what was set.
    if (label->text && label->text != text && !label->static_txt && label->dot_begin == kNoDots &&
        lv_strcmp(label->text, text) == 0) {
      return;
    }
  }
  __real_lv_label_set_text(obj, text);
}

}  // extern "C"
