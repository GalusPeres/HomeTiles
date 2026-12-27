// The scenes a scrolled list goes through on real LVGL, against any panel side:
// a plain one (tests/ui/test-list-glide-lvgl.mjs) and the drivers' own
// (tests/devices/test-list-ring-lvgl.mjs). After every frame the screen put
// together from the framebuffer and the list's memory has to be what LVGL draws
// when it draws everything.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';

const head = String.raw`
#include <lvgl.h>
#include <lvgl_private.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <chrono>
#include <thread>
#include <vector>
#include "Arduino.h"
#include "src/core/display/area_hook.h"
#include "src/core/display/display_flush_gate.h"
#include "src/devices/common/display_slide.h"
#include "src/devices/common/list_ring.h"
#include "src/ui/shared/drag_frames.h"
#include "src/ui/shared/list_glide.h"

constexpr int W = 480, H = 400, kBand = 28;
uint32_t g_ms = 1000;
uint32_t millis() { return g_ms; }
uint32_t micros() { return g_ms * 1000; }
void delay(uint32_t ms) {
  g_ms += ms;
  std::this_thread::sleep_for(std::chrono::milliseconds(1));  // a driver's task has its own time
}
SerialStub Serial;

std::vector<uint16_t> g_screen(W * H);
// What the engine says of itself (list-glide-host.mjs).
bool g_on = false, g_shown = false, g_refuse = false;
int32_t g_top = 0;
uint64_t g_written = 0, g_screen_written = 0;
unsigned g_outside = 0, g_over = 0, g_begun = 0;
int32_t g_ring_rows = 0;
display_slide::ListWindow g_taken;  // as the driver took it
bool engine_begin(PageWay, int32_t, int32_t, uint16_t, uint16_t);
std::vector<uint16_t> on_glass();
std::vector<uint16_t> truth(lv_display_t* display);
extern lv_display_t* g_display;
`;

