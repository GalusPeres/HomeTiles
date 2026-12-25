// A dragged slider draws only its knob's old and new place
// (src/ui/shared/slider_strip.h; V2 log 2026-12-23: the Media popup's position
// bar, 467x56 on every step, missed every second picture of the panel). Real
// LVGL sliders in the looks the firmware uses are dragged by a real pointer.
// After every frame the screen has to be, pixel by pixel, what a drawing of
// the whole screen gives, and the frames of a drag have to be small.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: slider strip needs the LVGL 9.6 host build');
  process.exit(0);
}
const out = path.join(root, 'build/tests/slider-strip-lvgl');
fs.mkdirSync(out, {recursive: true});
const cpp = String.raw`
#include <lvgl.h>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <functional>
#include <random>
#include <vector>
#include "src/ui/shared/slider_follow.h"
void drag_frames::attach(lv_obj_t*) {}  // test-drag-frames-lvgl.mjs

constexpr int W = 600, H = 200;
static uint32_t shown[W * H], whole[W * H], band[W * 40];
static uint32_t* target = shown;
static long flushed = 0;
struct Touch { lv_point_t point{0, 0}; lv_indev_state_t state = LV_INDEV_STATE_RELEASED; } touch;

static lv_obj_t* round_slider(int height, int knob, bool behind) {
  lv_obj_t* s = lv_slider_create(lv_screen_active());
  lv_obj_remove_style_all(s);
  lv_obj_set_pos(s, 60, 80);
  lv_obj_set_size(s, 440, height);
  lv_obj_set_style_pad_left(s, knob / 2, 0);
  lv_obj_set_style_pad_right(s, knob / 2, 0);
  if (behind) {
    lv_obj_set_style_bg_color(s, lv_color_hex(0x404040), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, 0);
  }
  lv_obj_set_style_bg_color(s, lv_color_hex(0x33AAEE), LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
  lv_obj_set_style_pad_all(s, (knob - height) / 2, LV_PART_KNOB);
  lv_obj_set_style_bg_color(s, lv_color_hex(0xFFFFFF), LV_PART_KNOB);
  lv_obj_set_style_bg_opa(s, LV_OPA_COVER, LV_PART_KNOB);
  lv_obj_set_style_radius(s, LV_RADIUS_CIRCLE, LV_PART_KNOB);
  return s;
}

int main() {
  lv_init();
  lv_display_t* display = lv_display_create(W, H);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
  lv_display_set_buffers(display, band, nullptr, sizeof(band), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t* a, uint8_t* px) {
    const int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; ++y) std::memcpy(target + y * W + a->x1, px + (y - a->y1) * w * 4, w * 4);
    if (target == shown) flushed += lv_area_get_size(a);
    lv_display_flush_ready(d);
  });
  lv_indev_t* pointer = lv_indev_create();
  lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(pointer, [](lv_indev_t*, lv_indev_data_t* data) { data->point = touch.point; data->state = touch.state; });
  lv_obj_set_style_bg_color(lv_screen_active(), lv_color_hex(0x101820), 0);

  struct Look { const char* name; bool follow; bool narrow; std::function<lv_obj_t*()> make; };
  const std::vector<Look> looks = {
      // The Media popup, a Media tile and the Camera popup.
      {"media", true, true, [] { return round_slider(16, 36, false); }},
      {"camera", false, true, [] { return round_slider(8, 28, false); }},
      // The Number popup: a bar behind it.
      {"number", false, true, [] { return round_slider(16, 36, true); }},
      // With an outline and a shadow around the knob.
      {"shadow", true, true, [] {
         lv_obj_t* s = round_slider(16, 36, true);
         lv_obj_set_style_shadow_width(s, 12, LV_PART_KNOB);
         lv_obj_set_style_shadow_opa(s, LV_OPA_50, LV_PART_KNOB);
         lv_obj_set_style_outline_width(s, 3, LV_PART_KNOB);
         lv_obj_set_style_outline_color(s, lv_color_hex(0xFF0000), LV_PART_KNOB);
         return s;
       }},
      // A knob smaller than the bar that lets the bar's round end through.
      {"small knob", true, true, [] {
         lv_obj_t* s = round_slider(30, 12, true);
         lv_obj_set_style_bg_opa(s, LV_OPA_50, LV_PART_KNOB);
         return s;
       }},
      // LVGL's own look.
      {"theme", false, true, [] { lv_obj_t* s = lv_slider_create(lv_screen_active()); lv_obj_set_pos(s, 60, 80); lv_obj_set_width(s, 440); return s; }},
      // What the strip leaves to LVGL.
      {"gradient", true, false, [] {
         lv_obj_t* s = round_slider(16, 36, true);
         lv_obj_set_style_bg_grad_color(s, lv_color_hex(0xFF2200), LV_PART_INDICATOR);
         lv_obj_set_style_bg_grad_dir(s, LV_GRAD_DIR_HOR, LV_PART_INDICATOR);
         return s;
       }},
      {"mirrored", false, false, [] { lv_obj_t* s = round_slider(16, 36, true); lv_obj_set_style_base_dir(s, LV_BASE_DIR_RTL, 0); return s; }},
  };
  std::mt19937 random(7);
  long frames = 0;
  for (const Look& look : looks) {
    lv_obj_clean(lv_screen_active());
    lv_obj_t* label = lv_label_create(lv_screen_active());
    lv_obj_set_pos(label, 10, 10);
    lv_obj_t* slider = look.make();
    lv_slider_set_range(slider, 0, 1000);
    lv_slider_set_value(slider, 300, LV_ANIM_OFF);
    lv_obj_set_ext_click_area(slider, 20);
    if (look.follow) slider_follow::attach(slider);
    else slider_strip::attach(slider);
    // The handlers write the value beside the slider, as the popups do.
    lv_obj_add_event_cb(slider, [](lv_event_t* e) {
      char text[16];
      std::snprintf(text, sizeof(text), "%d", static_cast<int>(lv_slider_get_value(lv_event_get_current_target_obj(e)) / 10));
      lv_label_set_text(static_cast<lv_obj_t*>(lv_event_get_user_data(e)), text);
    }, LV_EVENT_VALUE_CHANGED, label);
    auto check = [&](const char* when, int step) {
      lv_refr_now(display);
      // The same screen, drawn whole beside it.
      target = whole;
      lv_obj_invalidate(lv_screen_active());
      lv_refr_now(display);
      target = shown;
      ++frames;
      if (std::memcmp(shown, whole, sizeof(shown)) == 0) return true;
      for (int i = 0; i < W * H; ++i) {
        if (shown[i] != whole[i]) {
          std::printf("%s %s step %d value %d: pixel %d,%d is %06x, not %06x\n", look.name, when, step,
                      static_cast<int>(lv_slider_get_value(slider)), i % W, i / W, shown[i] & 0xFFFFFF, whole[i] & 0xFFFFFF);
          break;
        }
      }
      return false;
    };
    lv_obj_update_layout(lv_screen_active());
    if (!check("at rest", 0)) return 1;
    long drag_pixels = 0, drag_frames = 0;
    for (int drag = 0; drag < 60; ++drag) {
      lv_area_t content;
      lv_obj_get_content_coords(slider, &content);
      const int range = lv_slider_get_max_value(slider);
      int x = content.x1 + lv_area_get_width(&content) * lv_slider_get_value(slider) / range;
      if (look.narrow == false && drag % 2) x = content.x2 - (x - content.x1);
      const int y = (content.y1 + content.y2) / 2;
      auto read = [&](int at, lv_indev_state_t state) {
        touch.point = {at, y};
        touch.state = state;
        lv_tick_inc(20);
        lv_indev_read(pointer);
      };
      read(x, LV_INDEV_STATE_PRESSED);
      if (!check("pressed", drag)) return 1;
      for (int step = 0; step < 25; ++step) {
        // Slow and fast, both ways, past both ends; now and then two or three
        // readings before the next frame.
        const int before = lv_slider_get_value(slider);
        const int readings = 1 + (random() % 5 == 0 ? random() % 3 : 0);
        for (int i = 0; i < readings; ++i) {
          x += static_cast<int>(random() % 41) - 20 + (drag % 3 - 1) * 12;
          x = LV_CLAMP(0, x, W - 1);
          read(x, LV_INDEV_STATE_PRESSED);
        }
        // A value from elsewhere redraws the whole slider with the strip.
        if (random() % 40 == 0) lv_obj_set_style_bg_color(slider, lv_color_hex(random() & 0xFFFFFF), LV_PART_KNOB);
        flushed = 0;
        lv_refr_now(display);
        if (lv_slider_get_value(slider) != before) {
          drag_pixels += flushed;
          ++drag_frames;
        }
        if (!check("dragged", step)) return 1;
      }
      read(x, LV_INDEV_STATE_RELEASED);
      if (!check("released", drag)) return 1;
    }
    const long per_frame = drag_pixels / drag_frames;
    const int edge = lv_obj_get_ext_draw_size(slider);
    const long full = static_cast<long>(lv_obj_get_width(slider) + 2 * edge) * (lv_obj_get_height(slider) + 2 * edge);
    std::printf("%s: %ld px a frame, the whole slider is %ld\n", look.name, per_frame, full);
    if (look.narrow && per_frame * 2 > full) return 1;
    if (!look.narrow && per_frame * 10 < full * 9) return 1;
  }
  std::printf("OK %ld\n", frames);
  return 0;
}
`;
const source = path.join(out, 'test.cpp');
fs.writeFileSync(source, cpp);
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
let result = spawnSync(host.cxx, [...host.flags, '-std=c++17', '-O1', '-Wno-deprecated-declarations', source, host.archive,
  '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
assert.match(result.stdout, /^OK \d+$/m);
if (process.env.VERBOSE) console.log(result.stdout);

// Every slider that is dragged has it.
const walk = p => fs.readdirSync(p, {withFileTypes: true}).flatMap(e => e.isDirectory() ? walk(path.join(p, e.name)) : [path.join(p, e.name)]);
for (const file of walk(path.join(root, 'src')).filter(p => /\.(cpp|h)$/.test(p))) {
  const text = fs.readFileSync(file, 'utf8');
  const made = (text.match(/= lv_slider_create\(/g) || []).length;
  const drawn = (text.match(/slider_(?:follow|strip)::attach\(/g) || []).length;
  assert.equal(drawn, made, path.relative(root, file) + ': a slider without slider_strip.h');
}
console.log('Slider strip with LVGL 9.6: a dragged slider draws its knob\'s old and new place only, every frame equals a whole drawing: PASS');
