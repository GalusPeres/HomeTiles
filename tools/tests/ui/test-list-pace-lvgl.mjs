// A list that goes with the finger moves in every picture of the panel, by even
// steps (src/ui/shared/list_glide.h): its frames keep the panel's time, each
// with the finger's place of that moment, and what glides on after a flick goes
// one step a picture. Real LVGL with its own timers, a loop that comes round
// when it likes, a chip that trembles and has its own times, and a panel that
// takes a new place at the end of a picture only.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: LVGL 9.6.0 or a compiler is missing');
  process.exit(0);
}
const out = path.join(root, 'build/tests/list-pace');
fs.mkdirSync(out, {recursive: true});
fs.writeFileSync(path.join(out, 'sdkconfig.h'), '#pragma once\n');
fs.writeFileSync(path.join(out, 'esp_attr.h'), '#pragma once\n#define IRAM_ATTR\n');
fs.writeFileSync(path.join(out, 'esp_timer.h'), '#pragma once\n#include <Arduino.h>\ninline int64_t esp_timer_get_time() { return g_now_us; }\n');
fs.writeFileSync(path.join(out, 'Arduino.h'), String.raw`#pragma once
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#define pdMS_TO_TICKS(ms) (ms)
extern uint32_t g_now_us;
inline uint32_t micros() { return g_now_us; }
inline uint32_t millis() { return g_now_us / 1000; }
inline void delay(uint32_t ms) { g_now_us += ms * 1000; }
inline void vTaskDelay(int ms) { delay(ms); }
inline void delayMicroseconds(uint32_t us) { g_now_us += us; }
struct SerialStub { void printf(const char* f, ...) { va_list a; va_start(a, f); vfprintf(stderr, f, a); va_end(a); } void println(const char*) {} };
inline SerialStub Serial;
`);
fs.writeFileSync(path.join(out, 'test.cpp'), String.raw`
#include <lvgl.h>
#include <lvgl_private.h>
#include <cmath>
#include <cstring>
#include <random>
#include <vector>
#include "src/core/display/area_hook.h"
#include "src/core/display/panel_clock.h"
#include "src/core/hardware/touch_sample.h"
#include "src/devices/common/display_slide.h"
#include "src/ui/shared/drag_frames.h"
#include "src/ui/shared/list_glide.h"
uint32_t g_now_us = 5000000;
// Guition V2 and Guition S3: a picture, what a frame costs without a pixel, a
// thousand pixels, and how long before a picture its list is made.
struct Board { const char* name; double period; uint32_t frame_us; double kpx_us; uint32_t early_us; } g_board;
std::mt19937 dice(11);
double unit() { return std::uniform_real_distribution<double>(0, 1)(dice); }
constexpr int W = 480, H = 480;
bool g_on = false;
int32_t g_top = 0; uint32_t g_top_us = 0; bool g_new = false;
std::vector<int32_t> g_pictures;    // the place each picture shows
int32_t g_glass = 0;
double g_end = 0, g_point = 0, g_tick = 0;
struct { bool down = false; double y = 0, speed = 0; } finger;
uint32_t g_moved_us = 0;
void pictures() {
  while (g_end <= g_now_us) {
    if (g_new && g_end - g_top_us >= g_board.early_us) { g_glass = g_top; g_new = false; }
    if (g_on) g_pictures.push_back(g_glass);
    rgb_readout::noteFrameEnd(uint32_t(g_end));
    g_end += g_board.period;
  }
}
void pass() {
  // The loop's other work; every 20 ms some more of it (scroll_loop_pacing.h).
  static uint32_t services_us = 0;
  g_now_us += 300 + uint32_t(500 * unit());
  if (g_now_us - services_us > 20000) { g_now_us += 1500 + uint32_t(1500 * unit()); services_us = g_now_us; }
  finger.y += finger.speed * (g_now_us - g_moved_us) / 1e6;
  g_moved_us = g_now_us;
  while (finger.down && g_point <= g_now_us) {
    const double ago = (g_now_us - g_point) / 1e6;
    touch_sample::note(240, int32_t(std::lround(finger.y - finger.speed * ago + 1.6 * unit() - 0.8)), uint32_t(g_point), true);
    g_point += 10300;
  }
  while (g_tick <= g_now_us) { lv_tick_inc(1); g_tick += 1000; }
  pictures();
  lv_timer_handler();
  pictures();
}
void passes(uint32_t ms) { for (const uint32_t until = g_now_us + ms * 1000; int32_t(until - g_now_us) > 0;) pass(); }
struct Steps { double mean = 0, uneven = 0; int still = 0, back = 0, count = 0; };
Steps steps(size_t from, size_t to, int way) {
  Steps s;
  for (size_t i = from + 1; i < to; ++i) { const int by = (g_pictures[i] - g_pictures[i - 1]) * way; s.mean += by; ++s.count; s.still += by == 0; s.back += by < 0; }
  s.mean /= s.count;
  for (size_t i = from + 1; i < to; ++i) s.uneven += std::pow((g_pictures[i] - g_pictures[i - 1]) * way - s.mean, 2) / s.count;
  s.uneven = std::sqrt(s.uneven);
  return s;
}
int main() {
  lv_init();
  lv_display_t* display = lv_display_create(W, H);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  static uint8_t band[W * 40 * 2 + 64] __attribute__((aligned(64)));
  lv_display_set_buffers(display, band, nullptr, W * 40 * 2, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t* a, uint8_t* px) {
    g_now_us += uint32_t(g_board.kpx_us * lv_area_get_size(a) / 1000);
    list_glide::flush(*a, px, lv_display_flush_is_last(d));
    lv_display_flush_ready(d);
  });
  lv_display_add_event_cb(display, [](lv_event_t* e) { area_hook::marking(lv_event_get_param(e)); }, LV_EVENT_INVALIDATE_AREA, nullptr);
  lv_display_add_event_cb(display, [](lv_event_t*) { g_now_us += g_board.frame_us + uint32_t(600 * unit()); }, LV_EVENT_RENDER_START, nullptr);
  lv_indev_t* input = lv_indev_create();
  lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(input, [](lv_indev_t*, lv_indev_data_t* data) {
    static int32_t last_x = 0, last_y = 0;
    data->state = finger.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
    touch_sample::Sample sample;
    if (finger.down) {
      if (touch_sample::recent(sample, g_now_us, 60000)) { last_x = sample.x; last_y = sample.y; }
      drag_frames::touched(last_x, last_y);
    } else drag_frames::released();
    data->point = {last_x, last_y};
  });
  lv_timer_set_period(lv_indev_get_read_timer(input), 8);
  list_glide::init(display, input);
  drag_frames::init(display);
  lv_obj_t* screen = lv_screen_active();
  lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
  lv_obj_t* list = lv_obj_create(screen);
  lv_obj_remove_style_all(list);
  lv_obj_set_pos(list, 0, 72);
  lv_obj_set_size(list, W, H - 72);
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
  for (int i = 0; i < 60; ++i) {
    lv_obj_t* row = lv_obj_create(list);
    lv_obj_remove_style_all(row);
    lv_obj_remove_flag(row, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_pos(row, 8, i * 100);
    lv_obj_set_size(row, W - 16, 90);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(0x204060 + i * 7), 0);
  }
  static display_slide::Engine engine;
  engine.ready = [](PageWay) { return !g_on; };
  engine.begin = [](PageWay, int32_t, int32_t, uint16_t, uint16_t) {
    display_slide::ListRing ring;
    ring.window = *display_slide::list_window();
    ring.rows = ring.window.h * 3 / 2;
    ring.write = [](int32_t, int32_t, int32_t, int32_t, const uint16_t*) { return true; };
    ring.show = [](int32_t top) { g_top = top; g_top_us = g_now_us; g_new = true; };
    ring.taken = [] { return !g_new; };
    ring.early_us = [] { return g_board.early_us; };
    display_slide::hold(ring);
    g_on = true; g_glass = 0; g_top = 0;
    return true;
  };
  engine.end = [](bool) { g_on = false; };
  engine.active = [] { return g_on; };
  engine.lists = true;
  display_slide::use(engine);
  list_glide::allow(true);
  const Board boards[] = {{"V2", 14564, 2200, 18, 300}, {"S3", 23655, 3500, 42, 6500}};
  std::printf("{");
  for (const Board& board : boards) {
    g_board = board;
    rgb_readout::setPanel({518, 38}, uint32_t(board.period));
    g_end = g_now_us + board.period;
    g_tick = g_point = g_now_us;
    g_moved_us = g_now_us;
    rgb_readout::noteFrameEnd(g_now_us);
    lv_obj_scroll_to_y(list, 1500, LV_ANIM_OFF);
    passes(200);
    for (int speed : {90, 300, 900}) {
      g_pictures.clear();
      finger = {true, 440, 0};
      g_point = g_now_us;
      passes(60);
      finger.speed = -speed;
      const uint32_t ms = speed == 900 ? 380 : 800;
      passes(ms);
      const size_t moving = g_pictures.size();
      const int32_t gone = int32_t(440 - finger.y), at = g_pictures.empty() ? 0 : g_pictures.back();
      finger.down = false; finger.speed = 0;
      passes(1600);
      // Without the first tenth of a second, in which it takes up the speed.
      const size_t start = moving > 60 ? moving - 45 : moving / 2;
      const Steps s = steps(start, moving, 1);
      const size_t end = std::min(g_pictures.size(), moving + size_t(450000 / board.period));
      const Steps after = steps(moving, end, 1);
      std::printf("%s\"%s %d\":{\"pictures\":%zu,\"mean\":%.2f,\"want\":%.2f,\"uneven\":%.2f,\"still\":%d,\"back\":%d,\"count\":%d,\"behind\":%d,\"glides\":%d,\"after_still\":%d,\"after_back\":%d,\"active\":%d}",
                  &board == boards && speed == 90 ? "" : ",", board.name, speed, moving, s.mean, speed * board.period / 1e6, s.uneven, s.still, s.back, s.count, gone - at,
                  g_pictures.empty() ? 0 : g_pictures.back() - at, after.still, after.back, list_glide::active());
      lv_obj_scroll_to_y(list, 1500, LV_ANIM_OFF);
      passes(200);
    }
  }
  std::printf("}\n");
  return 0;
}
`);
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
let result = spawnSync(host.cxx, ['-DDEVICE_ESP32_S3_RGB_480', '-I', out, ...host.flags, '-std=c++17', '-O1', '-w', '-DHOMETILES_TEST_BETA=1', path.join(out, 'test.cpp'),
  ...['src/ui/shared/list_glide.cpp', 'src/ui/shared/drag_frames.cpp', 'src/core/display/display_flush_gate.cpp'].map(f => path.join(root, f)),
  host.archive, '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8', timeout: 60000});
if (process.env.SHOW) console.log(result.stderr, result.stdout);
assert.equal(result.status, 0, result.stdout + result.stderr);
const all = JSON.parse(result.stdout);
for (const [name, run] of Object.entries(all)) {
  const shown = `${name}: ${JSON.stringify(run)}`;
  assert.ok(run.pictures > 10, `the panel moves it ${shown}`);
  assert.equal(run.back, 0, `never back while the finger goes on ${shown}`);
  assert.ok(Math.abs(run.mean - run.want) < Math.max(0.4, run.want * 0.12), `as fast as the finger ${shown}`);
  // A new place in every picture the finger is quick enough for.
  if (run.want > 3) assert.ok(run.still <= run.count * 0.05, `no picture twice ${shown}`);
  assert.ok(run.uneven < Math.max(1.0, run.want * 0.2), `even steps ${shown}`);
  assert.equal(run.after_back, 0, shown);
  assert.equal(run.active, 0, shown);
}
assert.ok(all['V2 900'].glides > 60 && all['S3 900'].glides > 60, 'a flick goes on');
console.log(`PASS: ${Object.entries(all).map(([name, run]) => `${name} px/s ${run.mean}+-${run.uneven} px a picture`).join(', ')}`);
