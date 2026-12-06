// A tile or popup holds its own value for a short while after the user's
// change, against echoes of earlier commands; a notice or a code lockout
// runs for a while. Each end was stored as a millis() value and stays stored,
// because tiles and popups are kept:
// - compared as "millis() < until" (Climate and Light popup) every older end
//   lay ahead again once millis() wrapped after 49.7 days;
// - compared by signed difference (Switch, Cover and Device tile, Device
//   popup) it lay ahead again 24.8 days after it passed.
// The last touched tile then showed its held value instead of the reported
// state, and an open popup ignored changes made elsewhere, until the next
// touch. One shared rule: a window only counts while its end lies ahead by
// no more than its own length.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const code = file => read(file).replace(/\/\/.*$/gm, '');

const has = (source, pattern, message) => assert.ok(pattern.test(source), message);
const hasNot = (source, pattern, message) => assert.ok(!pattern.test(source), message);
const include = /#include "src\/ui\/shared\/time_window\.h"/;
const plain = /(millis\(\)|\bnow\b)\s*[<>]=?\s*[\w>.-]*(block_remote_until_ms|block_until|hold\.until)|(block_remote_until_ms|block_until|hold\.until)\s*[<>]=?\s*(millis\(\)|\bnow\b)/;
const signedEnd = /static_cast<int32_t>\([^;]*(block_remote_until_ms|block_until|hold\.until|\buntil\b)[^;]*\)\s*[<>]=?\s*0/;

for (const popup of ['climate', 'light', 'cover']) {
  const source = code(`src/ui/popups/${popup}/${popup}_popup.cpp`);
  has(source, include, `${popup} popup: uses the shared rule`);
  has(source, /time_window::(active|remaining_ms)\([\s\S]{0,90}?block_remote_until_ms,[\s\S]{0,80}?kRemoteBlockMs\)/,
    `${popup} popup: asks the shared rule with its own block length`);
  hasNot(source, plain, `${popup} popup: no end time compared as a plain number`);
  hasNot(source, signedEnd, `${popup} popup: no end time compared by signed difference`);
}

for (const [file, end] of [
  ['src/types/switch/renderer.cpp', 'g_drag\.block_until'],
  ['src/types/cover/renderer.cpp', 'g_drag\.block_until'],
  ['src/types/device/device_tile.cpp', 'g_hold\.until'],
]) {
  const source = code(file);
  has(source, include, `${file}: uses the shared rule`);
  has(source, new RegExp(`!time_window::active\\(${end}, millis\\(\\), kRemoteBlockMs\\)\\) return false;`),
    `${file}: the held value ends by the shared rule`);
  hasNot(source, plain, `${file}: no end time compared as a plain number`);
  hasNot(source, signedEnd, `${file}: no end time compared by signed difference`);
}

const device = code('src/ui/popups/device/device_popup.cpp');
has(device, include, 'device popup: uses the shared rule');
has(device, /bool time_before\(uint32_t until, uint32_t length_ms\) \{ return time_window::active\(until, millis\(\), length_ms\); \}/,
  'device popup: its windows end by the shared rule');
const windows = device.match(/time_before\([^;{]*?\)(?=[;) ])/g) || [];
assert.equal(windows.length, 8, 'device popup: the helper and its seven uses');
for (const use of windows) has(use, /, (uint32_t length_ms|kNoticeMs|kOpenConfirmMs|kOpenDoneMs|kRemoteBlockMs|g_code\.lockout_ms)\)$/, `device popup: ${use} names its length`);
has(device, /g_code\.lockout_ms = static_cast<uint32_t>\(std::max\(1, seconds\)\) \* 1000;\s*g_code\.lockout_until = millis\(\) \+ g_code\.lockout_ms;/,
  'device popup: a lockout keeps its length beside its end');
hasNot(device, signedEnd, 'device popup: no end time compared by signed difference');

// The built-in camera's storage hold lingers 5 s after a Web Admin save;
// its end stays stored too (24.8 days after the last save the camera paused
// until the next save or restart).
const camera = code('src/video/local_camera/local_camera.cpp');
const hold = camera.slice(camera.indexOf('inline bool storageHoldActive() {'), camera.indexOf('}', camera.indexOf('inline bool storageHoldActive() {')));
has(camera, include, 'local camera: uses the shared rule');
has(hold, /return time_window::active\(g_storage_linger_until_ms\.load\(\), millis\(\), kStorageLingerMs\);/,
  'local camera: the storage linger ends by the shared rule');
hasNot(hold, signedEnd, 'local camera: no end time compared by signed difference');

// The cover download's idle timeout moves with every chunk; it is compared
// the same way.
const renderer = code('src/tiles/runtime/tile_renderer.cpp');
has(renderer, /while \(http\.connected\(\) && static_cast<int32_t>\(millis\(\) - deadline\) < 0\) \{/,
  'the cover download waits by signed difference');
hasNot(renderer, /millis\(\) < deadline/, 'no download end compared as a plain number');

const out = compileAndRun({
  label: 'Time window',
  harness: `
#include <cstdio>
#include <cstdint>
#include "src/ui/shared/time_window.h"

using time_window::active;
using time_window::remaining_ms;

int main() {
  const uint32_t block = 2200;
  // Plain case, far from the wrap.
  uint32_t set = 100000;
  uint32_t until = set + block;
  std::printf("plain %d %u %d %u\\n", active(until, set, block), remaining_ms(until, set, block),
              active(until, set + block, block), remaining_ms(until, set + block, block));
  // Set 1 s before the wrap: the end lies after it.
  set = 0xFFFFFFFFu - 1000;
  until = set + block;
  std::printf("across %d %u %d %u %d\\n", active(until, set, block), remaining_ms(until, set, block),
              active(until, set + 1500, block), remaining_ms(until, set + 1500, block),
              active(until, set + block + 1, block));
  // A change on day 40, looked at one minute after the wrap: over. The plain
  // comparison "now < until" held here.
  until = 40u * 86400000u;
  std::printf("after_wrap %d %u plain %d\\n", active(until, 60000, block), remaining_ms(until, 60000, block),
              60000u < until);
  // A change, then nothing for 25 days: over. The signed difference held here.
  until = 100000 + block;
  uint32_t now = until + 25u * 86400000u;
  std::printf("after_25_days %d %u signed %d\\n", active(until, now, block), remaining_ms(until, now, block),
              static_cast<int32_t>(now - until) < 0);
  // No block at all, at any uptime.
  std::printf("none %d %d %u\\n", active(0, 5, block), active(0, 0xC0000000u, block), remaining_ms(0, 0xC0000000u, block));
  return 0;
}
`,
});
assert.equal(out, 'plain 1 2200 0 0\nacross 1 2200 1 700 0\nafter_wrap 0 0 plain 1\nafter_25_days 0 0 signed 1\nnone 0 0 0\n');

console.log('time window ends: ok');