const tail = String.raw`void flush_cb(lv_display_t* display, const lv_area_t* area, uint8_t* pixels) {
  display_flush_gate::settle();
  if (list_glide::flush(*area, pixels, lv_display_flush_is_last(display))) { lv_display_flush_ready(display); return; }
  const int w = lv_area_get_width(area);
  g_screen_written += uint64_t(w) * lv_area_get_height(area);
  for (int y = area->y1; y <= area->y2; ++y) std::memcpy(&g_screen[size_t(y) * W + area->x1], reinterpret_cast<uint16_t*>(pixels) + size_t(y - area->y1) * w, size_t(w) * 2);
  lv_display_flush_ready(display);
}

// What LVGL draws when it draws everything: into another picture, the display
// and what is marked stay as they are.
std::vector<uint16_t> truth(lv_display_t* display) {
  std::vector<uint16_t> all(W * H);
  lv_obj_t* const layers[] = {lv_display_get_screen_active(display), lv_layer_top(), lv_layer_sys()};
  // As lv_snapshot does it, but both into one picture, one after the other.
  static lv_draw_buf_t* page = lv_draw_buf_create(W, H, LV_COLOR_FORMAT_RGB565, 0);
  lv_draw_buf_clear(page, nullptr);
  lv_layer_t layer;
  lv_layer_init(&layer);
  layer.draw_buf = page;
  layer.display = display;
  layer.color_format = LV_COLOR_FORMAT_RGB565;
  layer.buf_area = {0, 0, W - 1, H - 1};
  layer._clip_area = layer.buf_area;
  layer.phy_clip_area = layer.buf_area;
  lv_display_t* const before = lv_refr_get_disp_refreshing();
  lv_refr_set_disp_refreshing(display);
  lv_layer_t* const head = display->layer_head;
  display->layer_head = &layer;
  for (lv_obj_t* obj : layers) lv_obj_redraw(&layer, obj);
  layer.all_tasks_added = true;
  while (layer.draw_task_head) lv_draw_dispatch();
  display->layer_head = head;
  lv_refr_set_disp_refreshing(before);
  for (int y = 0; y < H; ++y) std::memcpy(&all[size_t(y) * W], page->data + size_t(y) * page->header.stride, W * 2);
  return all;
}

// ---- A page like Settings > Display, and a card with a list over it ----------
lv_obj_t* g_values[40];
int g_value_count = 0;
lv_obj_t* plain_box(lv_obj_t* parent) {
  lv_obj_t* box = lv_obj_create(parent);
  lv_obj_remove_style_all(box);
  return box;
}
void fill_list(lv_obj_t* list, int groups, uint32_t color) {
  lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(list, 10, 0);
  for (int g = 0; g < groups; ++g) {
    lv_obj_t* card = plain_box(list);
    lv_obj_set_size(card, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(card, lv_color_hex(color), 0);
    lv_obj_set_style_radius(card, 18, 0);
    lv_obj_set_style_border_width(card, 1, 0);
    lv_obj_set_style_border_color(card, lv_color_hex(0x445566), 0);
    lv_obj_set_style_pad_all(card, 11, 0);
    for (int r = 0; r < 2 + g % 3; ++r) {
      lv_obj_t* row = plain_box(card);
      lv_obj_set_size(row, lv_pct(100), 47);
      lv_obj_t* name = lv_label_create(row);
      lv_label_set_text_fmt(name, "Row %d of group %d", r, g);
      lv_obj_align(name, LV_ALIGN_LEFT_MID, 0, 0);
      lv_obj_t* bar = lv_bar_create(row);
      lv_obj_set_size(bar, 120, 30);
      lv_obj_set_style_radius(bar, 15, 0);
      lv_bar_set_value(bar, 20 + (g * 17 + r * 31) % 70, LV_ANIM_OFF);
      lv_obj_align(bar, LV_ALIGN_RIGHT_MID, -70, 0);
      lv_obj_t* value = lv_label_create(row);
      lv_label_set_text_fmt(value, "%d %%", g * 10 + r);
      lv_obj_align(value, LV_ALIGN_RIGHT_MID, 0, 0);
      if (g_value_count < 40) g_values[g_value_count++] = value;
    }
  }
}
lv_obj_t* scrolling(lv_obj_t* parent, int x, int y, int w, int h) {
  lv_obj_t* list = plain_box(parent);
  lv_obj_set_pos(list, x, y);
  lv_obj_set_size(list, w, h);
  lv_obj_add_flag(list, lv_obj_flag_t(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_OFF);
  return list;
}

// ---- The finger ---------------------------------------------------------------
bool g_down = false;
lv_point_t g_finger = {0, 0};
void read_cb(lv_indev_t*, lv_indev_data_t* data) {
  data->state = g_down ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
  int32_t x = g_finger.x, y = g_finger.y;
  if (g_down) drag_frames::touched(x, y);
  else drag_frames::released();
  data->point = {x, y};
}

lv_display_t* g_display = nullptr;
struct Seen { unsigned frames = 0, wrong = 0, moved = 0; uint64_t list_pixels = 0; };
Seen g_seen;
int g_first_wrong[3] = {-1, -1, -1};
void run(int ms) {
  for (const uint32_t until = g_ms + ms; int32_t(until - g_ms) > 0;) {
    ++g_ms;
    const uint64_t before = g_written + g_screen_written;
    const int32_t top = g_top;
    lv_timer_handler();
    if (g_written + g_screen_written == before && g_top == top) continue;
    if (g_display->inv_p) continue;  // marked by the frame itself
    ++g_seen.frames;
    if (g_on && g_shown) ++g_seen.moved;
    const auto want = truth(g_display);
    const auto got = on_glass();
    if (got != want) {
      if (!g_seen.wrong) for (int i = 0; i < W * H; ++i) if (got[i] != want[i]) { g_first_wrong[0] = i % W; g_first_wrong[1] = i / W; g_first_wrong[2] = g_seen.frames; break; }
      ++g_seen.wrong;
    }
  }
}
// A drag of so many pixels in so many steps, and what goes on after it.
void drag(int x, int y, int dy, int steps, int every_ms, bool change = false) {
  g_finger = {x, y};
  g_down = true;
  run(40);
  for (int i = 1; i <= steps; ++i) {
    g_finger.y = y + dy * i / steps;
    if (change && i % 3 == 0) lv_label_set_text_fmt(g_values[std::rand() % g_value_count], "%d %%", std::rand() % 1000);
    run(every_ms);
  }
  g_down = false;
}
void report(const char* name, bool last = false) {
  std::printf("\"%s\":{\"frames\":%u,\"moved\":%u,\"wrong\":%u,\"x\":%d,\"y\":%d,\"at\":%d,\"begun\":%u,\"active\":%d,\"list\":%llu,\"screen\":%llu,\"over\":%u,\"outside\":%u}%s",
              name, g_seen.frames, g_seen.moved, g_seen.wrong, g_first_wrong[0], g_first_wrong[1], g_first_wrong[2], g_begun, list_glide::active(),
              (unsigned long long)g_written, (unsigned long long)g_screen_written, g_over, g_outside, last ? "" : ",");
  g_seen = Seen();
  g_first_wrong[0] = g_first_wrong[1] = g_first_wrong[2] = -1;
  g_begun = g_over = g_outside = 0;
  g_written = g_screen_written = 0;
}

int main() {
  lv_init();
  lv_tick_set_cb([]() -> uint32_t { return g_ms; });
  g_display = lv_display_create(W, H);
  lv_display_set_color_format(g_display, LV_COLOR_FORMAT_RGB565);
  static uint8_t band[W * kBand * 2 + 64] __attribute__((aligned(64)));
  lv_display_set_buffers(g_display, band, nullptr, W * kBand * 2, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(g_display, flush_cb);
  lv_indev_t* input = lv_indev_create();
  lv_indev_set_type(input, LV_INDEV_TYPE_POINTER);
  lv_indev_set_read_cb(input, read_cb);
  lv_display_add_event_cb(g_display, [](lv_event_t* e) { area_hook::marking(lv_event_get_param(e)); }, LV_EVENT_INVALIDATE_AREA, nullptr);
  list_glide::init(g_display, input);
  drag_frames::init(g_display);

  lv_obj_t* screen = lv_screen_active();
  lv_obj_set_style_bg_color(screen, lv_color_hex(0x000000), 0);
  lv_obj_remove_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
  // The light theme's screen corners (UIManager::applyScreenCorners()): over
  // every list that reaches into one, but not over what it shows (V2 b11).
  constexpr int32_t box = 40;
  lv_obj_t* corners[4];
  for (int i = 0; i < 4; ++i) {
    constexpr lv_align_t kCorners[4] = {LV_ALIGN_TOP_LEFT, LV_ALIGN_TOP_RIGHT, LV_ALIGN_BOTTOM_LEFT, LV_ALIGN_BOTTOM_RIGHT};
    corners[i] = plain_box(lv_layer_sys());
    lv_obj_set_size(corners[i], box, box);
    lv_obj_align(corners[i], kCorners[i], 0, 0);
    lv_obj_remove_flag(corners[i], lv_obj_flag_t(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_SCROLLABLE));
    lv_obj_t* ring = plain_box(corners[i]);
    lv_obj_set_size(ring, 3 * box, 3 * box);
    lv_obj_set_pos(ring, (i & 1) ? -2 * box : 0, (i & 2) ? -2 * box : 0);
    lv_obj_remove_flag(ring, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_style_radius(ring, 26, 0);
    lv_obj_set_style_outline_width(ring, box, 0);
    lv_obj_set_style_outline_color(ring, lv_color_hex(0xFF00FF), 0);
    lv_obj_set_style_outline_opa(ring, LV_OPA_COVER, 0);
  }
  // And the test builds' probes, which listen on LVGL's layers and on the screen
  // (tile_frame_probe.cpp).
  for (lv_obj_t* obj : {lv_layer_top(), lv_layer_sys(), screen}) {
    lv_obj_add_event_cb(obj, [](lv_event_t*) {}, LV_EVENT_DRAW_MAIN_BEGIN, nullptr);
    lv_obj_add_event_cb(obj, [](lv_event_t*) {}, LV_EVENT_DRAW_POST_END, nullptr);
  }
  // A popup that is closed leaves its clear holder on the layer.
  lv_obj_t* holder = plain_box(lv_layer_top());
  lv_obj_set_size(holder, W, H);
  lv_obj_add_event_cb(holder, [](lv_event_t*) {}, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* closed = lv_label_create(holder);
  lv_obj_set_pos(closed, 200, 150);
  lv_obj_add_flag(closed, LV_OBJ_FLAG_HIDDEN);
  lv_obj_remove_flag(holder, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t* head = lv_label_create(screen);
  lv_label_set_text(head, "Settings");
  lv_obj_t* side = plain_box(screen);
  lv_obj_set_size(side, 100, 300);
  lv_obj_set_pos(side, 8, 70);
  lv_obj_set_style_bg_opa(side, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(side, lv_color_hex(0x223344), 0);
  lv_obj_set_style_radius(side, 18, 0);
  // Beside something else, at odd places: its edges lie on no whole four.
  lv_obj_t* list = scrolling(screen, 119, 67, 352, 326);
  fill_list(list, 6, 0x243A5A);
  std::srand(5);
  run(100);

  // Without the panel's help every frame draws the whole list.
  drag(300, 330, -200, 20, 16);
  run(600);
  lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
  run(100);
  report("asBefore");

  static display_slide::Engine engine;
  engine.ready = [](PageWay) { return !g_on; };
  engine.begin = engine_begin;
  engine.end = [](bool) { g_on = false; };
  engine.active = [] { return g_on; };
  engine.lists = true;
  display_slide::use(engine);
  list_glide::allow(true);

  drag(300, 330, -200, 20, 16);
  run(600);
  lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
  run(100);
  report("moved");

  // Slow, quick, a flick, beyond both ends, with values that change, and a new
  // finger while it still glides.
  for (int round = 0; round < 6; ++round) {
    drag(300, 330, -37, 37, 15, true);
    run(round % 2 ? 300 : 30);
    drag(260, 350, -260, 6, 9, true);
    run(round % 3 ? 900 : 60);
    drag(300, 100, 250, 5, 11, true);
    run(round % 2 ? 1500 : 45);
    drag(200, 110, 60 + std::rand() % 200, 9, 17, true);
    run(400);
  }
  report("everything");

  // Something lies over it for a while, then the list is another size, then it
  // is gone while the finger moves it.
  drag(300, 330, -60, 6, 16);
  g_down = true;
  lv_obj_t* note = lv_label_create(screen);
  lv_label_set_text(note, "A message over the list");
  lv_obj_set_pos(note, 200, 180);
  for (int i = 0; i < 12; ++i) { g_finger.y -= 6; run(16); }
  lv_obj_delete(note);
  for (int i = 0; i < 6; ++i) { g_finger.y += 5; run(16); }
  lv_obj_set_height(list, 280);
  for (int i = 0; i < 6; ++i) { g_finger.y += 5; run(16); }
  lv_obj_set_height(list, 326);
  for (int i = 0; i < 6; ++i) { g_finger.y += 5; run(16); }
  g_down = false;
  run(700);
  report("disturbed");

  // A swipe wants the panel while the list just came to rest.
  drag(300, 330, -100, 10, 16);
  run(30);
  const bool let_go = list_glide::active() && display_slide::ready(PageWay::FromRight);
  // At once: the screen, which LVGL has just drawn, is what shows.
  const bool right = on_glass() == g_screen && g_screen == truth(g_display) && !list_glide::active();
  run(500);
  report("letGo");

  // The panel is taken away in the middle.
  drag(300, 200, -60, 8, 16);
  g_down = true;
  g_on = false;
  run(40);
  g_refuse = true;
  for (int i = 0; i < 5; ++i) { g_finger.y -= 6; run(16); }
  g_down = false;
  run(500);
  g_refuse = false;
  report("taken");

  // In a card over the page, with a scrollbar, that reaches from side to side
  // but for the card's own margin.
  lv_obj_t* card = plain_box(lv_layer_top());
  lv_obj_set_pos(card, 13, 11);
  lv_obj_set_size(card, W - 26, H - 22);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_color(card, lv_color_hex(0x303840), 0);
  lv_obj_set_style_radius(card, 24, 0);
  lv_obj_t* in_card = scrolling(card, 17, 50, W - 26 - 30, H - 22 - 70);
  lv_obj_set_scrollbar_mode(in_card, LV_SCROLLBAR_MODE_ON);
  lv_obj_set_style_width(in_card, 6, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_opa(in_card, LV_OPA_COVER, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_color(in_card, lv_color_hex(0xFFCC00), LV_PART_SCROLLBAR);
  g_value_count = 0;
  fill_list(in_card, 5, 0x5A3A24);
  run(100);
  for (int round = 0; round < 3; ++round) {
    drag(300, 330, -150, 12, 16, true);
    run(500);
    drag(300, 130, 200, 7, 12, true);
    run(900);
  }
  report("card");
  // Over a picture or a gradient it is drawn as before.
  lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_VER, 0);
  lv_obj_set_style_bg_grad_color(card, lv_color_hex(0x000000), 0);
  run(50);
  drag(300, 330, -150, 12, 16, true);
  run(500);
  report("gradient");
  lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_NONE, 0);
  run(50);
  // Deleted under the finger.
  drag(300, 330, -80, 8, 16);
  g_down = true;
  lv_obj_delete(card);
  g_value_count = 0;
  run(60);
  g_down = false;
  run(300);
  report("deleted");

  // With the corners a list alone on the page is one from side to side, but not
  // the screen's whole rows: they lie over those.
  lv_obj_add_flag(side, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_pos(list, 8, 67);
  lv_obj_set_size(list, W - 16, 326);
  run(50);
  drag(300, 330, -150, 12, 16);
  const int cornered = g_taken.w;
  run(700);
  report("corners");
  for (lv_obj_t* corner : corners) lv_obj_add_flag(corner, LV_OBJ_FLAG_HIDDEN);
  // The page's list alone from side to side: whole rows for the panel.
  lv_obj_delete(side);
  lv_obj_set_pos(list, 8, 67);
  lv_obj_set_size(list, W - 16, 326);
  run(50);
  drag(300, 330, -150, 12, 16);
  const int wide = g_taken.w;
  run(600);
  // A memory with hardly more rows than the window: a flick waits.
  g_ring_rows = 356;
  drag(300, 330, -250, 5, 9);
  run(1500);
  report("wide");
  std::printf("\"let_go\":%d,\"right\":%d,\"wide_window\":%d,\"cornered\":%d}\n", let_go, right, wide, cornered);
  return 0;
}
`;

