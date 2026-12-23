// LVGL draws a frame in bands and walked every object again for each band:
// two thirds of a full frame's CPU work (callgrind on the Linux build,
// 2026-12-22: 1323 object redraws for about 200 objects; V2 b601: walk 66 of
// 111 ms). frame_list.h walks once and draws the bands from the collected draw
// tasks. Real LVGL draws cards, frame lines, discs, texts, shadows, a rounded
// clip and a turned label both ways: every pixel must be equal, with one band
// and with two while a copy reads the last band only when it completes; every
// object must be drawn once per frame; small frames, a blocked frame and
// LVGL's own buffer afterwards stay as they were.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {lvglHost} from '../../lib/lvgl-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n?/g, '\n');
const fn = (source, name) => {
  const found = cppFunctionDefinitions(source).find(item => item.name === name);
  assert.ok(found, name);
  return found.source;
};

// The flush hands LVGL's whole-area flush back before it touches a pixel.
const display = read('src/core/display/display_manager.cpp');
const flush = fn(display, 'DisplayManager::flush_cb');
assert.ok(flush.indexOf('if (frame_list::flushed(px_map)) {') > 0 &&
  flush.indexOf('if (frame_list::flushed(px_map)) {') < flush.indexOf('display_flush_gate::settle();'));
// Every change of the draw buffer tells the list its bands: a buffer LVGL
// draws into itself (PSRAM, camera) switches the list off.
assert.ok(fn(display, 'DisplayManager::allocDrawBuffers').includes('return allocDrawBuffers(') ||
  display.includes('frame_list::set_bands(single ? nb1 : nullptr, g_list_band, buf_bytes);'));
assert.ok(display.includes('frame_list::set_bands(single ? nb1 : nullptr, g_list_band, buf_bytes);'));
assert.ok(fn(display, 'DisplayManager::setSinglePsramBufferLines').includes('frame_list::set_bands(nullptr, nullptr, 0);'));
assert.ok(fn(display, 'DisplayManager::restoreDrawBufferAfterSinglePsram').includes(
  'frame_list::set_bands(g_preserved_fast_internal_draw_buffer ? g_preserved_buf1 : nullptr, g_list_band,'));
// The kept-corner dispatch draws marked tasks itself: the list goes first.
const corner = fn(read('src/ui/shared/rounded_corners.cpp'), 'corner_dispatch');
assert.ok(corner.indexOf('frame_list::take(layer, &listed)') < corner.indexOf('display_flush_gate::ready()'));
// The screensaver's frosted cards paint straight into LVGL's band.
assert.ok(fn(read('src/ui/screensaver/image_screensaver.cpp'), 'show_image_screensaver').includes(
  'frame_list::set_blocked(is_image_screensaver_visible);'));

const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: the frame list pixel run needs LVGL and a host compiler (source checks passed)');
  process.exit(0);
}

