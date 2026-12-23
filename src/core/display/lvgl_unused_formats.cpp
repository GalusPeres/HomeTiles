// LVGL's drawing routines for every color format it can draw into are linked
// into internal RAM (LV_ATTRIBUTE_FAST_MEM), whether anything is drawn in that
// format or not. Nothing here draws into an I1, RGB888 or XRGB8888 picture,
// and only the Tab5's display takes RGB565 with swapped bytes: 15 KB of
// internal RAM on every board, 8 KB on the Tab5 (link maps, 2026-12-23).
// lv_conf.h can leave the formats out, but takes them as picture sources, too.
//
// Every build links these names with -Wl,--wrap=<name>
// (tools/build-firmware-local.ps1 and the release workflow), so LVGL's own
// routines are not referenced any more and the linker drops them. If something
// ever does draw into such a picture, the log says so.

#include <Arduino.h>
#include <lvgl.h>
#include <lvgl_private.h>

#include "src/devices/device_select.h"

namespace {

void missing(const char* format) {
  static uint32_t last_ms = 0;
  const uint32_t now_ms = millis();
  if (last_ms && now_ms - last_ms < 10000) return;
  last_ms = now_ms ? now_ms : 1;
  Serial.printf("[LVGL] Drawing into a %s picture is not built in (lvgl_unused_formats.cpp)\n", format);
}

}  // namespace

extern "C" {

void __wrap_lv_draw_sw_blend_color_to_i1(lv_draw_sw_blend_fill_dsc_t*) { missing("I1"); }
void __wrap_lv_draw_sw_blend_image_to_i1(lv_draw_sw_blend_image_dsc_t*) { missing("I1"); }
void __wrap_lv_draw_sw_blend_color_to_rgb888(lv_draw_sw_blend_fill_dsc_t*, uint32_t) { missing("RGB888"); }
void __wrap_lv_draw_sw_blend_image_to_rgb888(lv_draw_sw_blend_image_dsc_t*, uint32_t) { missing("RGB888"); }

#if defined(DEVICE_M5STACKS_TAB5)
// Weak: a build without the linker options has no such names.
void __real_lv_draw_sw_blend_color_to_rgb565_swapped(lv_draw_sw_blend_fill_dsc_t* dsc) __attribute__((weak));
void __real_lv_draw_sw_blend_image_to_rgb565_swapped(lv_draw_sw_blend_image_dsc_t* dsc) __attribute__((weak));
void LV_ATTRIBUTE_FAST_MEM __wrap_lv_draw_sw_blend_color_to_rgb565_swapped(lv_draw_sw_blend_fill_dsc_t* dsc) {
  __real_lv_draw_sw_blend_color_to_rgb565_swapped(dsc);
}
void LV_ATTRIBUTE_FAST_MEM __wrap_lv_draw_sw_blend_image_to_rgb565_swapped(lv_draw_sw_blend_image_dsc_t* dsc) {
  __real_lv_draw_sw_blend_image_to_rgb565_swapped(dsc);
}
#else
void __wrap_lv_draw_sw_blend_color_to_rgb565_swapped(lv_draw_sw_blend_fill_dsc_t*) { missing("RGB565_SWAPPED"); }
void __wrap_lv_draw_sw_blend_image_to_rgb565_swapped(lv_draw_sw_blend_image_dsc_t*) { missing("RGB565_SWAPPED"); }
#endif

}  // extern "C"
