// The first and the last page give way like a rubber band (user 2026-12-24:
// "wenn das Ende erreicht wird ... soll wirklich so eine Art Gummiband sein").
// The real page_slide.cpp and the real motion on real LVGL: the page goes a
// little with the finger, less and less, and springs back. What changes on the
// screen meanwhile is drawn into the page on show and moves along with it. In
// b45 it went into the other framebuffer, whose right rim is the strip that
// shows: a pressed weather tile and a graph came up at the left (user, 4B).
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

// Before Home and behind the last page, nowhere else, and only while pages go
// with the finger.
const manager = read('src/ui/ui_manager.cpp');
assert.match(manager, /if \(number < 0 \|\| number > count\) return startGiveWay\(input, step > 0 \? PageWay::FromRight : PageWay::FromLeft, released\);/);
const from = manager.indexOf('bool UIManager::startGiveWay(');
const give = manager.slice(from, manager.indexOf('\n}\n', from));
assert.match(give, /!display_slide::available\(\) \|\| !configManager\.getConfig\(\)\.page_slide/);
assert.match(give, /active_tab_index != 0 \|\| access_over_popup \|\| page_preview::is_open\(\) \|\| tiles_folder_switch_pending\(\)/);
// Whoever ends it, a camera or a flash write: the page on show stays, and the
// UI goes on in its framebuffer. In every driver.
const drivers = ['src/devices/common/p4_dsi_camera_presenter.cpp', 'src/devices/common/rgb_sliding_display.h', 'src/devices/waveshare_4b/dsi_display.cpp',
  'src/devices/m5stacks_tab5/device_m5stacks_tab5.cpp', 'src/devices/waveshare_s3_touch_lcd_7/device_waveshare_s3_touch_lcd_7.cpp',
  'src/devices/waveshare_s3_touch_lcd_7b/device_waveshare_s3_touch_lcd_7b.cpp',
  'src/devices/btt_panda_touch/device_btt_panda_touch.cpp'];
for (const file of drivers) assert.match(read(file), /display_slide::only_pulled\(\)/, file);
const inShown = /Without a page that comes the UI goes on in the one on show[\s\S]{0,120}display_slide::only_pulled\(\)/;
for (const file of drivers) assert.match(read(file), inShown, `${file} draws into the page on show`);
assert.doesNotMatch(read('src/ui/navigation/page_slide.cpp'), /lv_timer_set_period|LV_EVENT_RENDER_START/, 'and LVGL never waits for it');