const cpp = String.raw`
#include <lvgl.h>
#include <lvgl_private.h>
#include <cstdio>
#include <cstring>
#include <vector>
#include "src/core/display/display_flush_gate.h"
#include "src/core/display/frame_list.h"
#include "src/ui/shared/rounded_corners.h"

extern "C" { extern const lv_font_t ui_font_20; }

static constexpr int W = 760, H = 420, kBand = 28;
static std::vector<uint16_t> g_screen(W * H);
alignas(64) static uint16_t g_bands[2][W * kBand + 32];

// A copy that reads its band only when it completes.
static lv_area_t g_area;
static const uint16_t* g_data = nullptr;
static int g_polls = 0, g_started = 0, g_flushes = 0, g_last = 0;
static void copy(const lv_area_t& a, const uint16_t* src) {
  const int w = a.x2 - a.x1 + 1;
  for (int y = a.y1; y <= a.y2; ++y) memcpy(&g_screen[y * W + a.x1], src + (y - a.y1) * w, w * 2);
}
static bool fake_begin(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  g_area = {x, y, x + w - 1, y + h - 1};
  g_data = data;
  g_polls = 0;
  ++g_started;
  return true;
}
static bool fake_done() { return ++g_polls >= 3; }
static void fake_finish() { copy(g_area, g_data); }

// As display_manager.cpp flush_cb.
static int g_thinnest = H;
static void flush(lv_display_t* d, const lv_area_t* a, uint8_t* px) {
  if (frame_list::flushed(px)) {
    lv_display_flush_ready(d);
    return;
  }
  g_thinnest = std::min(g_thinnest, static_cast<int>(lv_area_get_height(a)));
  display_flush_gate::settle();
  ++g_flushes;
  const int w = a->x2 - a->x1 + 1, h = a->y2 - a->y1 + 1;
  if (lv_display_flush_is_last(d)) ++g_last;
  if (!lv_display_flush_is_last(d) &&
      display_flush_gate::begin(a->x1, a->y1, w, h, reinterpret_cast<const uint16_t*>(px))) {
    lv_display_flush_ready(d);
    return;
  }
  copy(*a, reinterpret_cast<const uint16_t*>(px));
  lv_display_flush_ready(d);
}

static int g_card_draws = 0;
static void count_draw(lv_event_t*) { ++g_card_draws; }

static lv_obj_t* box(lv_obj_t* parent, int x, int y, int w, int h, int radius, uint32_t color, lv_opa_t opa) {
  lv_obj_t* o = lv_obj_create(parent);
  lv_obj_remove_style_all(o);
  lv_obj_set_pos(o, x, y);
  lv_obj_set_size(o, w, h);
  lv_obj_set_style_radius(o, radius, 0);
  lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
  lv_obj_set_style_bg_opa(o, opa, 0);
  return o;
}

static lv_obj_t* g_small = nullptr;
static void build() {
  lv_obj_t* screen = lv_obj_create(nullptr);
  lv_obj_remove_style_all(screen);
  lv_obj_set_style_bg_color(screen, lv_color_hex(0x0B0D10), 0);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
  for (int i = 0; i < 9; ++i) {
    lv_obj_t* card = box(screen, 13 + (i % 3) * 248, 7 + (i / 3) * 138, 236, 126, 31, 0x1A1A1A + i * 0x0A0B0C, LV_OPA_COVER);
    lv_obj_add_event_cb(card, count_draw, LV_EVENT_DRAW_MAIN, nullptr);
    lv_obj_set_style_outline_width(card, 1, 0);
    lv_obj_set_style_outline_pad(card, -1, 0);
    lv_obj_set_style_outline_color(card, lv_color_hex(0x2E2E2E), 0);
    lv_obj_set_style_outline_opa(card, LV_OPA_COVER, 0);
    if (i == 4) {
      lv_obj_set_style_shadow_width(card, 26, 0);
      lv_obj_set_style_shadow_color(card, lv_color_hex(0x00E0FF), 0);
      lv_obj_set_style_shadow_opa(card, 140, 0);
    }
    lv_obj_t* disc = box(card, 12, 13, 64, 64, LV_RADIUS_CIRCLE, 0xF0E0D0, 60);
    lv_obj_t* label = lv_label_create(card);
    lv_obj_set_style_text_font(label, &ui_font_20, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(0xF2F2F2), 0);
    lv_label_set_text_fmt(label, "Wohnzimmer %d\n%d.%d W", i, 100 + i * 37, i);
    lv_obj_set_pos(label, 84, 30 + (i % 2) * 9);
    if (i == 2) {  // drawn by LVGL through a layer of its own
      lv_obj_t* clip = box(card, 150, 60, 70, 60, 20, 0x3040A0, LV_OPA_COVER);
      lv_obj_set_style_clip_corner(clip, true, 0);
      box(clip, 0, 0, 40, 60, 0, 0xE09020, LV_OPA_COVER);
    }
    if (i == 6) lv_obj_set_style_transform_rotation(label, 300, 0);
    if (i == 7) g_small = disc;
    if (i % 2) {
      rounded_corners::attach(card);
      rounded_corners::attach(disc);
    }
  }
  // An opaque box over the full width hides what lies under its rows.
  box(screen, 0, 330, W, 90, 24, 0x203028, LV_OPA_COVER);
  lv_obj_t* old = lv_screen_active();
  lv_screen_load(screen);
  if (old) lv_obj_delete(old);
}

static std::vector<uint16_t> render(lv_obj_t* obj = nullptr) {
  if (!obj) std::fill(g_screen.begin(), g_screen.end(), 0xF81F);
  g_card_draws = g_flushes = g_started = g_last = 0;
  lv_obj_invalidate(obj ? obj : lv_screen_active());
  lv_refr_now(nullptr);
  return g_screen;
}
static unsigned diff(const std::vector<uint16_t>& a, const std::vector<uint16_t>& b) {
  unsigned n = 0;
  for (size_t i = 0; i < a.size(); ++i) n += a[i] != b[i];
  return n;
}
static bool g_block = false;
static bool blocked() { return g_block; }

int main() {
  lv_init();
  lv_display_t* display = lv_display_create(W, H);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  const size_t bytes = W * kBand * 2;
  lv_display_set_buffers(display, g_bands[0], nullptr, bytes, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, flush);
  display_flush_gate::set_backend({fake_begin, fake_done, fake_finish});
  display_flush_gate::install_dispatch();
  frame_list::attach(display);
  build();

  const std::vector<uint16_t> own = render();  // no bands set: LVGL's own way
  const int own_draws = g_card_draws, own_frames = frame_list::stats().frames;

  frame_list::set_bands(g_bands[0], nullptr, bytes);
  const std::vector<uint16_t> one = render();
  const int one_draws = g_card_draws, one_flushes = g_flushes, one_last = g_last;
  const uint32_t kept_out = frame_list::stats().kept_out;

  frame_list::set_bands(g_bands[0], g_bands[1], bytes);
  const std::vector<uint16_t> two = render();
  const int two_started = g_started, two_last = g_last;
  const bool restored = display->buf_1->data == reinterpret_cast<uint8_t*>(g_bands[0]) && display->buf_1->data_size == bytes;

  // Two changed areas in one frame, then a frame that fits one band.
  lv_obj_invalidate(lv_obj_get_child(lv_screen_active(), 0));
  const std::vector<uint16_t> parts = render(lv_obj_get_child(lv_screen_active(), 5));
  const uint32_t frames = frame_list::stats().frames;
  lv_area_t strip = {100, 100, 300, 110};
  lv_obj_invalidate_area(lv_screen_active(), &strip);
  lv_refr_now(nullptr);
  const bool small_own = frame_list::stats().frames == frames;

  frame_list::set_blocked(blocked);
  g_block = true;
  const std::vector<uint16_t> held = render();
  const bool block_own = frame_list::stats().frames == frames;
  g_block = false;

  // Areas of every height: the bands share the rows, so none is left with a
  // few (the P4's PPA turns none below 8 rows), and each pixel comes once.
  unsigned height_diffs = 0;
  int thinnest = H;
  for (int rows = kBand + 1; rows <= 300; ++rows) {
    lv_area_t area = {20, 7, W - 9, 7 + rows - 1};
    for (int y = area.y1; y <= area.y2; ++y) std::fill(&g_screen[y * W + area.x1], &g_screen[y * W + area.x2 + 1], 0xF81F);
    g_thinnest = H;
    lv_obj_invalidate_area(lv_screen_active(), &area);
    lv_refr_now(nullptr);
    height_diffs += diff(own, g_screen) != 0;
    thinnest = std::min(thinnest, g_thinnest);
  }

  printf("{\"ownDraws\":%d,\"ownFrames\":%d,\"oneDiffs\":%u,\"oneDraws\":%d,\"oneFlushes\":%d,\"oneLast\":%d,"
         "\"keptOut\":%u,\"twoDiffs\":%u,\"twoStarted\":%d,\"twoLast\":%d,\"restored\":%d,\"partDiffs\":%u,"
         "\"smallOwn\":%d,\"blockOwn\":%d,\"heldDiffs\":%u,\"pending\":%d,\"heightDiffs\":%u,\"thinnest\":%d}\n",
         own_draws, own_frames, diff(own, one), one_draws, one_flushes, one_last, static_cast<unsigned>(kept_out),
         diff(own, two), two_started, two_last, restored ? 1 : 0, diff(own, parts), small_own ? 1 : 0,
         block_own ? 1 : 0, diff(own, held), display_flush_gate::g_pending ? 1 : 0, height_diffs, thinnest);
  return 0;
}
`;

