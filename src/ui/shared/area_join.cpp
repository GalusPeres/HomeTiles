#include "src/ui/shared/area_join.h"

#include <Arduino.h>
#include <lvgl_private.h>

namespace area_join {
namespace {

#if defined(HOMETILES_POPUP_TIMING)
// Measurement: what a frame under the finger is made of (a dragged slider
// comes up in boxes, V2 2026-12-09). One line at most every 400 ms.
void report_pressed_frame(lv_display_t* display) {
  static uint32_t last_report = 0;
  lv_indev_t* input = lv_indev_get_next(nullptr);
  if (!input || lv_indev_get_state(input) != LV_INDEV_STATE_PRESSED) return;
  const uint32_t now = millis();
  if (now - last_report < 400) return;
  uint32_t open = 0;
  for (uint32_t i = 0; i < display->inv_p; ++i) {
    if (!display->inv_area_joined[i]) ++open;
  }
  if (open < 2) return;
  last_report = now;
  char line[320];
  int used = snprintf(line, sizeof(line), "[Areas] pressed frame, %lu areas:",
                      static_cast<unsigned long>(open));
  for (uint32_t i = 0; i < display->inv_p && used < static_cast<int>(sizeof(line)) - 28; ++i) {
    if (display->inv_area_joined[i]) continue;
    const lv_area_t& area = display->inv_areas[i];
    used += snprintf(line + used, sizeof(line) - used, " %ldx%ld@%ld,%ld",
                     static_cast<long>(lv_area_get_width(&area)),
                     static_cast<long>(lv_area_get_height(&area)),
                     static_cast<long>(area.x1), static_cast<long>(area.y1));
  }
  Serial.println(line);
}
#endif

void join(lv_event_t* event) {
  lv_display_t* display = static_cast<lv_display_t*>(lv_event_get_target(event));
  if (!display || display->inv_p < 2) return;
  bool changed = true;
  while (changed) {
    changed = false;
    for (uint32_t into = 0; into < display->inv_p; ++into) {
      if (display->inv_area_joined[into]) continue;
      for (uint32_t from = 0; from < display->inv_p; ++from) {
        if (from == into || display->inv_area_joined[from]) continue;
        lv_area_t& first = display->inv_areas[into];
        const lv_area_t& second = display->inv_areas[from];
        if (!lv_area_is_on(&first, &second)) continue;
        lv_area_t joined;
        lv_area_join(&joined, &first, &second);
        if (!worth_joining(lv_area_get_size(&first), lv_area_get_size(&second),
                           lv_area_get_size(&joined))) {
          continue;
        }
        first = joined;
        display->inv_area_joined[from] = 1;
        changed = true;
      }
    }
  }
#if defined(HOMETILES_POPUP_TIMING)
  report_pressed_frame(display);
#endif
}

}  // namespace

void attach(lv_display_t* display) {
  if (display) lv_display_add_event_cb(display, join, LV_EVENT_REFR_START, nullptr);
}

}  // namespace area_join
