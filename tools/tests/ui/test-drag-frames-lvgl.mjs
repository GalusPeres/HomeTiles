// A dragged control moves evenly (user 2026-12-23: the graph's cursor is
// smooth now, the sliders are not): real LVGL, its own timers and an own
// panel. While a finger is on a control, one frame falls into every picture
// of the panel, at the same place in it, and the control gets the finger's
// place at that time although the chip's points come in between and tremble.
// Everything else keeps LVGL's points and its refresh period.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: dragged frames need the LVGL 9.6 host build');
  process.exit(0);
}
const out = path.join(root, 'build/tests/drag-frames-lvgl');
fs.mkdirSync(out, {recursive: true});
fs.writeFileSync(path.join(out, 'Arduino.h'), `#pragma once
#include <cstdint>
#include <cstdio>
#define pdMS_TO_TICKS(ms) (ms)
extern uint32_t g_now_us;
inline uint32_t micros() { return g_now_us; }
inline uint32_t millis() { return g_now_us / 1000; }
inline void vTaskDelay(int ms) { g_now_us += static_cast<uint32_t>(ms) * 1000; }
inline void delayMicroseconds(uint32_t us) { g_now_us += us; }
`);
fs.writeFileSync(path.join(out, 'esp_attr.h'), '#pragma once\n#define IRAM_ATTR\n');
fs.writeFileSync(path.join(out, 'esp_timer.h'), '#pragma once\n#include <Arduino.h>\ninline int64_t esp_timer_get_time() { return g_now_us; }\n');
const cpp = String.raw`
#undef NDEBUG
#include <lvgl.h>
#include <lvgl_private.h>
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>
#include "src/core/display/panel_clock.h"
#include "src/core/hardware/touch_sample.h"
#include "src/ui/shared/drag_frames.h"
#include "src/ui/shared/slider_follow.h"

uint32_t g_now_us = 5000000;
uint32_t kPeriod = 23655;
// A chip that looks for the finger 50 times a second, trembles by some pixels and
// is noted with the time of the reading (Guition V2), and what else a frame draws.
bool own_clock = false; uint32_t else_us = 0; double next_else = 0, chip_us = 20000;
constexpr uint32_t kUsual = 17;
struct Finger { bool down = false; double x = 0, speed = 0; int32_t seen_x = 0; } finger;
bool notes = true, direct = true;
int32_t stray = 0;
int misses = 0;  // the reading that answers wrongly: no finger
uint32_t blind_until = 0;  // and for how long a driver says so
std::mt19937 dice(std::getenv("SEED") ? std::atoi(std::getenv("SEED")) : 7);
double unit() { return std::uniform_real_distribution<double>(0, 1)(dice); }
struct Frame { uint32_t us; int32_t place; double finger; };
std::vector<Frame> frames;
std::vector<int32_t> given;  // LVGL's points
lv_obj_t* slider; lv_obj_t* plain;
// What the panel shows, picture by picture, and whether the module is at work.
int32_t drawn = 0; std::vector<int32_t> pictures; bool paced = true;
uint32_t moved_us = 5000000;
double next_end = 0, next_point = 0, next_tick = 0;
lv_display_t* display;

// The panel reads the slider's rows (100 to 119) this long after a picture's end.
double kRows = (38 + 110) * double(kPeriod) / 518;
double next_look = 0;
void look() { while (next_look <= g_now_us) { pictures.push_back(drawn); next_look += kPeriod; } }

// One pass of the loop: a millisecond or three.
void pass() {
  const double took = 1000 + 2000 * unit();
  g_now_us += static_cast<uint32_t>(took);
  while (next_end <= g_now_us) { rgb_readout::noteFrameEnd(static_cast<uint32_t>(next_end)); next_end += kPeriod; }
  look();
  // Drawing takes time too, and the finger goes on meanwhile.
  finger.x += finger.speed * (g_now_us - moved_us) / 1e6;
  moved_us = g_now_us;
  if (finger.down && next_point <= g_now_us) {
    // The chip reports the place of a moment ago, trembling.
    const double ago = (g_now_us - next_point) / 1e6;
    finger.seen_x = static_cast<int32_t>(std::lround(finger.x - finger.speed * ago + (own_clock ? 4.0 * (unit() + unit() - 1) : 1.6 * unit() - 0.8))) + stray;
    if (notes && !own_clock) touch_sample::note(finger.seen_x, 110, static_cast<uint32_t>(next_point), direct);
    next_point += own_clock ? chip_us : 9400;
  }
  while (next_tick <= g_now_us) { lv_tick_inc(1); next_tick += 1000; }
  lv_timer_handler();
}
void passes(uint32_t ms) { const uint32_t until = g_now_us + ms * 1000; while (static_cast<int32_t>(until - g_now_us) > 0) pass(); }
void press(double x) { finger = {true, x, 0, static_cast<int32_t>(x)}; next_point = g_now_us; stray = 0; pass(); passes(20); }
// The control lets go once no chip could still have a report for it.
void lift() { finger.down = false; finger.speed = 0; passes(60); }
int32_t period_ms() { return static_cast<int32_t>(lv_display_get_refr_timer(display)->period); }

// How far the steps from picture to picture are from an even one.
double uneven(double step) {
  double sum = 0;
  for (size_t i = 1; i < pictures.size(); ++i) sum += std::pow(pictures[i] - pictures[i - 1] - step, 2) / (pictures.size() - 1);
  return std::sqrt(sum);
}

int main() {
  lv_init();
  static uint32_t pixels[800 * 480];
  display = lv_display_create(800, 480);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
  lv_display_set_buffers(display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t*, uint8_t*) {
    // Drawing took this long until the first write.
    g_now_us += 4200 + static_cast<uint32_t>(900 * unit());
    rgb_readout::beforeWrite(100, 40, 4000);
    g_now_us += 1000;
    look();
    drawn = lv_slider_get_value(slider);
    frames.push_back({g_now_us, lv_slider_get_value(slider), finger.x});
    if (else_us && next_else <= g_now_us) { g_now_us += else_us; next_else = g_now_us + 40000; }
    lv_display_flush_ready(d);
  });
  lv_timer_set_period(lv_display_get_refr_timer(display), kUsual);
  drag_frames::init(display);
  rgb_readout::setPanel({518, 38}, kPeriod);
  next_end = next_tick = g_now_us;
  next_look = next_end + kRows;
  auto* pointer = lv_indev_create();
  lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(pointer, [](lv_indev_t*, lv_indev_data_t* data) {  // DisplayManager::touch_cb
    if (!finger.down || --misses == 0 || static_cast<int32_t>(blind_until - g_now_us) > 0) {
      if (drag_frames::may_be_down()) { data->state = LV_INDEV_STATE_PRESSED; return; }
      drag_frames::released(); data->state = LV_INDEV_STATE_RELEASED; return;
    }
    int32_t x = finger.seen_x, y = 110;
    if (notes && own_clock) { g_now_us += 700; touch_sample::note(x, y, g_now_us - 350, false); }
    if (paced) drag_frames::touched(x, y);
    given.push_back(x);
    data->point = {x, y}; data->state = LV_INDEV_STATE_PRESSED;
  });
  lv_timer_set_period(lv_indev_get_read_timer(pointer), 8);
  // A slider with a step for every pixel, its value the knob's way.
  slider = lv_slider_create(lv_screen_active());
  lv_obj_remove_style_all(slider);
  lv_obj_set_pos(slider, 50, 100); lv_obj_set_size(slider, 700, 20);
  lv_slider_set_range(slider, 0, 700);
  slider_follow::attach(slider);
  plain = lv_obj_create(lv_screen_active());
  lv_obj_set_pos(plain, 50, 200); lv_obj_set_size(plain, 100, 50);
  passes(200);

  for (const bool noted : {true, false}) for (const double speed : {150.0, 420.0}) {
    notes = noted; direct = true;
    lv_slider_set_value(slider, 20, LV_ANIM_OFF); passes(60);
    // As it was: LVGL's own refresh and its points as they come.
    paced = false;
    press(70); finger.speed = speed; passes(180); pictures.clear(); passes(900);
    const double before_off = uneven(speed * kPeriod / 1e6);
    lift(); paced = true;
    lv_slider_set_value(slider, 20, LV_ANIM_OFF); passes(60);
    press(70); finger.speed = speed; passes(180);
    frames.clear(); pictures.clear();
    passes(900);
    assert(frames.size() >= 37 && frames.size() <= 39 && "One frame in every picture of the panel");
    const double step = speed * kPeriod / 1e6;
    double behind = 0; for (size_t i = 1; i < frames.size(); ++i) behind += (frames[i].finger - 50 - frames[i].place) / (frames.size() - 1);
    const double off = uneven(step);
    std::printf("%s points, %3.0f px/s: a step of %4.1f px is off by %.1f on average, %.1f before; %.0f px behind the finger\n", noted ? "the chip's" : "LVGL's    ", speed, step, off, before_off, behind);
    std::fflush(stdout);
    if (!std::getenv("LOOK")) assert(behind < speed * 0.045 + 2 && "Not behind the finger");
    if (!std::getenv("LOOK")) assert(off <= 1.5 + step * 0.12 && off < before_off * (speed > 300 ? 0.5 : 0.8) && "It moves evenly");
    assert(frame_pace::g_active);
    assert(lv_indev_get_read_timer(pointer)->period == 4 && "The finger is read more often on every device");
    // One reading that does not see the finger ends no drag.
    const int32_t with_finger = lv_slider_get_value(slider);
    misses = 1; passes(30); assert(misses < 0 && lv_slider_is_dragged(slider) && lv_slider_get_value(slider) > with_finger);
    // The finger rests: nothing trembles, the knob is where the finger is.
    finger.speed = 0; passes(200);
    const int32_t rests = lv_slider_get_value(slider);
    assert(std::abs(rests - (finger.x - 50)) <= 2);
    for (int i = 0; i < 40; ++i) { pass(); assert(std::abs(lv_slider_get_value(slider) - rests) <= 1); }
    const int32_t before = lv_slider_get_value(slider);
    lift();
    assert(lv_slider_get_value(slider) == before && "Lifting the finger moves nothing");
    assert(period_ms() == static_cast<int32_t>(kUsual) && !frame_pace::g_active && lv_indev_get_read_timer(pointer)->period == 8 && "The usual refresh and reading are back");
  }
  // The GSL3680 moves its last point before a lift: that one is dropped.
  notes = true; direct = false;
  for (int32_t jump : {-20, 15}) {
    press(300); passes(150);
    const int32_t before = lv_slider_get_value(slider);
    stray = jump; next_point = g_now_us;
    // The reading that sees it is the last one with the finger.
    given.clear(); while (given.empty()) pass();
    while (given.size() < 1) pass();
    lift();
    assert(std::abs(lv_slider_get_value(slider) - before) <= 1 && "A last point that jumps does not count");
  }
  // The Guition V2: its chip has a new place every 20 ms, its panel a picture
  // every 14.6, and each reading comes at another time in between. b39 was 26
  // ms behind the finger and then 34 ahead (video); b40 took a slow finger for
  // a resting one between two places, went back with every fourth step and
  // trembled under a finger that lay still. Any chip's times have to do.
  int beyond = 0, cases = 0;
  own_clock = true; kPeriod = 14564; kRows = 0.4 * kPeriod;
  rgb_readout::setPanel({1280, 20}, kPeriod);
  passes(100); next_look = next_end + kRows;
  const auto turns = [&] { int n = 0, way = 0; for (size_t i = 1; i < pictures.size(); ++i) { const int step = pictures[i] - pictures[i - 1]; if (step * way < 0) ++n; if (step) way = step; } return n; };
  const auto moves = [&] { int n = 0; for (size_t i = 1; i < pictures.size(); ++i) n += pictures[i] != pictures[i - 1]; return n; };
  for (const double chip : {20000.0, 14000.0, 25000.0}) for (const uint32_t other : {0u, 3000u}) for (const double speed : {25.0, 60.0, 250.0, 700.0}) {
    else_us = other; chip_us = chip;
    lv_slider_set_value(slider, 20, LV_ANIM_OFF); passes(60);
    press(70); finger.speed = speed; passes(300); pictures.clear(); const uint32_t ms = speed > 300 ? 600 : 1800; passes(ms);
    const double step = speed * kPeriod / 1e6, off = uneven(step); const int back = turns();
    // The finger slows down within some 60 ms and lies still.
    for (int left = 5; left >= 0; --left) { finger.speed = speed * left / 6; if (left == 1) given.clear(); passes(10); }
    const double at = finger.x; passes(300);
    int32_t far = 0; for (const int32_t place : given) far = std::max<int32_t>(far, place - static_cast<int32_t>(at));
    pictures.clear(); given.clear(); passes(2000); const int trembles = moves();
    // Its place is where the finger is (the knob keeps how it was taken).
    double lies = 0; for (const int32_t place : given) lies += (place - at) / given.size();
    std::printf("own clock %2.0f ms, %3.0f px/s%s: a step of %4.1f px is off by %.2f, back %d times; stops %d px too far, then moves %d times in 2 s, %.1f px beside the finger\n", chip / 1000, speed, other ? ", more to draw" : "", step, off, back, far, trembles, lies);
    std::fflush(stdout);
    if (!std::getenv("LOOK")) {
      // The finger trembles by chance. Of 515 such drags with 24 other ones
      // (SEED) 1 to 2 of 100 were beyond the first limits, none beyond the second.
      ++cases;
      beyond += off > 0.95 + step * 0.2 || back > 3 || far > 4;
      assert(off <= 2.2 + step * 0.2 && "It moves evenly");
      assert(back <= 7 && "It hardly ever goes back under a finger that goes on");
      // Up to 15 pixels too far and back in the live demo (user 2026-12-26).
      assert(far <= 5 && "It stops with the finger");
      assert(trembles <= 16 && "and lies still");
    }
    assert(std::abs(lies) <= 1.2 && "It lies where the finger is");
    const int32_t rests = lv_slider_get_value(slider);
    // Its last place before a lift jumps: dropped however often it is read.
    stray = 14; next_point = g_now_us; pass(); next_point += 1e6; passes(8);
    lift(); stray = 0;
    if (std::abs(lv_slider_get_value(slider) - rests) > 2) std::printf("moved %d -> %d with a stray place\n", rests, lv_slider_get_value(slider)), std::fflush(stdout);
    assert(std::abs(lv_slider_get_value(slider) - rests) <= 2 && "A last place that jumps does not count");
    assert(lv_indev_get_read_timer(pointer)->period == 8 && period_ms() == static_cast<int32_t>(kUsual) && "The usual reading is back");
  }
  assert(beyond <= 3 && "Nearly every drag keeps the first limits"); (void)cases;
  own_clock = false; else_us = 0;
  // Nor does a driver end a drag that says "no finger" until its chip has the
  // next report: the Waveshare 4B's lost the slider again and again (b43), a
  // bad report of the V2's chip stands for 20 ms.
  for (const bool noted : {true, false}) {
    notes = noted; lv_slider_set_value(slider, 20, LV_ANIM_OFF); press(70); finger.speed = 200; passes(200);
    for (int i = 0; i < 6; ++i) {
      blind_until = g_now_us + 20000;
      for (int at = 0; at < 30; ++at) { passes(1); assert(lv_slider_is_dragged(slider) && "The slider keeps the finger"); }
    }
    lift(); assert(!lv_slider_is_dragged(slider) && "and lets go once it is up");
  }
  // What is not dragged keeps LVGL's points and period.
  direct = true;
  finger = {true, 80, 0, 80}; next_point = g_now_us + 1000000;
  notes = false;
  auto* read = pointer->read_cb; (void)read;
  lv_obj_remove_flag(slider, LV_OBJ_FLAG_CLICKABLE);
  given.clear(); passes(30);
  for (int32_t x = 80; x < 140; x += 7) { finger.seen_x = x; given.clear(); passes(20); assert(given.back() == x && "A tap or a list has LVGL's own point"); }
  assert(period_ms() == static_cast<int32_t>(kUsual) && !frame_pace::g_active);
  lift();
  // A control that goes away under the finger leaves nothing behind.
  lv_obj_add_flag(slider, LV_OBJ_FLAG_CLICKABLE); notes = true;
  press(300); finger.speed = 300; passes(100); assert(frame_pace::g_active);
  lv_obj_t* gone = slider; slider = lv_slider_create(lv_screen_active()); lv_obj_add_flag(slider, LV_OBJ_FLAG_HIDDEN); lv_obj_delete(gone);
  passes(100); lift();
  assert(period_ms() == static_cast<int32_t>(kUsual) && !frame_pace::g_active);
  std::puts("Dragged controls: in step with the panel, even, settled at rest, nothing left behind");
  lv_deinit();
}
`;
const source = path.join(out, 'test.cpp');
fs.writeFileSync(source, cpp);
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
let result = spawnSync(host.cxx, [...host.flags, '-DDEVICE_ESP32_S3_RGB_480', '-std=c++17', '-w', '-I', out, source,
  path.join(root, 'src/ui/shared/drag_frames.cpp'), host.archive, '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8', timeout: 45000});
assert.equal(result.status, 0, result.stdout + result.stderr);
process.stdout.write(result.stdout);
