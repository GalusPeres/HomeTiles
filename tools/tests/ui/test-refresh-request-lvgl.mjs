// LVGL walked the display's whole callback list for every invalidation and
// every layout mark, and its labels add an entry each until their text is
// measured: 30 % of opening Settings (callgrind on the Linux build,
// 2026-12-22). lvgl_refresh_request.cpp answers those two events directly.
// Real LVGL: a paused refresh timer resumes on a change exactly as before,
// frames come out the same, every other event still reaches its callbacks.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n?/g, '\n');

// Both build paths link every board with the wrapper.
assert.match(read('.github/workflows/firmware.yml'),
  /\n {10}elf_flags="\$\{elf_flags\} -Wl,--wrap=lv_display_send_event"\n {10}# Every ESP32-S3/, 'release: outside every board condition');
assert.match(read('tools/build-firmware-local.ps1'),
  /\$elfFlags = \$buildProfile\.elfFlags\n(?:#[^\n]*\n)+\$elfFlags = \("\$elfFlags -Wl,--wrap=lv_display_send_event"\)\.Trim\(\)\n/);

// Nothing in the firmware waits for the two events.
const walk = dir => fs.readdirSync(path.join(root, dir), {withFileTypes: true}).flatMap(e =>
  e.isDirectory() ? walk(`${dir}/${e.name}`) : [`${dir}/${e.name}`]);
const listeners = [...walk('src'), 'HomeTiles.ino'].filter(f => /\.(cpp|h|c|ino)$/.test(f) && !f.endsWith('lvgl_refresh_request.cpp') &&
  /LV_EVENT_(REFR_REQUEST|INVALIDATE_AREA)/.test(read(f)));
assert.deepEqual(listeners, [], 'a callback for one of the two events would never be called');

const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: the refresh request run needs LVGL and a host compiler (source checks passed)');
  process.exit(0);
}
// LVGL itself has one receiver, which resumes the refresh timer.
const library = host.flags[host.flags.indexOf('-I') + 1];
const display = fs.readFileSync(path.join(library, 'src/display/lv_display.c'), 'utf8').replace(/\r\n?/g, '\n');
assert.equal((display.match(/_add_event_cb\([^;]*LV_EVENT_REFR_REQUEST/g) ?? []).length, 1);
assert.match(display, /static void disp_event_cb\(lv_event_t \* e\)\n\{[\s\S]{0,320}?if\(disp->refr_timer\) \{\n\s*lv_timer_resume\(disp->refr_timer\);\n\s*\}\n\}/);

const cpp = String.raw`
#include <lvgl.h>
#include <lvgl_private.h>
#include <cstdio>
#include <vector>
extern "C" lv_result_t __wrap_lv_display_send_event(lv_display_t*, lv_event_code_t, void*);
// The test's linker has no --wrap: LVGL's own function stands in for __real_.
extern "C" lv_result_t __real_lv_display_send_event(lv_display_t* d, lv_event_code_t code, void* param) {
  return lv_display_send_event(d, code, param);
}
static int g_ready = 0, g_requests = 0;
static void ready(lv_event_t*) { ++g_ready; }
static void all(lv_event_t* e) { if (lv_event_get_code(e) == LV_EVENT_REFR_REQUEST) ++g_requests; }
int main() {
  lv_init();
  lv_display_t* d = lv_display_create(64, 64);
  static uint8_t band[64 * 64 * 4 + 64];
  lv_display_set_buffers(d, lv_draw_buf_align(band, lv_display_get_color_format(d)), nullptr, 64 * 64 * 4, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(d, [](lv_display_t* disp, const lv_area_t*, uint8_t*) { lv_display_flush_ready(disp); });
  lv_display_add_event_cb(d, ready, LV_EVENT_REFR_READY, nullptr);
  lv_display_add_event_cb(d, all, LV_EVENT_ALL, nullptr);
  lv_timer_t* timer = lv_display_get_refr_timer(d);
  lv_timer_pause(timer);
  const int paused = lv_timer_get_paused(timer);
  const int ok = __wrap_lv_display_send_event(d, LV_EVENT_REFR_REQUEST, nullptr) == LV_RESULT_OK;
  const int resumed = !lv_timer_get_paused(timer);
  lv_area_t a = {1, 2, 3, 4};
  const int kept = __wrap_lv_display_send_event(d, LV_EVENT_INVALIDATE_AREA, &a) == LV_RESULT_OK &&
                   a.x1 == 1 && a.y1 == 2 && a.x2 == 3 && a.y2 == 4;
  __wrap_lv_display_send_event(d, LV_EVENT_REFR_READY, nullptr);
  printf("{\"paused\":%d,\"ok\":%d,\"resumed\":%d,\"kept\":%d,\"ready\":%d,\"requests\":%d}\n", paused, ok, resumed, kept, g_ready, g_requests);
}
`;
const out = path.join(root, 'build/tests/refresh-request');
fs.mkdirSync(out, {recursive: true});
const source = path.join(out, 'test.cpp');
fs.writeFileSync(source, cpp);
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
// The weak declaration is for the firmware's linker; here the name exists.
const wrapper = path.join(out, 'wrapper.cpp');
fs.writeFileSync(wrapper, read('src/core/display/lvgl_refresh_request.cpp').replace(/\n\s*__attribute__\(\(weak\)\);/, ';'));
let result = spawnSync(host.cxx, [...host.flags, '-std=c++17', '-O1', '-w', source, wrapper, host.archive, '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8', timeout: 20000});
assert.equal(result.status, 0, result.stdout + result.stderr);
const run = JSON.parse(result.stdout.trim().split('\n').at(-1));
assert.deepEqual(run, {paused: 1, ok: 1, resumed: 1, kept: 1, ready: 1, requests: 0});
console.log('PASS: refresh requests resume the timer without the display\'s callback list');
