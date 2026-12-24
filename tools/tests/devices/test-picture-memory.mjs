// The JC1060F570C (ESP32-S31, 16 MB PSRAM) refused every picture of a camera
// tile: "PSRAM budget too small for 55130 bytes" with 2226 KB free (discussion
// #193, v0.9.12b48). LVGL's pool held 8 MB and used 774 KB of it at most, and a
// quarter of all PSRAM, 4 MB, had to stay free beside a picture. The rule and
// the sizes of this tree are checked with the numbers of that log, and the
// other chips keep what they had.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = (file) => readRepoFile(file).replace(/\r\n?/g, '\n');
const conf = read('lv_conf.h');
const saver = read('src/ui/screensaver/image_screensaver.cpp');
const bytes = (text) => text.replace(/U/g, '').split('*').reduce((all, part) => all * Number(part), 1);
// The three branches: S3, S31, P4.
const branches = (name) => [...conf.matchAll(new RegExp(`#define ${name} \\(([^)]*)\\)`, 'g'))].map((match) => bytes(match[1]));
const pools = branches('LV_MEM_SIZE'), caches = branches('LV_CACHE_DEF_SIZE');
const MB = 1024 * 1024;
assert.deepEqual([pools[0], pools[2]], [2 * MB, 12 * MB], 'the S3 and the P4 keep their pools');
assert.deepEqual([caches[0], caches[2]], [MB / 2, 6 * MB], 'and their image caches');
// Objects and cached images share the pool: the S3's 480 x 480 screens needed
// up to 1105 KB beside their images.
for (const [i, name] of ['S3', 'S31', 'P4'].entries()) {
  assert.ok(pools[i] - caches[i] >= (i ? 2 : 1.5) * MB, `${name}: room for the objects beside a full image cache`);
}

const rule = saver.slice(saver.indexOf('#if defined(CONFIG_IDF_TARGET_ESP32P4)\nconstexpr size_t kMaxPsramReserveBytes'), saver.indexOf('constexpr size_t kPpaBufferAlignment'));
const check = saver.slice(saver.indexOf('bool psram_budget_ok(size_t needed) {'), saver.indexOf('bool in_picture_slot('));
assert.ok(rule.length > 50 && check.length > 100);
const budget = (chip, total) => compileAndRun({
  label: `picture memory ${chip}`,
  files: {
    'sdkconfig.h': '#pragma once\n',
    'esp_heap_caps.h': `#pragma once
#include <cstddef>
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
inline size_t g_free = 0;
inline size_t heap_caps_get_total_size(int) { return ${total}u; }
inline size_t heap_caps_get_free_size(int) { return g_free; }
inline size_t heap_caps_get_largest_free_block(int) { return g_free; }
`,
  },
  harness: `#define CONFIG_IDF_TARGET_${chip} 1
#include <cstdio>
#include "src/core/memory/psram_budget.h"
${rule}
${check}
int main() {
  size_t low = 0, high = 32u * 1024 * 1024;
  while (low < high) { g_free = (low + high) / 2; if (psram_budget_ok(0)) high = g_free; else low = g_free + 1; }
  std::printf("%zu\\n", low);
}
`,
});
const reserve = [budget('ESP32S3', 8 * MB), budget('ESP32S31', 16 * MB), budget('ESP32P4', 32 * MB)];
if (reserve.includes(null)) process.exit(0);
assert.deepEqual([Number(reserve[0]), Number(reserve[2])], [2 * MB, 4 * MB], 'the S3 and the P4 keep their reserve');
const s31 = Number(reserve[1]);
// github-chris's panel: pages cached, the second picture of the page slide
// taken, and once more with a camera in full screen. The pool gives back what
// it no longer takes.
const given = 8 * MB - pools[1];
const tile = 55130, screen = 1024 * 608 * 2;
const idle = 2226 * 1024 + given, camera = 1426 * 1024 + given;
assert.ok(camera - tile >= s31, 'a tile\'s picture, also after a camera\'s full screen');
// The screensaver holds two pictures of the whole screen and decodes a third.
assert.ok(idle - 3 * screen >= s31 - 512 * 1024 && idle - 2 * screen >= s31, 'two pictures of the screensaver');
console.log(`Picture memory: the S31 keeps ${s31 / MB} MB free, ${Math.round(idle / 1024)} KB are; a tile's picture and two of the screensaver fit`);
