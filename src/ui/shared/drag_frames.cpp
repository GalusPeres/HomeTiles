#include "src/ui/shared/drag_frames.h"

#include <Arduino.h>
#include <lvgl_private.h>

#include "src/core/display/frame_pace.h"
#include "src/core/display/panel_clock.h"
#include "src/core/hardware/touch_sample.h"
#include "src/ui/shared/drag_point.h"

namespace drag_frames {
namespace {

constexpr uint32_t kSampleUs = 60000;
constexpr int32_t kSamePlace = 40;
// A drag's frame and the loop around it take up to this long.
constexpr uint32_t kFrameUs = 8000;
// No frame is planned further ahead.
constexpr uint32_t kPlannedUs = 60000;

lv_display_t* g_display = nullptr;
DragPoint g_point;
bool g_down = false;
bool g_control = false;   // the finger is on a control that is dragged
bool g_noted = false;     // the driver notes the chip's own points (touch_sample.h)
uint32_t g_sample_us = 0;
int32_t g_last_x = 0, g_last_y = 0;
uint32_t g_frame_us = 0;  // the next frame's planned start
bool g_planned = false;
uint32_t g_usual_ms = 0;  // the refresh timer's period without a finger

void on_press(lv_event_t*) { g_control = g_down; }

// A frame begins: the next one is planned so that it is written as the panel
// ends a picture.
void on_frame(lv_event_t*) {
  if (!g_control || !g_display) return;
  lv_timer_t* timer = lv_display_get_refr_timer(g_display);
  uint32_t since_us = 0, period_us = 0;
  if (!timer || !panel_clock::read(since_us, period_us)) return;
  const uint32_t now_us = micros();
  frame_pace::g_active = true;
  frame_pace::g_lead.started(now_us);
  if (!g_usual_ms) g_usual_ms = timer->period;
  const uint32_t wait_us = frame_pace::until_start_us(since_us, period_us, frame_pace::g_lead.us(), kFrameUs);
  g_frame_us = now_us + wait_us;
  g_planned = true;
  lv_timer_set_period(timer, wait_us / 1000);
}

}  // namespace

void init(lv_display_t* display) {
  if (!display) return;
  g_display = display;
  lv_display_add_event_cb(display, on_frame, LV_EVENT_REFR_START, nullptr);
}

void attach(lv_obj_t* control) {
  if (!control) return;
  lv_obj_add_event_cb(control, on_press, static_cast<lv_event_code_t>(LV_EVENT_PRESSED | LV_EVENT_PREPROCESS), nullptr);
}

bool touched(int32_t& x, int32_t& y) {
  const uint32_t now_us = micros();
  touch_sample::Sample sample;
  const bool noted = touch_sample::recent(sample, now_us, kSampleUs);
  if (!g_down) {
    g_down = true;
    g_control = false;
    g_planned = false;
    // An upright layout turns only LVGL's point.
    g_noted = noted && LV_ABS(sample.x - x) <= kSamePlace && LV_ABS(sample.y - y) <= kSamePlace;
    g_sample_us = sample.us;
    if (g_noted) g_point.begin(sample.x, sample.y, sample.us, sample.direct, !sample.direct);
    else g_point.begin(x, y, now_us, false, false);
  } else {
    g_point.still_down();
    if (g_noted && noted && sample.us != g_sample_us) {
      g_sample_us = sample.us;
      g_point.add(sample.x, sample.y, sample.us);
    } else if (!g_noted && (x != g_last_x || y != g_last_y)) {
      g_point.add(x, y, now_us);
    }
  }
  g_last_x = x;
  g_last_y = y;
  if (!g_control) return false;
  // Its place when the next frame starts, not now: a reading comes up to 8 ms
  // before it, each time another while.
  const bool ahead = g_planned && g_frame_us - now_us <= kPlannedUs;
  const DragPoint::Place place = g_point.at(ahead ? g_frame_us : now_us, now_us);
  x = place.x;
  y = place.y;
  return true;
}

void released() {
  if (!g_down) return;
  g_down = false;
  g_control = false;
  g_planned = false;
  if (!g_usual_ms) return;
  if (lv_timer_t* timer = g_display ? lv_display_get_refr_timer(g_display) : nullptr) lv_timer_set_period(timer, g_usual_ms);
  g_usual_ms = 0;
  frame_pace::g_active = false;
  frame_pace::g_lead.stop();
}

}  // namespace drag_frames
