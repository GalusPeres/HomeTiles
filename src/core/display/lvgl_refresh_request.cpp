// LVGL sends LV_EVENT_REFR_REQUEST with every invalidation and every layout
// mark, and LV_EVENT_INVALIDATE_AREA with every invalidation, through the
// display's whole callback list, twice each time. LVGL 9.6 also puts one entry
// into that list for every label whose text still has to be measured
// (lv_label.c, LV_EVENT_UPDATE_LAYOUT_COMPLETED). While a page or a popup is
// built, every change therefore walks past every label built so far: 30 % of
// opening Settings on the Linux build (callgrind, 2026-12-22, 1,881 sends past
// up to 40 entries each).
//
// The only receiver of the request is LVGL's own handler, which resumes the
// refresh timer (lv_display.c disp_event_cb), and nobody rounds areas here
// (LV_EVENT_INVALIDATE_AREA). Both are answered directly. Every build links
// with -Wl,--wrap=lv_display_send_event (release workflow and
// tools/build-firmware-local.ps1); without it LVGL's own function runs and
// this file does nothing.

#include <lvgl.h>
#include <lvgl_private.h>

extern "C" {

// Weak: a build without the linker option has no such name.
lv_result_t __real_lv_display_send_event(lv_display_t* disp, lv_event_code_t code, void* param)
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

}  // extern "C"
