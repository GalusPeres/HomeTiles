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
// How often a chip with its own times is asked for a dragged control's finger
// (DragPoint::read): every pass of the loop.
constexpr uint32_t kReadMs = 2;
// The control gets its new place this short before the frame, not with every
// reading: one place, one step of its handlers and one area per frame.
constexpr uint32_t kDueUs = 2500;

lv_display_t* g_display = nullptr;
DragPoint g_point;
bool g_down = false;
bool g_control = false;   // the finger is on a control that is dragged
bool g_noted = false;     // the driver notes the chip's own points (touch_sample.h)
bool g_direct = false;    // and they are the finger's own, with the chip's time
DragPoint::Place g_place;
lv_timer_t* g_reading = nullptr;  // LVGL's touch timer while it reads more often
uint32_t g_reading_ms = 0;
uint32_t g_sample_us = 0;
int32_t g_last_x = 0, g_last_y = 0;
uint32_t g_frame_us = 0;  // the next frame's planned start
bool g_planned = false;
uint32_t g_usual_ms = 0;  // the refresh timer's period without a finger

#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
// Measurement, test builds only: one line for a drag, once it ends.
struct Drag {
  uint32_t since_us, frame_us, frames, late, drawn, drawn_us, longest_us, readings, places;
  int32_t x, y;
} g_drag;

void note_frame(uint32_t now_us, uint32_t period_us) {
  if (g_drag.frames++) g_drag.late += (now_us - g_drag.frame_us + period_us / 2) / period_us > 1;
  g_drag.frame_us = now_us;
}
void on_drawn(lv_event_t*) {
  if (!g_control || !g_drag.frames || g_drag.drawn == g_drag.frames) return;
  const uint32_t took_us = micros() - g_drag.frame_us;
  g_drag.drawn = g_drag.frames;
  g_drag.drawn_us += took_us;
  if (took_us > g_drag.longest_us) g_drag.longest_us = took_us;
}
void report_drag() {
  const uint32_t ms = (micros() - g_drag.since_us) / 1000;
  if (g_drag.frames < 10 || ms == 0) return;
  Serial.printf("[Drag] %lu ms: %lu frames, %lu later than the next picture, drawing avg %lu max %lu us, %lu readings, %lu new places\n",
                static_cast<unsigned long>(ms), static_cast<unsigned long>(g_drag.frames), static_cast<unsigned long>(g_drag.late),
                static_cast<unsigned long>(g_drag.drawn_us / g_drag.frames), static_cast<unsigned long>(g_drag.longest_us),
                static_cast<unsigned long>(g_drag.readings), static_cast<unsigned long>(g_drag.places));
}
#endif

void on_press(lv_event_t*) {
  g_control = g_down;
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  g_drag = {};
  g_drag.since_us = micros();
#endif
  if (!g_control || !g_noted || g_direct || g_reading) return;
  lv_indev_t* input = lv_indev_active();
  g_reading = input ? lv_indev_get_read_timer(input) : nullptr;
  if (!g_reading) return;
  g_reading_ms = g_reading->period;
  lv_timer_set_period(g_reading, kReadMs);
}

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
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  note_frame(now_us, period_us);
#endif
}

}  // namespace

void init(lv_display_t* display) {
  if (!display) return;
  g_display = display;
  lv_display_add_event_cb(display, on_frame, LV_EVENT_REFR_START, nullptr);
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  lv_display_add_event_cb(display, on_drawn, LV_EVENT_REFR_READY, nullptr);
#endif
}

void attach(lv_obj_t* control) {
  if (!control) return;
  lv_obj_add_event_cb(control, on_press, static_cast<lv_event_code_t>(LV_EVENT_PRESSED | LV_EVENT_PREPROCESS), nullptr);
}

bool active() { return g_control; }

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
    g_direct = g_noted && sample.direct;
    g_sample_us = sample.us;
    g_place = {x, y};
    if (g_noted) g_point.begin(sample.x, sample.y, sample.us, g_direct);
    else g_point.begin(x, y, now_us, false);
  } else {
    if (g_noted && noted && sample.us != g_sample_us) {
      g_sample_us = sample.us;
      if (g_direct) g_point.add(sample.x, sample.y, sample.us);
      else g_point.read(sample.x, sample.y, sample.us);
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
      ++g_drag.readings;
      if (sample.x != g_drag.x || sample.y != g_drag.y) ++g_drag.places;
      g_drag.x = sample.x;
      g_drag.y = sample.y;
#endif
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
  if (!ahead || !g_reading || g_frame_us - now_us <= kDueUs) g_place = g_point.at(ahead ? g_frame_us : now_us, now_us);
  x = g_place.x;
  y = g_place.y;
  return true;
}

void released() {
  if (!g_down) return;
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  if (g_control) report_drag();
#endif
  g_down = false;
  g_control = false;
  g_planned = false;
  if (g_reading) lv_timer_set_period(g_reading, g_reading_ms);
  g_reading = nullptr;
  if (!g_usual_ms) return;
  if (lv_timer_t* timer = g_display ? lv_display_get_refr_timer(g_display) : nullptr) lv_timer_set_period(timer, g_usual_ms);
  g_usual_ms = 0;
  frame_pace::g_active = false;
  frame_pace::g_lead.stop();
}

}  // namespace drag_frames
