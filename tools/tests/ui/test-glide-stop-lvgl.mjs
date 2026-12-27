// A finger that stops a gliding list presses nothing in it (user 2026-12-27:
// the swipe animation was off on the S3, and nobody had switched it off). LVGL
// stops the list as well, but counts the touch for what lies under the finger.
// Real LVGL reads a finger here: a flick, and while the list still glides a
// short touch on a switch, a long one, one on a slider and one that scrolls on.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const manager = read('src/core/display/display_manager.cpp');
assert.match(manager, /if \(data->state == LV_INDEV_STATE_PRESSED\) glide_stop::touched\(indev_drv\);/);
assert.match(manager, /lv_indev_set_display\(indev, disp\);\n  glide_stop::attach\(indev\);/);

const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: glide stop needs the LVGL 9.6 host build');
  process.exit(0);
}
const out = path.join(root, 'build/tests/glide-stop-lvgl');
fs.mkdirSync(out, {recursive: true});
const cpp = String.raw`
#include <lvgl.h>
#include <cstdio>
#include <initializer_list>
#include "src/ui/shared/glide_stop.h"
struct Touch { lv_point_t point{0, 0}; lv_indev_state_t state = LV_INDEV_STATE_RELEASED; } touch;
int pressed = 0, clicked = 0, held = 0, on_list = 0, beside = 0, moved = 0;
lv_obj_t* list = nullptr;
lv_indev_t* pointer = nullptr;
void read(int times = 1) { while (times--) { lv_tick_inc(15); lv_indev_read(pointer); lv_anim_refr_now(); } }
void down(int x, int y) { touch.point = {x, y}; touch.state = LV_INDEV_STATE_PRESSED; read(); }
void up() { touch.state = LV_INDEV_STATE_RELEASED; read(); }
// The list goes up and still does when the finger has left it.
bool flick() {
  for (int i = 0; i < 200; ++i) read();
  lv_obj_scroll_to_y(list, 400, LV_ANIM_OFF);
  down(60, 300);
  for (int i = 1; i <= 5; ++i) { touch.point.y = 300 - 25 * i; read(); }
  up();
  const int at = lv_obj_get_scroll_y(list);
  read(2);
  pressed = clicked = held = on_list = beside = moved = 0;
  return lv_obj_get_scroll_y(list) > at + 5;
}
bool still() {
  const int at = lv_obj_get_scroll_y(list);
  read(20);
  return lv_obj_get_scroll_y(list) == at;
}
int fail(const char* what) { std::printf("%s: pressed %d clicked %d held %d list %d beside %d moved %d\n", what, pressed, clicked, held, on_list, beside, moved); return 1; }
int main() {
  lv_init();
  static uint32_t pixels[480 * 480];
  auto* display = lv_display_create(480, 480);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
  lv_display_set_buffers(display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t*, uint8_t*) { lv_display_flush_ready(d); });
  pointer = lv_indev_create();
  lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
  lv_timer_pause(lv_indev_get_read_timer(pointer));
  // As DisplayManager::touch_cb has it.
  lv_indev_set_read_cb(pointer, [](lv_indev_t* input, lv_indev_data_t* data) {
    data->point = touch.point; data->state = touch.state;
    if (STOPS && data->state == LV_INDEV_STATE_PRESSED) glide_stop::touched(input);
  });
  if (STOPS) glide_stop::attach(pointer);
  // Settings: a head with a button, below it rows with a switch in each and
  // sliders that take what touches them.
  auto* close = lv_button_create(lv_screen_active());
  lv_obj_set_pos(close, 0, 0); lv_obj_set_size(close, 480, 60);
  lv_obj_add_event_cb(close, [](lv_event_t*) { ++beside; }, LV_EVENT_CLICKED, nullptr);
  list = lv_obj_create(lv_screen_active());
  lv_obj_set_pos(list, 0, 80); lv_obj_set_size(list, 480, 400);
  lv_obj_add_event_cb(list, [](lv_event_t*) { ++on_list; }, LV_EVENT_PRESSED, nullptr);
  for (int row = 0; row < 40; ++row) {
    auto* toggle = lv_obj_create(list);
    lv_obj_set_pos(toggle, 0, row * 60); lv_obj_set_size(toggle, 200, 60);
    lv_obj_add_event_cb(toggle, [](lv_event_t* e) {
      const auto code = lv_event_get_code(e);
      pressed += code == LV_EVENT_PRESSED; clicked += code == LV_EVENT_CLICKED || code == LV_EVENT_SHORT_CLICKED; held += code == LV_EVENT_LONG_PRESSED;
    }, LV_EVENT_ALL, nullptr);
    // settings_parts.cpp, slider(): its value goes where the finger is.
    auto* slider = lv_obj_create(list);
    lv_obj_set_pos(slider, 220, row * 60); lv_obj_set_size(slider, 200, 60);
    for (lv_obj_flag_t flag : {LV_OBJ_FLAG_SCROLLABLE, LV_OBJ_FLAG_SCROLL_CHAIN_HOR, LV_OBJ_FLAG_SCROLL_CHAIN_VER, LV_OBJ_FLAG_GESTURE_BUBBLE}) lv_obj_remove_flag(slider, flag);
    lv_obj_add_event_cb(slider, [](lv_event_t*) { ++moved; }, LV_EVENT_PRESSED, nullptr);
  }
  lv_obj_update_layout(lv_screen_active());
  // A list that rests: a tap is a tap, a long one a long one.
  read(5);
  down(60, 200); up();
  if (pressed != 1 || clicked != 2 || on_list) return fail("a tap");
  down(60, 200); read(60); up();
  if (held != 1) return fail("a long one");
  // While it glides a touch only stops it.
  if (!flick()) return fail("no glide");
  down(60, 200); up();
  if (pressed || clicked || on_list != 1 || !still()) return fail("stopped by a tap");
  if (!flick()) return fail("no glide");
  down(60, 200); read(60); up();
  if (pressed || clicked || held || !still()) return fail("stopped and held");
  if (!flick()) return fail("no glide");
  down(300, 200); read(3); up();
  if (moved || !still()) return fail("stopped on a slider");
  // The next tap counts again, and so does one on the slider.
  down(60, 200); up();
  if (pressed != 1 || clicked != 2) return fail("the tap after it");
  down(300, 200); up();
  if (moved != 1) return fail("the slider after it");
  // From where it was stopped, also on a slider, the finger moves it on.
  for (int x : {60, 300}) {
    if (!flick()) return fail("no glide");
    down(x, 200);
    const int at = lv_obj_get_scroll_y(list);
    for (int i = 1; i <= 10; ++i) { touch.point.y = 200 + 8 * i; read(); }
    if (at - lv_obj_get_scroll_y(list) < 60) return fail("does not go on");
    up();
    if (pressed || clicked || moved) return fail("pressed on the way");
  }
  // Beside the list a touch is like any, also while it glides.
  if (!flick()) return fail("no glide");
  down(100, 30); up();
  if (beside != 1) return fail("beside it");
  // The list goes while a finger is on it.
  if (!flick()) return fail("no glide");
  down(60, 200);
  lv_obj_delete(list);
  up();
  down(100, 30); up();
  if (beside != 1) return fail("after the list is gone");
  std::puts("ok");
}
`;
const build = (stops) => {
  const source = path.join(out, `test-${stops}.cpp`), exe = path.join(out, `test-${stops}${process.platform === 'win32' ? '.exe' : ''}`);
  fs.writeFileSync(source, cpp);
  const compiled = spawnSync(host.cxx, [...host.flags, '-std=c++17', '-Wno-deprecated-declarations', `-DSTOPS=${stops}`, source, host.archive, '-o', exe], {encoding: 'utf8'});
  assert.equal(compiled.status, 0, compiled.stderr);
  return spawnSync(exe, {encoding: 'utf8'});
};
const with_it = build(1);
assert.equal(with_it.stdout.trim(), 'ok', with_it.stdout + with_it.stderr);
// LVGL alone presses what lies there: what this is for.
assert.match(build(0).stdout, /^stopped by a tap: pressed 1 clicked 2/);
console.log('PASS: a finger that stops a gliding list presses nothing in it, and scrolls on from there');