const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: the rubber band needs the LVGL host build (source checks passed)');
  process.exit(0);
}
const out = path.join(root, 'build/tests/page-gives-way');
fs.rmSync(out, {recursive: true, force: true});
const stubs = {
  'sdkconfig.h': '#pragma once\n',
  'Arduino.h': `#pragma once
#include <cstdint>
#include <cstdio>
#include <cstring>
struct FakeSerial { template <typename... Args> void printf(const char*, Args...) {} void println(const char*) {} };
inline FakeSerial Serial;
uint32_t millis(); uint32_t micros(); inline void delay(uint32_t) {}
`,
  'src/core/config/config_manager.h': '#pragma once\nstruct ConfigManager { struct Config { bool page_slide = true; }; const Config& getConfig() const { static Config config; return config; } };\ninline ConfigManager configManager;\n',
  'src/core/hardware/board_hal.h': '#pragma once\n#include <cstdint>\nnamespace BoardHAL { inline uint8_t getBrightness() { return 90; } inline void setBrightness(uint8_t) {} }\n',
  'src/devices/page_slide_select.h': '#pragma once\n#define DEVICE_PAGE_SLIDE\n',
  'src/core/display/display_manager.h': '#pragma once\n#include <cstdint>\nstruct DisplayManager { static bool readTouch(int16_t&, int16_t&) { return false; } };\n',
  'src/tiles/config/grid_layout.h': '#pragma once\n#define GRID_PAD_TOP 128\nnamespace grid_layout { inline bool head_bar() { return true; } inline int screen_w() { return 1280; } inline int screen_h() { return 800; } }\n',
  'src/tiles/config/tile_config.h': '#pragma once\n#include <cstdint>\nstruct TileConfig { uint16_t getActiveFolderId() const { return 7; } };\ninline TileConfig tileConfig;\n',
  'src/ui/shared/list_glide.h': '#pragma once\nnamespace list_glide { inline void allow(bool) {} }\n',
  'src/ui/shared/touch_rules.h': '#pragma once\nnamespace touch_rules { constexpr int kSwipeDistance = 96; }\n',
  'src/ui/shared/ui_surface_style.h': '#pragma once\n#include <lvgl.h>\nnamespace ui_surface_style { inline lv_color_t frame_line_for(lv_color_t c) { return c; } }\n',
  'src/ui/shared/ui_theme.h': '#pragma once\n#include <lvgl.h>\nnamespace ui_theme { inline lv_color_t card() { return lv_color_hex(0x1A1A1A); } }\n',
  'src/ui/tabs/tiles/tab_tiles_unified.h': '#pragma once\n#include <cstdint>\ninline int g_switches = 0;\ninline void tiles_switch_to_folder(uint16_t) { ++g_switches; }\ninline bool tiles_folder_switch_pending() { return false; }\ninline bool tiles_folder_ready(uint16_t) { return true; }\n',
  'test.cpp': String.raw`
#include <lvgl_private.h>
#include <vector>
#include "Arduino.h"
#include "src/devices/common/display_slide.h"
#include "src/ui/navigation/page_slide.h"
#include "src/ui/navigation/page_slide_motion.h"
#include "src/ui/tabs/tiles/tab_tiles_unified.h"
uint32_t now_us = 5000000;
uint32_t millis() { return now_us / 1000; }
uint32_t micros() { return now_us; }
page_slide::Motion motion;
bool sliding = false, ended_forward = false; int ends = 0, settles = 0;
std::vector<int> places;
int flushed = 0, flushed_while_pulled = 0;
bool e_ready(PageWay) { return !sliding; }
bool e_begin(PageWay, int32_t, int32_t strip, uint16_t, uint16_t) { motion.begin(1280, strip); sliding = true; places.clear(); return true; }
void e_follow(int32_t d, uint32_t us, bool alone) { if (alone) motion.go(d, us); else motion.follow(d, us); }
void e_open() { motion.open(); }
void e_settle(bool forward, int32_t speed) { ++settles; ended_forward = forward; motion.settle(forward, speed, now_us); }
bool e_settled() { return motion.settled(); }
void e_end(bool forward) { ++ends; sliding = false; ended_forward = forward; }
bool e_active() { return sliding; }
void e_report(uint32_t& a, uint32_t& b, uint32_t& c) { a = b = c = 0; }
lv_obj_t* label = nullptr;
// The panel's pictures, the loop and LVGL side by side.
void run(int ms) {
  for (int i = 0; i < ms; ++i) {
    now_us += 1000;
    if (sliding && now_us / 1000 % 16 == 0) places.push_back(motion.next(now_us));
    if (now_us / 1000 % 4 == 0) { page_slide::service(); lv_timer_handler(); }
  }
}
void finger(int x, int ms) { static int at = 0; const int from = at; for (int i = 8; i <= ms; i += 8) { run(8); page_slide::touch(true, from + (x - from) * i / ms, 40); } at = x; }
#define EXPECT(condition) do { if (!(condition)) { std::printf("line %d\n", __LINE__); return 1; } } while (0)
int main() {
  using page_slide::gives_way;
  // A quarter of the finger's way at first, as LVGL's lists, then less and less.
  EXPECT(gives_way(-50, 150) == 0 && gives_way(0, 150) == 0 && gives_way(40, 150) >= 8 && gives_way(40, 150) <= 10);
  for (int d = 1; d < 3000; ++d) EXPECT(gives_way(d, 150) >= gives_way(d - 1, 150) && gives_way(d, 150) < 150);
  lv_init(); lv_tick_set_cb([] { return now_us / 1000; });
  static uint16_t pixels[1280 * 800];
  auto* display = lv_display_create(1280, 800);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_RGB565);
  lv_display_set_buffers(display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t* a, uint8_t*) { const int n = lv_area_get_size(a); flushed += n; if (sliding) flushed_while_pulled += n; lv_display_flush_ready(d); });
  label = lv_label_create(lv_screen_active()); lv_label_set_text(label, "12:00"); run(100);
  const uint32_t usual = lv_display_get_refr_timer(display)->period;
  display_slide::use({e_ready, e_begin, e_follow, e_open, e_settle, e_settled, e_end, e_active, e_report, nullptr});
  page_slide::Pull pull;

  // Home, to the right: along with the finger, then back.
  finger(100, 8);
  EXPECT(page_slide::give_way(PageWay::FromLeft, {100, 40}, 30, {112, 40}, pull));
  EXPECT(display_slide::only_pulled() && page_slide::active() && page_slide::holds_touch());
  finger(112, 8); flushed = 0;
  lv_label_set_text(label, "12:01");
  finger(500, 300); finger(500, 200);
  const int out_at = places.back();
  EXPECT(out_at > 55 && out_at < 70 && settles == 0);
  for (size_t i = 1; i < places.size(); ++i) EXPECT(places[i] <= 150 && places[i] >= places[i - 1] - 2);
  EXPECT(flushed > 0 && flushed < 1280 * 100 && flushed_while_pulled == flushed);  // the clock, at once
  page_slide::touch(false, 0, 0);
  EXPECT(!page_slide::holds_touch());  // a tap now meets the page that shows
  places.clear(); run(110);
  EXPECT(settles == 1 && !ended_forward && ends == 0 && places.size() >= 5 && places.back() < out_at / 2);
  for (size_t i = 1; i < places.size(); ++i) EXPECT(places[i] <= places[i - 1]);
  run(150);
  EXPECT(ends == 1 && !page_slide::active() && g_switches == 0);
  run(60);
  EXPECT(flushed < 1280 * 100);  // nothing is drawn anew
  EXPECT(lv_display_get_refr_timer(display)->period == usual);

  // The last page, a quick flick: it goes out by itself before it comes back.
  finger(900, 8);
  EXPECT(page_slide::give_way(PageWay::FromRight, {900, 40}, 20, {880, 40}, pull));
  finger(900, 0); page_slide::touch(true, 860, 40); run(8); page_slide::touch(true, 820, 40); run(8); page_slide::touch(false, 0, 0);
  run(60); EXPECT(settles == 1);
  run(20); EXPECT(settles == 2);
  int most = 0; for (int p : places) most = p > most ? p : most;
  EXPECT(most >= 15 && most < 150);
  // The next swipe does not wait for the end of it.
  EXPECT(page_slide::active() && page_slide::give_way(PageWay::FromRight, {900, 40}, 20, {880, 40}, pull) && ends == 2);
  // Held for long, with a new time again and again.
  flushed = 0;
  for (int i = 0; i < 4; ++i) { lv_label_set_text(label, i % 2 ? "12:02" : "12:03"); finger(700, 600); }
  EXPECT(flushed_while_pulled > 0);
  page_slide::touch(false, 0, 0); flushed = 0; run(400);
  EXPECT(ends == 3 && flushed == 0);
  // Home Assistant opens another page meanwhile: not out of sight.
  finger(100, 8); EXPECT(page_slide::give_way(PageWay::FromLeft, {100, 40}, 30, {112, 40}, pull)); finger(200, 100);
  page_slide::before_draw();
  EXPECT(ends == 4 && !page_slide::active() && lv_display_get_refr_timer(display)->period == usual);
  // Something else took the framebuffers.
  EXPECT(page_slide::give_way(PageWay::FromLeft, {100, 40}, 30, {112, 40}, pull)); finger(200, 100);
  sliding = false; run(8);
  EXPECT(!page_slide::active() && lv_display_get_refr_timer(display)->period == usual);
  // A page beside another one on a panel that shows it from copies: nothing is
  // drawn into it while it moves, all of it once it stands, however often LVGL
  // or a lifted finger ask for a picture. One without copies is drawn at once.
  static bool copied; display_slide::Engine engine = {e_ready, e_begin, e_follow, e_open, e_settle, e_settled, e_end, e_active, e_report, nullptr};
  engine.still = [] { return copied && sliding; };
  display_slide::use(engine);
  for (bool still : {true, false}) for (bool forward : {true, false}) {
    copied = still;
    finger(900, 8); run(40);
    EXPECT(page_slide::begin(PageWay::FromRight, {900, 40}, 30, {880, 40}, pull, 1, false));
    finger(880, 8); page_slide::before_draw(); run(12); lv_refr_now(display); page_slide::drawn(); flushed = 0;
    for (int i = 0; i < 6; ++i) { lv_label_set_text(label, i % 2 ? "12:04" : "12:05"); lv_timer_ready(lv_display_get_refr_timer(display)); finger(forward ? 860 - i * 60 : 870, 60); }
    EXPECT(still ? flushed == 0 : flushed > 0);
    page_slide::touch(false, 0, 0); run(300);
    EXPECT(!page_slide::active() && ended_forward == forward);
    EXPECT(flushed > 0 && lv_display_get_refr_timer(display)->timer_cb == lv_display_refr_timer);
    flushed = 0; lv_label_set_text(label, "12:06"); run(60); EXPECT(flushed > 0);
  }
  std::puts("OK");
}
`,
};
for (const [name, text] of Object.entries(stubs)) {
  const file = path.join(out, name);
  fs.mkdirSync(path.dirname(file), {recursive: true});
  fs.writeFileSync(file, text);
}
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
let result = spawnSync(host.cxx, ['-I', out, ...host.flags, '-std=c++17', '-Wno-deprecated-declarations', path.join(out, 'test.cpp'),
  path.join(root, 'src/ui/navigation/page_slide.cpp'), host.archive, '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
assert.match(result.stdout, /^OK$/m);
console.log('The first and the last page give way and spring back, what changes meanwhile moves along: PASS');
