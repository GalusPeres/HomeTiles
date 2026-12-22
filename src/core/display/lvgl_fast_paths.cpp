// Short answers for the three LVGL functions that every widget change and
// every drawn object goes through, counted with callgrind on the Linux build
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
// refresh timer (lv_display.c disp_event_cb), and nobody rounds areas here.
//
// lv_obj_get_style_prop_internal: most properties LVGL asks for are set
// nowhere (blur, transform, border side: 19,000 of 28,000 lookups in the same
// run). The object's own bits say so (LV_OBJ_STYLE_CACHE); an inherited
// property needs the parents' bits, too. Those get the default at once
// instead of after four calls.
//
// lv_event_send: an object's callbacks are asked twice for every event, and
// most have none for it.

#include <lvgl.h>
#include <lvgl_private.h>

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

}  // namespace

extern "C" {

// Weak: a build without the linker options has no such names.
lv_result_t __real_lv_display_send_event(lv_display_t* disp, lv_event_code_t code, void* param)
    __attribute__((weak));
lv_style_value_t __real_lv_obj_get_style_prop_internal(const lv_obj_t* obj, lv_part_t part, lv_style_prop_t prop)
    __attribute__((weak));
lv_result_t __real_lv_event_send(lv_event_list_t* list, lv_event_t* e, bool preprocess)
    __attribute__((weak));

lv_result_t __wrap_lv_display_send_event(lv_display_t* disp, lv_event_code_t code, void* param) {
  if (disp) {
    if (code == LV_EVENT_REFR_REQUEST) {
      if (disp->refr_timer) lv_timer_resume(disp->refr_timer);
      return LV_RESULT_OK;
    }
    if (code == LV_EVENT_INVALIDATE_AREA) return LV_RESULT_OK;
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

}  // extern "C"
