// The blurred copy behind the see-through screensaver tiles outlives the
// overlay: the cache keeps its picture for the next opening, and blurring
// that one again took 180 ms of every opening (V2 b684, "Frosted backdrop
// 320x200 in 180 ms" of "Visible after 661 ms"). The real functions run
// against real LVGL: opened, closed and opened again the picture is blurred
// once, a new picture in the cache is blurred into the same block, and an
// overlay closing after the next one opened leaves that one's backdrop.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';

import {readRepoFile} from '../../lib/admin-source.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(import.meta.dirname, '../../..');
const screensaver = readRepoFile('src/ui/screensaver/image_screensaver.cpp').replace(/\r\n/g, '\n');
const functions = cppFunctionDefinitions(screensaver);
const fn = name => {
  const found = functions.filter(f => f.name === name);
  assert.equal(found.length, 1, name);
  return found[0].source;
};

// ---- Wiring ----------------------------------------------------------------
const state = screensaver.slice(screensaver.indexOf('struct ScreensaverState {'), screensaver.indexOf('ScreensaverState* g_state = nullptr;'));
assert.ok(state.length > 0);
assert.doesNotMatch(state, /frosted/, 'the copy is not part of one overlay\'s state');
assert.match(screensaver, /\nfrosted_backdrop::Copy g_frosted;\nuint32_t g_frosted_generation = 0;\n#endif\n/, 'the copy and its picture number stay');
const closing = fn('on_global_overlay_delete');
assert.match(closing, /#if defined\(HOMETILES_FROSTED_TILES\)\n  detach_frosted_backdrop\(st\);\n#endif\n  delete st;/);
assert.doesNotMatch(closing, /lv_free|g_frosted/, 'closing frees no copy');
assert.doesNotMatch(fn('detach_frosted_backdrop'), /lv_free|g_frosted/, 'letting go of the backdrop frees no copy');
// Every shown picture is the cache's: its number names the copy's picture.
const shown = [...screensaver.matchAll(/\n  present_picture\(st, dsc, /g)];
assert.equal(shown.length, 2);
assert.equal([...screensaver.matchAll(/lv_image_dsc_t\* dsc = get_or_decode_cached\(/g)].length, 2,
  'both shown pictures come from the cache');

// ---- Real LVGL ---------------------------------------------------------------
const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: the kept frosted copy needs LVGL and a host compiler (source checks passed)');
  process.exit(0);
}
const out = path.join(root, 'build/tests/frosted-backdrop-kept');
fs.mkdirSync(out, {recursive: true});
const source = path.join(out, 'test.cpp');
fs.writeFileSync(source, String.raw`
#include <cstdarg>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <lvgl.h>
#include <lvgl_private.h>
#include "src/ui/screensaver/frosted_backdrop.h"
#include "src/core/display/display_flush_gate.cpp"

static uint32_t now_ms = 0;
uint32_t millis() { return now_ms += 7; }
struct Logger {
  std::vector<std::string> lines;
  void printf(const char* format, ...) {
    char text[160];
    va_list args;
    va_start(args, format);
    vsnprintf(text, sizeof(text), format, args);
    va_end(args);
    lines.push_back(text);
  }
  int count(const char* part) const {
    int n = 0;
    for (const std::string& line : lines) n += line.find(part) != std::string::npos;
    return n;
  }
} Serial;
struct ScreensaverState { lv_obj_t* image = nullptr; };
frosted_backdrop::Backdrop g_backdrop;
frosted_backdrop::Copy g_frosted;
uint32_t g_frosted_generation = 0;
lv_image_dsc_t* g_cache_dsc = nullptr;
uint32_t g_cache_generation = 0;
struct { struct { uint8_t tile_opacity = 200; } config; const auto& get() { return config; } } screensaverConfig;
ScreensaverState* g_state = nullptr;
${fn('blur_picture')}
${fn('blurred_already')}
${fn('update_frosted_backdrop')}
${fn('preload_blur_timer_cb')}
${fn('detach_frosted_backdrop')}

constexpr int W = 64, H = 48;
static uint16_t pixels[W * H];
static void paint(uint32_t seed) {
  for (int i = 0; i < W * H; ++i) {
    seed = seed * 1664525u + 1013904223u;
    pixels[i] = static_cast<uint16_t>(seed >> 16);
  }
}
static lv_obj_t* overlay_image() { return lv_image_create(lv_screen_active()); }

int main() {
  lv_init();
  lv_display_t* display = lv_display_create(W, H);
  lv_image_dsc_t picture{};
  picture.header.magic = LV_IMAGE_HEADER_MAGIC;
  picture.header.cf = LV_COLOR_FORMAT_RGB565;
  picture.header.w = W;
  picture.header.h = H;
  picture.header.stride = W * 2;
  picture.data = reinterpret_cast<const uint8_t*>(pixels);
  picture.data_size = sizeof(pixels);
  const size_t bytes = frosted_backdrop::copy_bytes(frosted_backdrop::shrunk(W), frosted_backdrop::shrunk(H));

  // The first opening blurs the cache's picture.
  paint(1);
  g_cache_dsc = &picture;
  g_cache_generation = 1;
  ScreensaverState first;
  first.image = overlay_image();
  update_frosted_backdrop(&first, &picture);
  uint8_t* const block = g_frosted.rgb;
  std::vector<uint8_t> blurred(block, block + bytes);
  std::printf("first %d %d %d\n", Serial.count(" in "), Serial.count("kept"),
              block && g_backdrop.copy.rgb == block && g_backdrop.picture == first.image);
  // The same picture again while open (a slideshow of one picture).
  update_frosted_backdrop(&first, &picture);
  std::printf("again %d %d\n", Serial.count(" in "), Serial.count("kept"));

  // Closing: the cards' backdrop is cleared, the copy stays.
  detach_frosted_backdrop(&first);
  lv_obj_delete(first.image);
  std::printf("closed %d %d %d\n", g_backdrop.copy.rgb == nullptr, g_backdrop.picture == nullptr, g_frosted.rgb == block);

  // The next opening finds the cache's picture and its copy: nothing blurred.
  ScreensaverState second;
  second.image = overlay_image();
  update_frosted_backdrop(&second, &picture);
  std::printf("reopened %d %d %d %d\n", Serial.count(" in "), Serial.count("kept"),
              g_frosted.rgb == block && memcmp(block, blurred.data(), bytes) == 0,
              g_backdrop.copy.rgb == block && g_backdrop.picture == second.image);
  update_frosted_backdrop(&second, &picture);
  std::printf("reopened_again %d %d\n", Serial.count(" in "), Serial.count("kept"));

  // A new picture in the cache (the next slide, or one decoded while closed):
  // blurred again, into the same block, and the cards' values are stale.
  const uint32_t before = g_backdrop.generation;
  paint(2);
  ++g_cache_generation;
  update_frosted_backdrop(&second, &picture);
  std::printf("next %d %d %d %d\n", Serial.count(" in "), g_frosted.rgb == block,
              memcmp(block, blurred.data(), bytes) != 0, g_backdrop.generation == before + 1);

  // A screensaver opened before the old overlay is deleted (asynchronously)
  // keeps its backdrop when the old one goes.
  ScreensaverState third;
  third.image = overlay_image();
  update_frosted_backdrop(&third, &picture);
  detach_frosted_backdrop(&second);
  lv_obj_delete(second.image);
  std::printf("overlap %d %d %d\n", Serial.count(" in "), g_backdrop.copy.rgb == block, g_backdrop.picture == third.image);

  // A picture of another size takes a block of its own size.
  detach_frosted_backdrop(&third);
  lv_obj_delete(third.image);
  picture.header.w = 32;
  picture.header.stride = 32 * 2;
  ++g_cache_generation;
  ScreensaverState fourth;
  fourth.image = overlay_image();
  update_frosted_backdrop(&fourth, &picture);
  std::printf("resized %d %d %d\n", Serial.count(" in "), g_frosted.w, g_frosted.h);
  detach_frosted_backdrop(&fourth);
  lv_obj_delete(fourth.image);

  // The preload decoded a picture: blurred while nobody waits for it, once,
  // and the first opening finds it. Not under an open screensaver, not for
  // opaque tiles.
  const int before_preload = Serial.count(" in ");
  ++g_cache_generation;
  g_state = &first;
  preload_blur_timer_cb(nullptr);
  g_state = nullptr;
  screensaverConfig.config.tile_opacity = LV_OPA_COVER;
  preload_blur_timer_cb(nullptr);
  const int refused = Serial.count(" in ") - before_preload;
  screensaverConfig.config.tile_opacity = 200;
  preload_blur_timer_cb(nullptr);
  preload_blur_timer_cb(nullptr);
  const int made = Serial.count(" in ") - before_preload;
  ScreensaverState fifth;
  fifth.image = overlay_image();
  update_frosted_backdrop(&fifth, &picture);
  std::printf("preloaded %d %d %d %d\n", refused, made, Serial.count(" in ") - before_preload,
              g_backdrop.copy.rgb == g_frosted.rgb && g_backdrop.picture == fifth.image);
  detach_frosted_backdrop(&fifth);
  lv_obj_delete(fifth.image);
  lv_free(g_frosted.rgb);
  lv_display_delete(display);
  lv_deinit();
  return 0;
}
`);
const binary = path.join(out, 'test' + (process.platform === 'win32' ? '.exe' : ''));
let run = spawnSync(host.cxx, [...host.flags, '-std=c++17', '-Wno-deprecated-declarations', '-I', root, source, host.archive, '-o', binary],
  {encoding: 'utf8'});
assert.equal(run.status, 0, run.stdout + run.stderr);
run = spawnSync(binary, [], {encoding: 'utf8'});
assert.equal(run.status, 0, run.stdout + run.stderr);
assert.equal(run.stdout.replace(/\r\n/g, '\n'), [
  'first 1 0 1',            // blurred once, shown
  'again 1 0',              // the same picture while open: nothing
  'closed 1 1 1',           // backdrop cleared, copy kept
  'reopened 1 1 1 1',       // not blurred again, logged once, the same bytes, shown
  'reopened_again 1 1',     // one log line per opening
  'next 2 1 1 1',           // a new picture: blurred into the same block
  'overlap 2 1 1',          // the newer overlay keeps its backdrop
  'resized 3 8 12',         // another size: its own block
  'preloaded 0 1 1 1',      // blurred by the preload, found by the opening
  ''
].join('\n'));
console.log('Frosted copy: blurred once per cached picture across openings, cleared backdrop on close, one block reused, newer overlay untouched');
