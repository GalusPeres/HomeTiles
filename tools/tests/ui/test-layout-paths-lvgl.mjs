// LVGL walks every object of a screen for every layout, however few changed:
// opening the Sensor popup visited 8,453 objects in 13 walks, dragging the
// brightness 730 per frame, each read from PSRAM on the panels (counted on the
// Linux build, 2026-12-23). layout_paths.cpp notes the way to each changed
// object and walks only those. Real LVGL, linked with the same wrappers as the
// firmware, runs the same 40 random scripts twice, with the noted ways and with
// its own walk: objects, labels, flex and grid containers are made, deleted,
// resized, hidden, aligned, scrolled and moved to other parents and between
// the screens and the top layer; up to six screens are made, changed while they
// are not shown, loaded and deleted. After every layout each object must have the
// same place, size and scroll position, and nothing may stay marked.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(import.meta.dirname, '../../..');
const wrapped = ['lv_obj_mark_layout_as_dirty', 'lv_obj_refresh_self_size', 'lv_obj_set_layout', 'lv_obj_refr_size',
  'lv_obj_set_parent', 'lv_obj_align_to', 'lv_obj_update_layout'];
const source = fs.readFileSync(path.join(root, 'src/core/display/layout_paths.cpp'), 'utf8').replace(/\r\n?/g, '\n');
for (const name of wrapped) assert.ok(source.includes(`__wrap_${name}(`) && source.includes(`__real_${name}(`), name);
// Both build paths link them (test-lvgl-fast-paths.mjs checks where).
for (const file of ['.github/workflows/firmware.yml', 'tools/build-firmware-local.ps1']) {
  const text = fs.readFileSync(path.join(root, file), 'utf8');
  for (const name of wrapped) assert.ok(new RegExp(`\\b${name}\\b`).test(text), `${name} in ${file}`);
}

