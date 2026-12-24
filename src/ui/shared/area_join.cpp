#include "src/ui/shared/area_join.h"

#include <Arduino.h>
#include <lvgl_private.h>

#if defined(CONFIG_IDF_TARGET_ESP32P4)
#include "src/devices/common/p4_dsi_readout.h"
namespace panel_readout = p4_dsi_readout;
#define AREA_JOIN_NOTES_FRAME
#elif defined(CONFIG_IDF_TARGET_ESP32S3) || defined(CONFIG_IDF_TARGET_ESP32S31)
#include "src/devices/common/rgb_readout.h"
namespace panel_readout = rgb_readout;
#define AREA_JOIN_NOTES_FRAME
#endif

namespace area_join {
namespace {

// The same builds as popup_timing.h: b724 asked for a define that only that
// header sets, and never logged.
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
// Measurement: what a frame is made of, as marked and before anything is
// cut: frames under the finger (a dragged slider comes up in boxes, V2
// 2026-12-09) and large ones (an opening popup). One line at most every 400 ms.
void report_frame(lv_display_t* display) {
  static uint32_t last_report = 0;
  lv_indev_t* input = lv_indev_get_next(nullptr);
  const bool pressed = input && lv_indev_get_state(input) == LV_INDEV_STATE_PRESSED;
  uint32_t open = 0;
  uint32_t pixels = 0;
  for (uint32_t i = 0; i < display->inv_p; ++i) {
    if (display->inv_area_joined[i]) continue;
    ++open;
    pixels += lv_area_get_size(&display->inv_areas[i]);
  }
  if (open < 2 || (!pressed && pixels < 300000)) return;
  const uint32_t now = millis();
  if (now - last_report < 400) return;
  last_report = now;
  char line[320];
  int used = snprintf(line, sizeof(line), "[Areas] %s frame, %lu areas:",
                      pressed ? "pressed" : "large", static_cast<unsigned long>(open));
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
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  report_frame(display);
#endif
  for (uint32_t large = 0; large < display->inv_p; ++large) {
    if (display->inv_area_joined[large]) continue;
    for (uint32_t small = 0; small < display->inv_p; ++small) {
      if (small == large || display->inv_area_joined[small]) continue;
      if (lv_area_get_size(&display->inv_areas[small]) > lv_area_get_size(&display->inv_areas[large])) continue;
      cut_overlap(display->inv_areas[large], display->inv_areas[small]);
    }
  }
}

#if defined(AREA_JOIN_NOTES_FRAME)
// How much of the screen this frame redraws (p4_dsi_readout.h, rgb_readout.h:
// the pieces of a large frame do not wait for the panel's read-out).
void note_frame_size(lv_event_t* event) {
  lv_display_t* display = static_cast<lv_display_t*>(lv_event_get_target(event));
  if (!display) return;
  uint32_t pixels = 0;
  for (uint32_t i = 0; i < display->inv_p; ++i) {
    if (!display->inv_area_joined[i]) pixels += lv_area_get_size(&display->inv_areas[i]);
  }
  panel_readout::noteFrame(pixels, static_cast<uint32_t>(lv_display_get_horizontal_resolution(display)) *
                                       static_cast<uint32_t>(lv_display_get_vertical_resolution(display)));
}
#endif

}  // namespace

void attach(lv_display_t* display) {
  if (!display) return;
#if defined(AREA_JOIN_NOTES_FRAME)
  lv_display_add_event_cb(display, note_frame_size, LV_EVENT_REFR_START, nullptr);
#endif
  lv_display_add_event_cb(display, join, LV_EVENT_REFR_START, nullptr);
}

}  // namespace area_join