const arduino = String.raw`#pragma once
#include <cstdint>
#include <cstdarg>
#include <cstdio>
uint32_t millis();
uint32_t micros();
void delay(uint32_t ms);
struct SerialStub {
  void printf(const char* format, ...) { va_list a; va_start(a, format); vfprintf(stderr, format, a); va_end(a); }
  void println(const char* text) { fprintf(stderr, "%s\n", text); }
};
extern SerialStub Serial;
`;

// `engine`: C++ with engine_begin() and on_glass(). `files`: headers that stand
// for the board's. The scenes' numbers by name.
export function runListGlide(root, host, {name, engine, files = {}, sources = [], defines = []}) {
  const out = path.join(root, 'build/tests/list-glide', name);
  fs.rmSync(out, {recursive: true, force: true});
  for (const [file, text] of Object.entries({'Arduino.h': arduino, 'sdkconfig.h': '#pragma once\n', ...files, 'test.cpp': head + engine + tail})) {
    fs.mkdirSync(path.dirname(path.join(out, file)), {recursive: true});
    fs.writeFileSync(path.join(out, file), text);
  }
  const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
  let result = spawnSync(host.cxx, [...defines.map(d => `-D${d}`), '-I', out, ...host.flags, '-std=c++17', '-O1', '-w', '-DHOMETILES_TEST_BETA=1', path.join(out, 'test.cpp'),
    ...['src/ui/shared/list_glide.cpp', 'src/ui/shared/drag_frames.cpp', 'src/core/display/display_flush_gate.cpp', ...sources].map(f => path.join(root, f)),
    host.archive, ...(process.platform === 'win32' ? [] : ['-lpthread']), '-o', binary], {encoding: 'utf8'});
  assert.equal(result.status, 0, result.stdout + result.stderr);
  result = spawnSync(binary, [], {encoding: 'utf8', timeout: 100000});
  if (process.env.SHOW) console.log(result.stderr);
  assert.equal(result.status, 0, `${name}: ${result.status} ${result.stdout}${result.stderr}`);
  const all = JSON.parse('{' + result.stdout.trim());
  if (process.env.SHOW) console.log(JSON.stringify(all));
  for (const [scene, part] of Object.entries(all)) {
    if (typeof part !== 'object') continue;
    assert.equal(part.wrong, 0, `${name}, ${scene}: every pixel as LVGL draws it ${JSON.stringify(part)}\n${result.stderr}`);
    assert.equal(part.outside, 0, `${name}, ${scene}`);
    assert.equal(part.active, 0, `${name}, ${scene}: at rest the screen has its list again`);
  }
  for (const scene of ['moved', 'everything', 'card', 'corners', 'wide']) {
    const part = all[scene];
    assert.ok(part.begun && part.moved > part.frames * 0.6, `${name}, ${scene}: the panel moves it ${JSON.stringify(part)}`);
  }
  assert.equal(all.gradient.begun, 0, 'over a gradient LVGL draws it');
  assert.equal(all.cornered, 464, 'the screen corners stay where they are');
  assert.ok(all.let_go && all.right, `${name}: a swipe gets the panel at once, with the list in its place`);
  return all;
}
export const framesOf = all => Object.values(all).reduce((sum, part) => sum + (part.frames || 0), 0);