const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: the layout run needs LVGL and a host compiler (source checks passed)');
  process.exit(0);
}
// Inside lv_obj_pos.c calls go past the wrappers. Only the functions wrapped
// here may mark an object or ask for a scroll check there.
const library = host.flags[host.flags.indexOf('-I') + 1];
const pos = fs.readFileSync(path.join(library, 'src/core/lv_obj_pos.c'), 'utf8').replace(/\r\n?/g, '\n');
const inside = pos.split(/\n(?=[a-z][^\n;]*\([^\n;]*\)\n\{)/).filter(part =>
  /lv_obj_mark_layout_as_dirty\(|readjust_scroll_after_layout = 1/.test(part)).map(part => part.match(/(\w+)\(/)[1]);
assert.deepEqual(inside.sort(), ['lv_obj_mark_layout_as_dirty', 'lv_obj_refr_size', 'lv_obj_refresh_self_size', 'lv_obj_set_layout']);
assert.match(pos, /static void layout_update_core\(lv_obj_t \* obj\)\n\{\n {4}uint32_t i;\n {4}uint32_t child_cnt = lv_obj_get_child_count\(obj\);\n {4}for\(i = 0; i < child_cnt; i\+\+\) \{\n {8}lv_obj_t \* child = obj->spec_attr->children\[i\];\n {8}layout_update_core\(child\);\n {4}\}\n\n {4}if\(obj->layout_inv\) \{\n {8}obj->layout_inv = 0;\n {8}lv_obj_refr_size\(obj\);\n {8}lv_obj_refr_pos\(obj\);\n\n {8}if\(child_cnt > 0\) \{\n {12}lv_layout_apply\(obj\);\n {8}\}\n {4}\}\n\n {4}if\(obj->readjust_scroll_after_layout\) \{\n {8}obj->readjust_scroll_after_layout = 0;\n {8}lv_obj_readjust_scroll\(obj, LV_ANIM_OFF\);\n {4}\}\n\}/,
  'the walk copied from LVGL is still LVGL\'s');

const cpp = String.raw`
#include <lvgl.h>
#include <lvgl_private.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>
#include "src/core/display/layout_paths.h"

static uint32_t g_random = 1;
static uint32_t rnd(uint32_t below) { g_random = g_random * 1664525u + 1013904223u; return (g_random >> 9) % below; }
static uint32_t g_left = 0;

static void collect(lv_obj_t* obj, std::vector<lv_obj_t*>& out) {
  out.push_back(obj);
  for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) collect(lv_obj_get_child(obj, static_cast<int32_t>(i)), out);
}

// The screens a script may change: all but LVGL's bottom and system layers.
static std::vector<lv_obj_t*> screens() {
  std::vector<lv_obj_t*> out;
  lv_display_t* d = lv_display_get_default();
  for (uint32_t i = 0; i < d->screen_cnt; ++i) {
    if (d->screens[i] != lv_layer_sys() && d->screens[i] != lv_layer_bottom()) out.push_back(d->screens[i]);
  }
  return out;
}

static void record(std::vector<int32_t>& log) {
  for (lv_obj_t* top : screens()) {
    std::vector<lv_obj_t*> all;
    collect(top, all);
    log.push_back(static_cast<int32_t>(all.size()));
    for (lv_obj_t* obj : all) {
      if (!top->scr_layout_inv && obj->layout_inv) ++g_left;
      log.insert(log.end(), {obj->coords.x1, obj->coords.y1, obj->coords.x2, obj->coords.y2, lv_obj_get_scroll_x(obj), lv_obj_get_scroll_y(obj)});
    }
  }
}

// A percentage only of the screen or the layer: a part of a parent that is as
// large as its content never settles in LVGL either, and it stops there.
static int32_t any_size(const lv_obj_t* parent) {
  switch (rnd(4)) {
    case 0: return LV_SIZE_CONTENT;
    case 1: if (!lv_obj_get_parent(parent)) return lv_pct(10 + static_cast<int32_t>(rnd(100))); [[fallthrough]];
    default: return 5 + static_cast<int32_t>(rnd(200));
  }
}

static const int32_t kColumns[] = {LV_GRID_FR(1), 60, LV_GRID_CONTENT, LV_GRID_TEMPLATE_LAST};
static const int32_t kRows[] = {40, LV_GRID_CONTENT, LV_GRID_TEMPLATE_LAST};

static void step() {
  std::vector<lv_obj_t*> all;
  for (lv_obj_t* screen : screens()) collect(screen, all);
  if (rnd(14) == 0) {
    const std::vector<lv_obj_t*> now = screens();
    lv_obj_t* screen = now[rnd(static_cast<uint32_t>(now.size()))];
    if (now.size() < 7 && rnd(2)) lv_obj_create(nullptr);
    else if (screen == lv_layer_top() || screen == lv_screen_active()) return;
    else if (rnd(3)) lv_screen_load(screen);
    else lv_obj_delete(screen);
    return;
  }
  lv_obj_t* obj = all[rnd(static_cast<uint32_t>(all.size()))];
  lv_obj_t* other = all[rnd(static_cast<uint32_t>(all.size()))];
  const bool root = lv_obj_get_parent(obj) == nullptr;
  switch (rnd(all.size() < 40 ? 13 : 19)) {
    case 0: case 1: {
      lv_obj_t* made = lv_obj_create(obj);
      if (rnd(2)) lv_obj_set_size(made, any_size(obj), any_size(obj));
      break;
    }
    case 2: case 3: {
      lv_obj_t* made = lv_label_create(obj);
      lv_label_set_text(made, std::string(1 + rnd(30), 'a').c_str());
      break;
    }
    case 4:
      if (lv_obj_check_type(obj, &lv_label_class)) lv_label_set_text(obj, std::string(1 + rnd(60), 'b').c_str());
      break;
    case 5: if (!root) lv_obj_set_size(obj, any_size(lv_obj_get_parent(obj)), any_size(lv_obj_get_parent(obj))); break;
    case 6: if (!root) lv_obj_set_pos(obj, static_cast<int32_t>(rnd(300)) - 50, static_cast<int32_t>(rnd(300)) - 50); break;
    case 7: lv_obj_set_flex_flow(obj, rnd(2) ? LV_FLEX_FLOW_ROW_WRAP : LV_FLEX_FLOW_COLUMN); break;
    case 8:
      lv_obj_set_grid_dsc_array(obj, kColumns, kRows);
      lv_obj_set_layout(obj, rnd(3) ? LV_LAYOUT_GRID : LV_LAYOUT_NONE);
      if (lv_obj_get_child_count(obj)) lv_obj_set_grid_cell(lv_obj_get_child(obj, 0), LV_GRID_ALIGN_STRETCH, 0, 1 + rnd(2), LV_GRID_ALIGN_CENTER, 0, 1);
      break;
    case 9: if (!root) { if (rnd(2)) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN); else lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN); } break;
    case 10: if (!root) lv_obj_align(obj, static_cast<lv_align_t>(rnd(10)), static_cast<int32_t>(rnd(20)), 3); break;
    case 11: if (!root) lv_obj_align_to(obj, other, LV_ALIGN_OUT_BOTTOM_MID, 2, 2); break;
    case 12: lv_obj_scroll_by(obj, -static_cast<int32_t>(rnd(60)), -static_cast<int32_t>(rnd(90)), LV_ANIM_OFF); break;
    case 13: case 14: if (!root) lv_obj_delete(obj); break;
    case 15: lv_obj_clean(obj); break;
    case 16: case 17: {
      bool inside = false;
      for (lv_obj_t* up = other; up; up = lv_obj_get_parent(up)) inside = inside || up == obj;
      if (root || inside) break;
      lv_obj_set_size(obj, 40, LV_SIZE_CONTENT);
      lv_obj_set_parent(obj, other);
      break;
    }
    default: if (!root) lv_obj_set_style_pad_all(obj, static_cast<int32_t>(rnd(12)), 0); break;
  }
}

// Every script starts alike: one new screen and an empty top layer.
static void start_over() {
  lv_obj_t* screen = lv_obj_create(nullptr);
  lv_screen_load(screen);
  for (lv_obj_t* old : screens()) {
    if (old != screen && old != lv_layer_top()) lv_obj_delete(old);
  }
  lv_obj_clean(lv_layer_top());
  lv_obj_remove_style_all(lv_layer_top());
  lv_obj_scroll_to(lv_layer_top(), 0, 0, LV_ANIM_OFF);
  lv_refr_now(nullptr);
  lv_refr_now(nullptr);
}

static std::vector<int32_t> script(uint32_t seed) {
  g_random = seed * 7919 + 1;
  start_over();
  std::vector<int32_t> log;
  for (int i = 0; i < 250; ++i) {
    step();
    if (rnd(4) == 0) {
      std::vector<lv_obj_t*> all;
      const std::vector<lv_obj_t*> now = screens();
      collect(now[rnd(static_cast<uint32_t>(now.size()))], all);
      lv_obj_update_layout(all[rnd(static_cast<uint32_t>(all.size()))]);
      record(log);
    }
    if (rnd(12) == 0) {
      lv_refr_now(nullptr);
      record(log);
    }
  }
  return log;
}

int main() {
  lv_init();
  lv_display_t* display = lv_display_create(480, 480);
  static uint16_t band[480 * 40];
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, band, nullptr, sizeof(band), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t*, uint8_t*) { lv_display_flush_ready(d); });
  lv_refr_now(nullptr);
  uint32_t places = 0, different = 0, first = 0;
  for (uint32_t seed = 1; seed <= 40; ++seed) {
    layout_paths::set_enabled(false);
    const std::vector<int32_t> lvgl = script(seed);
    layout_paths::set_enabled(true);
    const std::vector<int32_t> ways = script(seed);
    places += static_cast<uint32_t>(lvgl.size());
    if (lvgl != ways) {
      if (!different) first = seed;
      ++different;
    }
  }
  const layout_paths::Stats& s = layout_paths::stats();
  // A page at rest and one new text: the walk takes only its way.
  start_over();
  lv_obj_t* label = nullptr;
  for (int i = 0; i < 60; ++i) {
    lv_obj_t* card = lv_obj_create(lv_screen_active());
    for (int k = 0; k < 9; ++k) label = lv_label_create(card);
  }
  lv_refr_now(nullptr);
  const uint32_t before = s.visited;
  lv_label_set_text(label, "21.5");
  lv_refr_now(nullptr);
  printf("{\"places\":%u,\"different\":%u,\"first\":%u,\"left\":%u,\"updates\":%u,\"full\":%u,\"missed\":%u,\"one_text\":%u}\n",
         places, different, first, g_left, s.updates, s.full, s.missed, s.visited - before);
  return 0;
}
`;
const out = path.join(root, 'build/tests/layout-paths');
fs.mkdirSync(out, {recursive: true});
const file = path.join(out, 'test.cpp'), binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
fs.writeFileSync(file, cpp);
const wraps = wrapped.map(name => process.platform === 'win32' ? `-Wl,/wrap:${name}` : `-Wl,--wrap=${name}`);
let result = spawnSync(host.cxx, [...host.flags, '-std=c++17', '-O1', '-w', file,
  path.join(root, 'src/core/display/layout_paths.cpp'), host.archive, ...wraps, '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8', timeout: 40000});
assert.equal(result.status, 0, `${result.stdout}${result.stderr} ${result.signal ?? ''}`);
const run = JSON.parse(result.stdout.trim().split('\n').at(-1));
assert.ok(run.places > 100000 && run.updates > 1000 && run.full < run.updates / 2, `enough layouts compared ${JSON.stringify(run)}`);
assert.equal(run.different, 0, `every object where LVGL's own walk puts it ${JSON.stringify(run)}`);
assert.equal(run.left + run.missed, 0, `no changed object was left out ${JSON.stringify(run)}`);
assert.ok(run.one_text > 0 && run.one_text <= 12, `one new text among 600 objects visits its way only ${JSON.stringify(run)}`);
console.log(`PASS: the layout walks only the ways to changed objects, with LVGL's results ${JSON.stringify(run)}`);
