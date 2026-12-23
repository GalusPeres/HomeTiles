#include "src/ui/navigation/page_wipe.h"

#if defined(DEVICE_PAGE_WIPE)

#include <Arduino.h>
#include <lvgl_private.h>

#include "src/core/hardware/board_hal.h"
#include "src/ui/tabs/tiles/page_preview.h"

namespace page_wipe {
namespace {

// Five strips, one per picture of the panel (42 a second on the Guition S3).
constexpr int32_t kStrips = 5;
constexpr uint32_t kStripUs = 23700;
// A turn that did not switch at once belongs to nothing any more.
constexpr uint32_t kTurnMs = 300;
constexpr uint32_t kPollUs = 6000;

int g_step = 0;
uint32_t g_step_ms = 0;
bool g_released = false;
bool g_touched_again = false;

void poll() {
  BoardHAL::TouchPoint point;
  if (!BoardHAL::getTouch(&point)) g_released = true;
  else if (g_released) g_touched_again = true;
}

// The rest of a strip's time; a finger that is back wants the page at once.
void wait(uint32_t us) {
  const uint32_t started = micros();
  while (!g_touched_again && micros() - started < us) {
    const uint32_t left = us - (micros() - started);
    delayMicroseconds(left < kPollUs ? left : kPollUs);
    poll();
  }
}

}  // namespace

bool take_release() {
  const bool released = g_released;
  g_released = false;
  return released;
}

void turn(int step) {
  g_step = step;
  g_step_ms = millis();
}

bool draw(lv_display_t* display) {
  const int step = g_step;
  g_step = 0;
  if (!display || step == 0 || millis() - g_step_ms > kTurnMs || page_preview::is_open()) return false;
  // Layouts first: what they move is part of the whole screen that follows.
  lv_obj_update_layout(lv_screen_active());
  lv_obj_update_layout(lv_layer_top());
  lv_inv_area(display, nullptr);

  const int32_t w = lv_display_get_horizontal_resolution(display);
  const int32_t h = lv_display_get_vertical_resolution(display);
  const uint32_t started = micros();
  uint32_t drawn_us = 0;
  uint32_t longest_us = 0;
  g_released = g_touched_again = false;
  for (int32_t i = 0; i < kStrips; ++i) {
    // The next page comes from the right.
    const int32_t k = step > 0 ? kStrips - 1 - i : i;
    const lv_area_t strip = {w * k / kStrips, 0, w * (k + 1) / kStrips - 1, h - 1};
    const uint32_t strip_started = micros();
    lv_inv_area(display, &strip);
    lv_refr_now(display);
    const uint32_t took = micros() - strip_started;
    drawn_us += took;
    if (took > longest_us) longest_us = took;
    if (i + 1 < kStrips) {
      poll();
      if (took < kStripUs) wait(kStripUs - took);
    }
  }
  Serial.printf("[Wipe] %s: %ld strips in %lu ms, drawing %lu ms, longest %lu us\n", step > 0 ? "next" : "back",
                static_cast<long>(kStrips), static_cast<unsigned long>((micros() - started) / 1000),
                static_cast<unsigned long>(drawn_us / 1000), static_cast<unsigned long>(longest_us));
  return true;
}

}  // namespace page_wipe

#endif  // DEVICE_PAGE_WIPE
