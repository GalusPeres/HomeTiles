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
// While LVGL draws nothing, or where a panel does not tell its pictures.
constexpr uint32_t kUsualPictureUs = 16000;
// The finger is read this often while it drags, on every device: twice as
// often as usual, so a new place of the chip is seen soon after it came.
constexpr uint32_t kReadMs = 4;
constexpr int32_t kDueUs = 4500;  // the control gets its place with the last reading before a frame

lv_display_t* g_display = nullptr;
DragFollower g_follower;
uint32_t g_next_us = 0;   // the start of the next picture's frame
uint32_t g_placed_us = 0; // the last one the control got its place for
bool g_down = false;
bool g_control = false;   // the finger is on a control that is dragged
bool g_list = false;      // the finger scrolls a list the panel moves
uint32_t g_list_frame_us = 0;  // its next frame's picture, until it was read
DragFollower::Place g_raw;     // the finger as LVGL would see it
DragFollower::Place g_apart;   // from the place that follows it to there, as the list took over
bool g_noted = false;     // the driver notes the chip's own points (touch_sample.h)
DragFollower::Place g_place;
uint32_t g_sample_us = 0;
uint32_t g_usual_ms = 0;  // the refresh timer's period without a finger
lv_timer_t* g_reading = nullptr;  // LVGL's touch timer, and its usual period
uint32_t g_reading_ms = 0;
uint32_t g_seen_us = 0;   // the last reading that saw the finger
// A driver may say "no finger" where its chip has only nothing new, and that
// for longer than one reading, however often it is asked. No chip here takes
// longer than 20 ms for its next report; the reading before and the one after
// may be a drawn frame apart from it.
constexpr uint32_t kLiftedUs = 40000;

#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
// Measurement, test builds only: one line for a drag, once it ends.
struct Drag {
  uint32_t since_us, frame_us, frames, apart, drawn, drawn_us, longest_us, readings, places;
  int32_t x, y;
  // The follower's pictures, those the loop came too late for, and how often
  // the control turned round.
  uint32_t pictures, late, turns;
  int32_t way_x, way_y;
} g_drag;

void note_frame(uint32_t now_us, uint32_t period_us) {
  if (g_drag.frames++) g_drag.apart += (now_us - g_drag.frame_us + period_us / 2) / period_us > 1;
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
  Serial.printf("[Drag] %lu ms: %lu pictures, %lu late, turned %lu times; %lu frames, %lu not in the next picture, drawing avg %lu max %lu us, %lu readings, %lu new places\n",
                static_cast<unsigned long>(ms), static_cast<unsigned long>(g_drag.pictures), static_cast<unsigned long>(g_drag.late),
                static_cast<unsigned long>(g_drag.turns), static_cast<unsigned long>(g_drag.frames), static_cast<unsigned long>(g_drag.apart),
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
  if (!g_control || g_reading) return;
  lv_indev_t* input = lv_indev_active();
  g_reading = input ? lv_indev_get_read_timer(input) : nullptr;
  if (!g_reading) return;
  g_reading_ms = g_reading->period;
  if (g_reading_ms > kReadMs) lv_timer_set_period(g_reading, kReadMs);
}

// The control's place for the picture that is drawn next: one for each, also
// while it goes so slowly that not every picture needs one. LVGL draws only
// what changed, and without a clock of its own a slow control lost its step.
void step(uint32_t now_us) {
  const int32_t left_us = static_cast<int32_t>(g_next_us - now_us);
  if (left_us > kDueUs) return;
  uint32_t since_us = 0, period_us = 0;
  if (!panel_clock::read(since_us, period_us)) period_us = kUsualPictureUs;
  g_placed_us = left_us > 0 ? g_next_us : now_us;
  const DragFollower::Place place = g_follower.follow(g_placed_us, period_us);
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  ++g_drag.pictures;
  if (left_us < -4000) ++g_drag.late;
  const int32_t way_x = place.x - g_place.x, way_y = place.y - g_place.y;
  if (way_x * g_drag.way_x < 0 || way_y * g_drag.way_y < 0) ++g_drag.turns;
  if (way_x) g_drag.way_x = way_x;
  if (way_y) g_drag.way_y = way_y;
#endif
  g_place = place;
  g_next_us = (left_us > -static_cast<int32_t>(period_us) ? g_next_us : now_us) + period_us;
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
  g_next_us = now_us + wait_us;
  // A frame that began early, after pictures without a change: the control has
  // its place for that picture already.
  if (static_cast<int32_t>(g_next_us - g_placed_us) < static_cast<int32_t>(period_us / 2)) g_next_us += period_us;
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

bool touched(int32_t& x, int32_t& y) {
  const uint32_t now_us = micros();
  // The chip's own places where the driver notes them, else LVGL's.
  touch_sample::Sample sample;
  const bool noted = touch_sample::recent(sample, now_us, kSampleUs);
  g_seen_us = now_us;
  if (!g_down) {
    g_down = true;
    g_control = g_list = false;
    // An upright layout turns only LVGL's point.
    g_noted = noted && LV_ABS(sample.x - x) <= kSamePlace && LV_ABS(sample.y - y) <= kSamePlace;
    g_place = {x, y};
    g_next_us = now_us;
    g_placed_us = now_us - kUsualPictureUs;
    if (!g_noted) sample = {x, y, now_us};
    g_follower.begin(sample.x, sample.y, sample.us);
    g_sample_us = sample.us;
  } else {
    if (!g_noted) sample = {x, y, now_us};
    if (sample.us != g_sample_us) {
      g_sample_us = sample.us;
      g_follower.read(sample.x, sample.y, sample.us);
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
      ++g_drag.readings;
      if (sample.x != g_drag.x || sample.y != g_drag.y) ++g_drag.places;
      g_drag.x = sample.x;
      g_drag.y = sample.y;
#endif
    }
  }
  g_raw = {x, y};
  if (g_list) {
    if (g_list_frame_us) g_place = g_follower.follow(now_us, g_list_frame_us);
    g_list_frame_us = 0;
    x = g_place.x + g_apart.x;
    y = g_place.y + g_apart.y;
    return true;
  }
  if (!g_control) {
    // It goes along all the time: a list may take over in the middle.
    if (now_us - g_placed_us >= kUsualPictureUs) {
      g_placed_us = now_us;
      g_place = g_follower.follow(now_us, kUsualPictureUs);
    }
    return false;
  }
  step(now_us);
  x = g_place.x;
  y = g_place.y;
  return true;
}

void list_begins() {
  if (!g_down || g_control || g_list) return;
  // From where LVGL has the finger, so the list does not jump.
  g_list = true;
  g_list_frame_us = 0;
  g_apart = {g_raw.x - g_place.x, g_raw.y - g_place.y};
}

void list_frame(uint32_t period_us) { g_list_frame_us = period_us; }

bool may_be_down() {
  return g_control && micros() - g_seen_us < kLiftedUs;
}

void released() {
  if (!g_down) return;
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  if (g_control) report_drag();
#endif
  g_down = false;
  g_control = g_list = false;
  if (g_reading) lv_timer_set_period(g_reading, g_reading_ms);
  g_reading = nullptr;
  if (!g_usual_ms) return;
  if (lv_timer_t* timer = g_display ? lv_display_get_refr_timer(g_display) : nullptr) lv_timer_set_period(timer, g_usual_ms);
  g_usual_ms = 0;
  frame_pace::g_active = false;
  frame_pace::g_lead.stop();
}

}  // namespace drag_frames
