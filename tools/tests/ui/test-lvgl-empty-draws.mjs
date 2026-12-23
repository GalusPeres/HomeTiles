// LVGL looks up some thirty properties per object and frame to find out that a
// row or column draws nothing, and measures every text for a scrollbar no style
// gives it (each text is scrollable by default). lvgl_fast_paths.cpp leaves
// those drawings out (4 % of a page, 2026-12-23). The same 300 random scenes
// are drawn by two programs, one linked with the firmware's wrappers and one
// with LVGL alone: boxes, texts, buttons and other widgets with and without
// background, border (also drawn last), outline, shadow, gradient, rounded
// clipping, scrollbars of every mode and callbacks. Every picture must be the
// same, and every callback must be called as often.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(import.meta.dirname, '../../..');
const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: the drawing comparison needs LVGL and a host compiler');
  process.exit(0);
}
const wrapped = ['lv_display_send_event', 'lv_obj_get_style_prop_internal', 'lv_event_send', 'lv_obj_send_event',
  'lv_obj_set_local_style_prop', 'lv_label_set_text', 'lv_obj_refresh_ext_draw_size'];

const cpp = String.raw`
#include <lvgl.h>
#include <lvgl_private.h>
#include <cstdio>
#include <string>
#include <vector>
static constexpr int W = 320, H = 240;
static uint16_t g_screen[W * H], g_band[W * 40];
static uint32_t g_random = 1, g_calls = 0, g_events = 0;
static uint32_t rnd(uint32_t below) { g_random = g_random * 1664525u + 1013904223u; return (g_random >> 9) % below; }
static lv_opa_t opa() { static const uint8_t k[] = {0, 1, 2, 3, 40, 128, 252, 253, 255}; return k[rnd(9)]; }

static void counted(lv_event_t* e) { ++g_calls; if (lv_event_get_code(e) == LV_EVENT_DRAW_MAIN || lv_event_get_code(e) == LV_EVENT_DRAW_POST) ++g_events; }

static lv_obj_t* make(lv_obj_t* parent) {
  switch (rnd(14)) {
    case 0: case 1: case 2: case 3: return lv_obj_create(parent);
    case 4: case 5: case 6: { lv_obj_t* o = lv_label_create(parent); lv_label_set_text(o, std::string(1 + rnd(90), 'W').c_str()); return o; }
    case 7: return lv_button_create(parent);
    case 8: return lv_switch_create(parent);
    case 9: return lv_slider_create(parent);
    case 10: return lv_arc_create(parent);
    case 11: { lv_obj_t* o = lv_textarea_create(parent); lv_textarea_set_text(o, "Some text\nin rows\nand more\nof them"); return o; }
    case 12: { lv_obj_t* o = lv_dropdown_create(parent); lv_dropdown_set_options(o, "One\nTwo\nThree"); return o; }
    default: { lv_obj_t* o = lv_roller_create(parent); lv_roller_set_options(o, "One\nTwo\nThree\nFour", LV_ROLLER_MODE_NORMAL); return o; }
  }
}

static void scene() {
  lv_obj_t* screen = lv_obj_create(nullptr);
  std::vector<lv_obj_t*> all{screen};
  const uint32_t count = 6 + rnd(14);
  for (uint32_t i = 0; i < count; ++i) {
    lv_obj_t* o = make(all[rnd(static_cast<uint32_t>(all.size()))]);
    all.push_back(o);
    if (rnd(3)) lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, static_cast<int32_t>(rnd(200)) - 20, static_cast<int32_t>(rnd(150)) - 20);
    if (rnd(4)) lv_obj_set_size(o, 10 + static_cast<int32_t>(rnd(160)), 10 + static_cast<int32_t>(rnd(110)));
    for (const uint32_t selector : {static_cast<uint32_t>(LV_PART_MAIN), static_cast<uint32_t>(LV_PART_SCROLLBAR)}) {
      if (selector == LV_PART_SCROLLBAR && rnd(3)) continue;
      if (rnd(2)) { lv_obj_set_style_bg_opa(o, opa(), selector); lv_obj_set_style_bg_color(o, lv_color_hex(rnd(0xFFFFFF)), selector); }
      if (rnd(3) == 0) { lv_obj_set_style_border_width(o, static_cast<int32_t>(rnd(5)), selector); lv_obj_set_style_border_opa(o, opa(), selector); }
      if (rnd(4) == 0) { lv_obj_set_style_shadow_width(o, static_cast<int32_t>(rnd(14)), selector); lv_obj_set_style_shadow_opa(o, opa(), selector); }
      if (selector == LV_PART_SCROLLBAR) { lv_obj_set_style_width(o, 6, selector); lv_obj_set_style_height(o, 6, selector); }
    }
    if (rnd(4) == 0) lv_obj_set_style_border_post(o, rnd(2) != 0, 0);
    if (rnd(4) == 0) { lv_obj_set_style_outline_width(o, static_cast<int32_t>(rnd(5)), 0); lv_obj_set_style_outline_opa(o, opa(), 0); }
    if (rnd(5) == 0) lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_VER, 0);
    if (rnd(3) == 0) lv_obj_set_style_radius(o, static_cast<int32_t>(rnd(30)), 0);
    if (rnd(8) == 0) lv_obj_set_style_clip_corner(o, true, 0);
    if (rnd(8) == 0) lv_obj_set_style_opa(o, opa(), 0);
    if (rnd(3) == 0) lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_scrollbar_mode(o, static_cast<lv_scrollbar_mode_t>(rnd(4)));
    if (rnd(5) == 0) lv_obj_scroll_by(o, 0, -static_cast<int32_t>(rnd(20)), LV_ANIM_OFF);
    if (rnd(5) == 0) lv_obj_add_event_cb(o, counted, rnd(2) ? LV_EVENT_DRAW_MAIN : LV_EVENT_DRAW_POST, nullptr);
    if (rnd(12) == 0) lv_obj_add_event_cb(o, counted, LV_EVENT_ALL, nullptr);
  }
  lv_obj_t* old = lv_screen_active();
  lv_screen_load(screen);
  if (old) lv_obj_delete(old);
}

int main() {
  lv_init();
  lv_display_t* display = lv_display_create(W, H);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, g_band, nullptr, sizeof(g_band), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t* a, uint8_t* px) {
    const int w = lv_area_get_width(a);
    for (int y = a->y1; y <= a->y2; ++y) memcpy(&g_screen[y * W + a->x1], px + (y - a->y1) * w * 2, static_cast<size_t>(w) * 2);
    lv_display_flush_ready(d);
  });
  for (uint32_t seed = 1; seed <= 300; ++seed) {
    g_random = seed * 7919;
    g_calls = g_events = 0;
    memset(g_screen, 0, sizeof(g_screen));
    scene();
    lv_refr_now(nullptr);
    uint32_t hash = 2166136261u, colors = 0;
    for (int i = 0; i < W * H; ++i) { hash = (hash ^ g_screen[i]) * 16777619u; colors += i && g_screen[i] != g_screen[i - 1]; }
    // How far each object reaches beyond its edges, also after changes. (The
    // calls count up to here: setting a value that is there already tells
    // nobody, test-lvgl-fast-paths.mjs.)
    const uint32_t calls = g_calls, events = g_events;
    uint32_t reach = 0;
    std::vector<lv_obj_t*> all{lv_screen_active()};
    for (size_t i = 0; i < all.size(); ++i) {
      for (uint32_t c = 0; c < lv_obj_get_child_count(all[i]); ++c) all.push_back(lv_obj_get_child(all[i], static_cast<int32_t>(c)));
      if (rnd(4) == 0) lv_obj_set_style_shadow_width(all[i], static_cast<int32_t>(rnd(3)) * 6, 0);
      if (rnd(4) == 0) lv_obj_set_style_outline_width(all[i], static_cast<int32_t>(rnd(4)), 0);
      if (rnd(6) == 0) lv_obj_set_style_transform_width(all[i], static_cast<int32_t>(rnd(9)) - 3, 0);
      if (rnd(6) == 0) lv_obj_set_style_bg_opa(all[i], opa(), 0);
      reach = reach * 31 + static_cast<uint32_t>(lv_obj_get_ext_draw_size(all[i]));
    }
    printf("%u:%08x:%u:%u:%u:%08x\n", seed, hash, colors, calls, events, reach);
  }
  return 0;
}
`;
const out = path.join(root, 'build/tests/lvgl-empty-draws');
fs.mkdirSync(out, {recursive: true});
const file = path.join(out, 'test.cpp');
fs.writeFileSync(file, cpp);
const run = (name, extra) => {
  const binary = path.join(out, process.platform === 'win32' ? `${name}.exe` : name);
  let result = spawnSync(host.cxx, [...host.flags, '-std=c++17', '-O1', '-w', file, ...extra, host.archive, '-o', binary], {encoding: 'utf8'});
  assert.equal(result.status, 0, result.stdout + result.stderr);
  result = spawnSync(binary, [], {encoding: 'utf8', timeout: 60000});
  assert.equal(result.status, 0, `${name}: ${result.stdout.slice(-300)}${result.stderr}`);
  return result.stdout.trim().split(/\r?\n/);
};
const lvgl = run('lvgl', []);
const short = run('short', [path.join(root, 'src/core/display/lvgl_fast_paths.cpp'),
  ...wrapped.map(name => process.platform === 'win32' ? `-Wl,/wrap:${name}` : `-Wl,--wrap=${name}`)]);
assert.equal(lvgl.length, 300);
assert.ok(new Set(lvgl.map(l => l.split(':')[1])).size > 290 && lvgl.some(l => Number(l.split(':')[4]) > 3), 'different scenes with callbacks');
const different = lvgl.filter((line, i) => line !== short[i]);
assert.deepEqual(different.slice(0, 5), [], `${different.length} of 300 scenes differ (seed:picture:edges:calls:drawing calls:reach)`);
console.log('PASS: 300 random scenes look the same, and every callback is called as often');