const out = path.join(root, 'build/tests/frame-list');
fs.mkdirSync(out, {recursive: true});
const source = path.join(out, 'test.cpp');
fs.writeFileSync(source, cpp);
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
let result = spawnSync(host.cxx, [...host.flags, '-std=c++17', '-O1', '-w', source,
  ...['src/core/display/display_flush_gate.cpp', 'src/core/display/frame_list.cpp', 'src/ui/shared/rounded_corners.cpp',
    'src/ui/shared/kept_shadow.cpp'].map(f => path.join(root, f)),
  host.archive, '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8', timeout: 60000});
assert.equal(result.status, 0, result.stdout + result.stderr);
const run = JSON.parse(result.stdout.trim().split('\n').at(-1));
const shown = JSON.stringify(run);
const bands = Math.ceil(420 / 28);
assert.equal(run.ownFrames, 0, 'without bands LVGL draws its own way');
assert.ok(run.ownDraws >= 9 * 4, `LVGL draws a card once per band it crosses ${shown}`);
assert.equal(run.oneDraws, 9, `from the list every card is drawn once ${shown}`);
assert.equal(run.oneDiffs, 0, `one band: every pixel as LVGL draws it ${shown}`);
assert.equal(run.oneFlushes, bands, 'one flush per band, none for the whole area');
assert.equal(run.oneLast, 1, 'only the last band is the frame\'s last');
assert.ok(run.keptOut > 0, `what an opaque box hides is left out ${shown}`);
assert.equal(run.twoDiffs, 0, `two bands with copies under way: every pixel equal ${shown}`);
assert.equal(run.twoStarted, bands - 1, 'every band but the last copied in the background');
assert.equal(run.twoLast, 1);
assert.equal(run.restored, 1, 'LVGL has its draw buffer back after the frame');
assert.equal(run.partDiffs, 0, `two changed areas: every pixel equal ${shown}`);
assert.equal(run.smallOwn, 1, 'a frame that fits one band stays with LVGL');
assert.equal(run.blockOwn, 1, 'a blocked frame stays with LVGL');
assert.equal(run.heldDiffs, 0, shown);
assert.equal(run.heightDiffs, 0, `areas of every height: every pixel equal ${shown}`);
assert.ok(run.thinnest >= 28 / 2, `no band with a few rows ${shown}`);
assert.equal(run.pending, 0, 'a frame ends with every copy done');
console.log(`PASS: one walk per frame, every pixel as LVGL's bands ${shown}`);
