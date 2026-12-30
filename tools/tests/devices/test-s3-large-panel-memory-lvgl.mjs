// The ESP32-S3 boards with more pixels than 480x480 (8 MB PSRAM), found by the owner
// of a Waveshare 5B (PR #206). 1. A camera popup got no memory for its picture: the
// closed Sensor popup kept its graph's picture (240 KB), the closed Light popup its
// color field (260 KB). 2. A line of an older picture stood at the screensaver's edge
// after a pixel shift: the redraw of the hidden framebuffer went through the page,
// which is hidden under the screensaver, and LVGL dropped it. Every other board keeps
// what it did (user 2026-12-30). The delivered functions run here on real LVGL, built
// for each of these boards and for others.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {repoRoot} from '../../lib/admin-source.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const read = file => fs.readFileSync(path.join(repoRoot, file), 'utf8').replace(/\r\n/g, '\n');
const light = read('src/ui/popups/light/light_popup.cpp');
const sensor = read('src/ui/popups/sensor/sensor_popup.cpp');
const saver = read('src/ui/screensaver/image_screensaver.cpp');
const camera = read('src/ui/popups/camera/camera_popup.cpp');
const fn = (source, name) => {
  const found = cppFunctionDefinitions(source).filter(d => d.name === name);
  assert.equal(found.length, 1, name);
  return found[0].source;
};
const board = body => `#if defined(DEVICE_S3_LARGE_PANEL)\n${body}#endif\n`;

// Where they are called, each only on these boards.
assert.ok(camera.includes(`  hide_light_popup();\n${board('  light_popup_release_memory();\n')}`), 'a camera takes the color field, the Light popup closed first');
const visible = fn(sensor, 'set_sensor_popup_visible');
assert.ok(visible.includes(board('    release_graph_picture(ctx);\n')) &&
  visible.indexOf('release_graph_picture(ctx);') > visible.indexOf('lv_obj_add_flag(ctx->card, LV_OBJ_FLAG_HIDDEN);'), 'closed, then released');
assert.ok(fn(light, 'apply_mode_visibility').includes(board('    if (show_color && !ctx->color_field_ready) render_color_field(ctx);\n')), 'color mode draws the field again');
assert.equal(saver.match(/redraw_whole_frame\(\);/g)?.length, 2, 'a new picture and the pixel shift');
assert.ok(fn(saver, 'present_picture').includes('redraw_whole_frame();') &&
  fn(saver, 'global_screensaver_timer_cb').includes('if (atomic_redraw) redraw_whole_frame();'));

