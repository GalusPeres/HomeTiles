// A finger that scrolls a list up or down turns no page and closes nothing by
// a sideways move after it (user 2026-12-24: "bei Settings konnte ich die Liste
// vertikal scrollen und konnte gleichzeitig auch das Swipen nach links zurueck
// ausloesen"). Real LVGL, a finger that goes the ways a hand goes; the swipe is
// asked in the same event UIManager uses.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const manager = fs.readFileSync(path.join(root, 'src/ui/ui_manager.cpp'), 'utf8').replace(/\r\n/g, '\n');
const from = manager.indexOf('void UIManager::processSettingsGestureMotion(');
const motion = manager.slice(from, manager.indexOf('\n}\n', from));
// Before any of the swipes, for all of them: pages, folders, Settings, popups,
// the screensaver and the side edges. The swipe up or down from an edge is the
// scroll's own way and stays.
const lock = motion.indexOf('if (scroll_lock::scrolls_upright(input)) {');
assert.ok(lock > 0 && lock < motion.indexOf('if (access_gesture_action == kPageSwipe) {') &&
  lock < motion.indexOf('processScreensaverSwipeMotion(') && lock < motion.indexOf('processHeadPullMotion('), 'asked first');
assert.match(motion, /if \(scroll_lock::scrolls_upright\(input\)\) \{\s*if \(access_gesture_edge != static_cast<uint8_t>\(SettingsRevealEdge::Top\) &&\s*access_gesture_edge != static_cast<uint8_t>\(SettingsRevealEdge::Bottom\)\) \{\s*cancelTouchGesture\(\);\s*return;\s*\}\s*access_page_swipe = false;\s*\}/);

const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: the finger on the list needs the LVGL host build (source checks passed)');
  process.exit(0);
}
const out = path.join(root, 'build/tests/scroll-locks-swipe');
fs.mkdirSync(out, {recursive: true});
const cpp = String.raw`
#include <lvgl.h>
#include <cstdio>
#include <cstdlib>
#include "src/ui/shared/scroll_lock.h"
constexpr int kThreshold = 48;
struct Finger { int x = 0, y = 0; bool down = false; } finger;
uint32_t now_ms = 0;
lv_point_t start{};
bool armed = false, swiped = false, locked = false;
// The two events UIManager's gestures live in.
void watch(lv_indev_t* input, bool released) {
  if (!armed) return;
  if (scroll_lock::scrolls_upright(input)) { armed = false; locked = true; return; }
  lv_point_t now{}; lv_indev_get_point(input, &now);
  const int dx = std::abs(now.x - start.x), dy = std::abs(now.y - start.y);
  if (dx < kThreshold || dx <= dy) { if (released) armed = false; return; }
  armed = false; swiped = true;
  if (!released) lv_indev_wait_release(input);
  lv_indev_reset(input, nullptr);
}
void on_input(lv_event_t* e) {
  auto* input = static_cast<lv_indev_t*>(lv_event_get_current_target(e));
  if (lv_event_get_code(e) == LV_EVENT_PRESSED) { lv_indev_get_point(input, &start); armed = true; swiped = locked = false; }
  else watch(input, true);
}
void on_pressing(lv_event_t* e) { watch(static_cast<lv_indev_t*>(lv_event_get_param(e)), false); }
void run(int ms) { for (int i = 0; i < ms; i += 5) { now_ms += 5; lv_timer_handler(); } }
void go(int x, int y, int ms) {
  const int fx = finger.x, fy = finger.y, steps = ms / 10;
  for (int i = 1; i <= steps; ++i) { finger.x = fx + (x - fx) * i / steps; finger.y = fy + (y - fy) * i / steps; run(10); }
}
void press(int x, int y) { finger = {x, y, true}; run(30); }
void lift(int rest_ms) { finger.down = false; run(rest_ms); }
#define EXPECT(condition) do { if (!(condition)) { std::printf("line %d: swiped %d locked %d\n", __LINE__, swiped, locked); return 1; } } while (0)
lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h) {
  lv_obj_t* obj = lv_obj_create(parent); lv_obj_remove_style_all(obj); lv_obj_set_pos(obj, x, y); lv_obj_set_size(obj, w, h);
  lv_obj_add_event_cb(obj, on_pressing, LV_EVENT_PRESSING, nullptr); return obj;
}
int main() {
  lv_init(); lv_tick_set_cb([] { return now_ms; });
  static uint32_t pixels[800 * 480];
  auto* display = lv_display_create(800, 480);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
  lv_display_set_buffers(display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t*, uint8_t*) { lv_display_flush_ready(d); });
  auto* input = lv_indev_create();
  lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(input, [](lv_indev_t*, lv_indev_data_t* data) { data->point.x = finger.x; data->point.y = finger.y; data->state = finger.down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED; });
  lv_timer_set_period(lv_indev_get_read_timer(input), 5);
  lv_indev_add_event_cb(input, on_input, LV_EVENT_PRESSED, nullptr);
  lv_indev_add_event_cb(input, on_input, LV_EVENT_RELEASED, nullptr);
  // A page with a list that is taller than it, as Settings has.
  lv_obj_t* page = box(lv_screen_active(), 0, 0, 800, 480);
  for (int i = 0; i < 12; ++i) box(page, 0, i * 90, 800, 80);
  lv_obj_update_layout(page);
  // The hand scrolls, then goes sideways without lifting: far, quickly, to
  // both sides, and also while it lifts.
  press(400, 300); go(400, 240, 100); EXPECT(locked); go(700, 230, 150); go(100, 240, 150); lift(20); EXPECT(!swiped); EXPECT(lv_obj_get_scroll_y(page) > 0);
  // The next touch starts anew, also on the list that still glides.
  press(200, 300); go(200, 100, 60); lift(20); EXPECT(locked);
  press(200, 300); EXPECT(!locked); go(420, 304, 100); EXPECT(swiped && !locked); lift(600);
  // Straight sideways, with the little up and down of a thumb.
  press(200, 200); go(230, 206, 50); go(400, 215, 120); EXPECT(swiped && !locked); lift(400);
  // A curve that begins sideways is a swipe, one that begins upright none.
  press(200, 200); go(260, 208, 60); EXPECT(swiped); go(300, 400, 100); EXPECT(!locked); lift(400);
  press(200, 200); go(206, 230, 60); go(500, 260, 150); EXPECT(!swiped && locked); lift(400);
  // A strip that scrolls sideways is none of this.
  lv_obj_t* strip = box(lv_screen_active(), 0, 0, 800, 200);
  box(strip, 0, 0, 400, 180); box(strip, 1500, 0, 400, 180); lv_obj_update_layout(strip);
  press(500, 100); go(470, 101, 60); EXPECT(!locked); lift(400);
  std::puts("OK");
}
`;
const source = path.join(out, 'test.cpp');
fs.writeFileSync(source, cpp);
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
let result = spawnSync(host.cxx, [...host.flags, '-std=c++17', '-Wno-deprecated-declarations', source, host.archive, '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
assert.match(result.stdout, /^OK$/m);
console.log('A finger that scrolls a list turns no page and closes nothing: PASS');
