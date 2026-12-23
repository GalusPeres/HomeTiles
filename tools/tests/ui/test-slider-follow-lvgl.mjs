// The volume bars' knob follows the finger's way from the first pixel
// (src/ui/shared/slider_follow.h; user 2026-12-11 on b799: "bewegt sich am
// Anfang nicht fließend"). LVGL 9.6 alone keeps the knob still until the
// finger moved the indev's scroll limit (10 px) and then puts it under the
// finger. A real LVGL slider with the popup's sizes and a finger moving one
// pixel per read: the value moves on every read by the finger's way, the
// handler after slider_follow sees only those values, release and a tap on
// the knob keep the value, a tap on the bar away from it puts it there, a
// vertical wobble over a scrollable parent does not hand the drag to it.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: slider follow needs the LVGL 9.6 host build');
  process.exit(0);
}
const out = path.join(root, 'build/tests/slider-follow-lvgl');
fs.mkdirSync(out, {recursive: true});
const cpp = String.raw`
#include <lvgl.h>
#include <cassert>
#include <cstdio>
#include <vector>
#include "src/ui/shared/slider_follow.h"
#include "src/ui/shared/drag_frames.h"
void drag_frames::attach(lv_obj_t*){}  // test-drag-frames-lvgl.mjs
struct Touch { lv_point_t point{0, 0}; lv_indev_state_t state = LV_INDEV_STATE_RELEASED; } touch;
std::vector<int32_t> seen;  // what the handler after slider_follow saw
static void handler(lv_event_t* e) {
  seen.push_back(lv_slider_get_value(static_cast<lv_obj_t*>(lv_event_get_current_target(e))));
}
int main() {
  lv_init();
  static uint32_t pixels[800 * 480];
  auto* display = lv_display_create(800, 480);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
  lv_display_set_buffers(display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t*, uint8_t*) { lv_display_flush_ready(d); });
  auto* pointer = lv_indev_create();
  lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(pointer, [](lv_indev_t*, lv_indev_data_t* data) { data->point = touch.point; data->state = touch.state; });
  // A parent that can scroll vertically (a child below its bottom).
  lv_obj_t* parent = lv_obj_create(lv_screen_active());
  lv_obj_set_size(parent, 700, 300);
  lv_obj_t* tall = lv_obj_create(parent);
  lv_obj_set_pos(tall, 0, 400);
  lv_obj_set_size(tall, 10, 10);
  // The popup's volume bar (media_popup make_slider): 1000 steps, the knob's
  // radius as padding, the extended touch area.
  lv_obj_t* slider = lv_slider_create(parent);
  lv_obj_remove_style_all(slider);
  lv_obj_set_pos(slider, 100, 100);
  lv_obj_set_size(slider, 380, 16);
  lv_obj_set_style_pad_left(slider, 18, 0);
  lv_obj_set_style_pad_right(slider, 18, 0);
  lv_obj_set_style_pad_all(slider, 10, LV_PART_KNOB);
  lv_slider_set_range(slider, 0, 1000);
  lv_obj_set_ext_click_area(slider, 20);
  slider_follow::attach(slider);
  for (lv_event_code_t code : {LV_EVENT_VALUE_CHANGED, LV_EVENT_RELEASED}) lv_obj_add_event_cb(slider, handler, code, nullptr);
  // It drags itself: no page turn by a quick drag (ui_manager.cpp), no
  // scroll handed on.
  assert(!lv_obj_has_flag(slider, LV_OBJ_FLAG_GESTURE_BUBBLE));
  assert(!lv_obj_has_flag(slider, LV_OBJ_FLAG_SCROLL_CHAIN_HOR) && !lv_obj_has_flag(slider, LV_OBJ_FLAG_SCROLL_CHAIN_VER));
  lv_slider_set_value(slider, 300, LV_ANIM_OFF);
  lv_tick_inc(50);
  lv_timer_handler();
  lv_area_t content;
  lv_obj_get_content_coords(slider, &content);
  const int width = lv_obj_get_content_width(slider);
  const int knob_x = content.x1 + width * 300 / 1000;
  const int y = (content.y1 + content.y2) / 2;
  auto read = [&] { lv_tick_inc(20); lv_indev_read(pointer); };

  // Taken 6 px right of the knob's middle, moved one pixel per read, with a
  // small vertical wobble at the start.
  touch.point = {knob_x + 6, y};
  touch.state = LV_INDEV_STATE_PRESSED;
  read();
  assert(lv_slider_get_value(slider) == 300 && "pressing never moves the knob");
  for (int dx = 1; dx <= 30; ++dx) {
    touch.point.x = knob_x + 6 + dx;
    touch.point.y = y + (dx <= 12 ? dx : 12);
    read();
    const int32_t expected = 300 + dx * 1000 / width;
    if (lv_slider_get_value(slider) != expected) {
      std::printf("dx %d: value %d, expected %d\n", dx, (int)lv_slider_get_value(slider), (int)expected);
      return 1;
    }
    assert(!seen.empty() && seen.back() == expected && "the handler sees the finger's way only");
  }
  for (int32_t value : seen) assert(value >= 300 && value <= 300 + 30 * 1000 / width && "never LVGL's absolute place");
  assert(lv_obj_get_scroll_y(parent) == 0 && "the parent never takes the drag");
  const int32_t before = lv_slider_get_value(slider);
  touch.state = LV_INDEV_STATE_RELEASED;
  read();
  assert(lv_slider_get_value(slider) == before && "release keeps the value");
  assert(seen.back() == before && "the handler's release sees it");

  // A tap on the knob, beside its middle, changes nothing.
  lv_tick_inc(500);
  lv_timer_handler();
  lv_obj_get_content_coords(slider, &content);
  const int tap_x = content.x1 + width * before / 1000 - 8;
  touch.point = {tap_x, y};
  touch.state = LV_INDEV_STATE_PRESSED;
  read();
  read();
  touch.state = LV_INDEV_STATE_RELEASED;
  read();
  assert(lv_slider_get_value(slider) == before && "a tap on the knob keeps the value");

  // A tap on the bar away from the knob puts it there at once (b800: only
  // a drag moved it); the release keeps it.
  const int far_x = content.x1 + width * before / 1000 + 120;
  const int32_t far_value = (far_x - content.x1) * 1000 / width;
  touch.point = {far_x, y};
  touch.state = LV_INDEV_STATE_PRESSED;
  read();
  if (lv_slider_get_value(slider) != far_value) {
    std::printf("tap: value %d, expected %d\n", (int)lv_slider_get_value(slider), (int)far_value);
    return 1;
  }
  assert(seen.back() == far_value && "the handler hears the tap's value");
  touch.state = LV_INDEV_STATE_RELEASED;
  read();
  assert(lv_slider_get_value(slider) == far_value && seen.back() == far_value);

  // A drag that starts away from the knob takes it there, then follows.
  lv_tick_inc(500);
  lv_timer_handler();
  const int start_x = content.x1 + width * 100 / 1000;
  const int32_t start_value = (start_x - content.x1) * 1000 / width;
  touch.point = {start_x, y};
  touch.state = LV_INDEV_STATE_PRESSED;
  read();
  assert(lv_slider_get_value(slider) == start_value);
  for (int dx = 1; dx <= 15; ++dx) {
    touch.point.x = start_x + dx;
    read();
    assert(lv_slider_get_value(slider) == start_value + dx * 1000 / width);
  }
  touch.state = LV_INDEV_STATE_RELEASED;
  read();
  assert(lv_slider_get_value(slider) == start_value + 15 * 1000 / width);
  std::printf("OK\n");
  return 0;
}
`;
const source = path.join(out, 'test.cpp');
fs.writeFileSync(source, cpp);
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
let result = spawnSync(host.cxx, [...host.flags, '-std=c++17', '-Wno-deprecated-declarations', source, host.archive,
  '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
assert.match(result.stdout, /^OK$/m);

// Both volume bars use it, attached before their own handlers.
const popup = fs.readFileSync(path.join(root, 'src/ui/popups/media/media_popup.cpp'), 'utf8');
assert.match(popup, /slider_follow::attach\(slider\.input\);\s*for \(lv_event_code_t code/);
const extras = fs.readFileSync(path.join(root, 'src/types/media/tile_extras.cpp'), 'utf8');
assert.match(extras, /slider_follow::attach\(ex->slider\);\s*for \(lv_event_code_t code/);
console.log('Slider follows the finger from the first pixel with LVGL 9.6: no 10 px dead zone, no jump on the knob, a tap on the bar moves it: PASS');