const host = await lvglHost(repoRoot);
if (!host) { console.log('SKIP: the S3 memory test needs clang/gcc and LVGL 9.6.0'); process.exit(0); }
const out = path.join(repoRoot, 'build/tests/s3-large-panel-memory');
fs.mkdirSync(out, {recursive: true});
const release = light.slice(light.indexOf('#if defined(DEVICE_S3_LARGE_PANEL)\n// Drawing the field'), light.indexOf('static void update_color_field_cursor('));
fs.writeFileSync(path.join(out, 'test.cpp'), `
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include "src/devices/s3_large_panel.h"
#include <lvgl.h>
#include <misc/cache/instance/lv_image_cache.h>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_INTERNAL 2
#define MALLOC_CAP_8BIT 4
static std::map<void*, size_t> g_blocks;
static size_t held() { size_t n = 0; for (auto& b : g_blocks) n += b.second; return n; }
static void* heap_caps_aligned_alloc(size_t, size_t bytes, int) { void* p = std::malloc(bytes); g_blocks[p] = bytes; return p; }
static void heap_caps_free(void* p) { if (!p) return; std::memset(p, 0xDD, g_blocks.at(p)); g_blocks.erase(p); std::free(p); }
static void expect(bool ok, const char* what) { if (!ok) { std::printf("FAILED: %s\\n", what); std::exit(1); } }
constexpr float kPi = 3.14159265f;
constexpr int kColorFieldWidth = 255, kColorFieldHeight = 255;
struct LightPopupContext { lv_obj_t* card; lv_obj_t* color_field_canvas; uint8_t* color_field_buf; uint32_t color_field_stride; bool color_field_ready; };
static LightPopupContext* g_light_popup_ctx = nullptr;
struct SensorPopupContext { uint16_t* area_pixels; size_t area_capacity; lv_image_dsc_t area_image; uint32_t area_key; };
${fn(light, 'ensure_color_field_buffer')}
${fn(light, 'render_color_field')}
${release}
${light.slice(light.lastIndexOf('#if defined(DEVICE_S3_LARGE_PANEL)\nvoid light_popup_release_memory()'))}
${fn(sensor, 'release_graph_picture')}
${read('src/devices/hidden_ui_frame.h').match(/inline void hidden_ui_frame_redraw_all\(\)[^\n]*/)[0]}
${fn(saver, 'redraw_whole_frame')}
static int64_t g_flushed = 0;
static uint8_t draw[1024 * 40 * 4];
static int64_t redraw() { g_flushed = 0; lv_refr_now(nullptr); return g_flushed; }
#if defined(EXPECT_LARGE) != defined(DEVICE_S3_LARGE_PANEL)
#error "the wrong boards"
#endif
int main() {
  lv_init();
  lv_display_t* d = lv_display_create(1024, 600);
  lv_display_set_buffers(d, draw, nullptr, sizeof(draw), LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(d, [](lv_display_t* x, const lv_area_t* a, uint8_t*) { g_flushed += lv_area_get_size(a); lv_display_flush_ready(x); });
  lv_obj_t* overlay = lv_obj_create(lv_layer_top());
  lv_obj_set_size(overlay, 1024, 600);
  redraw();
  // The page hidden under the screensaver, as hide_page_under_screensaver() leaves it.
  lv_obj_add_flag(lv_screen_active(), LV_OBJ_FLAG_HIDDEN);
  redraw();
  redraw_whole_frame();
  const int64_t drawn = redraw();
#if defined(DEVICE_S3_LARGE_PANEL)
  expect(drawn == 1024 * 600, "every pixel of the hidden framebuffer is drawn again");
#else
  expect(drawn == 0, "every other board as before");
#endif
  lv_obj_remove_flag(lv_screen_active(), LV_OBJ_FLAG_HIDDEN);

  // The color field: kept while the popup is open, given back once it is closed, there again when it is drawn.
  LightPopupContext ctx{};
  ctx.card = lv_obj_create(lv_screen_active());
  lv_obj_set_size(ctx.card, 400, 400);
  ctx.color_field_canvas = lv_canvas_create(ctx.card);
  lv_obj_set_size(ctx.color_field_canvas, kColorFieldWidth, kColorFieldHeight);
  render_color_field(&ctx);
  redraw();
  const size_t field = held();
  expect(field >= 255 * 255 * 4 && ctx.color_field_ready, "the field is there");
#if defined(DEVICE_S3_LARGE_PANEL)
  light_popup_release_memory();
  g_light_popup_ctx = &ctx;
  light_popup_release_memory();
  expect(held() == field && ctx.color_field_ready, "an open popup keeps it");
  lv_obj_add_flag(ctx.card, LV_OBJ_FLAG_HIDDEN);
  light_popup_release_memory();
  expect(held() == 0 && !ctx.color_field_ready && !ctx.color_field_buf, "a closed one gives it back");
  light_popup_release_memory();
  lv_obj_remove_flag(ctx.card, LV_OBJ_FLAG_HIDDEN);
  redraw();
  render_color_field(&ctx);
  redraw();
  expect(held() == field && ctx.color_field_ready && lv_obj_get_width(ctx.color_field_canvas) == kColorFieldWidth, "drawn again");
#endif
  lv_obj_delete(ctx.card);
  heap_caps_free(ctx.color_field_buf);

  // The graph's picture.
  SensorPopupContext graph{};
  release_graph_picture(&graph);
  graph.area_pixels = static_cast<uint16_t*>(heap_caps_aligned_alloc(64, 239000, MALLOC_CAP_SPIRAM));
  graph.area_capacity = 239000; graph.area_key = 7; graph.area_image.header.w = 500;
  release_graph_picture(&graph);
  expect(held() == 0 && !graph.area_pixels && !graph.area_capacity && !graph.area_key && !graph.area_image.header.w, "nothing of the graph stays");
  std::puts("ok");
  return 0;
}
`);
for (const [key, large] of [['WAVESHARE_S3_TOUCH_LCD_5B', true], ['WAVESHARE_S3_TOUCH_LCD_7B', true], ['WAVESHARE_S3_TOUCH_LCD_7', true],
  ['BTT_PANDA_TOUCH', true], ['GUITION_ESP32_4848S040', false], ['WAVESHARE_S3_TOUCH_LCD_4B', false], ['GUITION_JC8012P4A1_V2', false]]) {
  const exe = path.join(out, key.toLowerCase() + (process.platform === 'win32' ? '.exe' : ''));
  const build = spawnSync(host.cxx, ['-std=c++17', '-O1', '-w', ...host.flags, '-I', path.join(host.library, 'src'), '-DHOMETILES_CI_TARGET', '-DDEVICE_' + key, ...(large ? ['-DEXPECT_LARGE'] : []), path.join(out, 'test.cpp'), host.archive, '-o', exe,
    ...(process.platform === 'win32' ? [] : ['-lm', '-lpthread'])], {encoding: 'utf8'});
  assert.equal(build.status, 0, build.stderr);
  const run = spawnSync(exe, [], {encoding: 'utf8'});
  assert.equal(run.status, 0, key + ': ' + run.stdout + run.stderr);
}
console.log('Larger S3 panels: a closed popup gives its pictures back, the hidden frame is drawn whole');
