// V2 b10 log 2026-12-16: between two 26 ms scroll frames of the Settings page
// the loop spent 5.4-6.5 ms in its services (ScrollPerf out_us). While
// something is scrolled they now run every 20 ms (scroll_loop_pacing.h); a
// loop that is not scrolling runs them on every pass as before.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n?/g, '\n');

const ino = read('HomeTiles.ino');
const at = ino.indexOf('if (!first_run && DisplayManager::deferLoopServices()) return;');
assert.ok(at > ino.indexOf('DisplayManager::noteLvglHandler(false);') &&
  at > ino.lastIndexOf('tiles_process_pending_folder_switch();') &&
  at < ino.lastIndexOf('if (webAdminServer.isRunning()) webAdminServer.handle();'),
  'after LVGL and the folder switch, before the services');
const display = read('src/core/display/display_manager.cpp');
assert.match(display, /scrolling = lv_indev_get_scroll_obj\(indev\) != nullptr;\s*\}\s*return scroll_loop_pacing::defer\(scrolling, millis\(\), last_service_ms\);/);

const cxx = ['clang++', 'g++'].find(name => spawnSync(name, ['--version']).status === 0);
if (!cxx) {
  console.log('SKIP: the pacing run needs a host compiler (source checks passed)');
  process.exit(0);
}
const out = path.join(root, 'build/tests/scroll-loop-pacing');
fs.mkdirSync(out, {recursive: true});
const source = path.join(out, 'test.cpp');
fs.writeFileSync(source, String.raw`
#include <cstdio>
#include "src/core/display/scroll_loop_pacing.h"
int main() {
  uint32_t last = 0;
  // Not scrolling: every pass runs the services.
  int idle_runs = 0;
  for (uint32_t t = 1000; t < 1100; t += 3) idle_runs += !scroll_loop_pacing::defer(false, t, last);
  // Scrolling, a pass every 3 ms for 300 ms.
  int runs = 0, passes = 0;
  uint32_t longest = 0, before = last;
  for (uint32_t t = 2000; t < 2300; t += 3, ++passes) {
    if (!scroll_loop_pacing::defer(true, t, last)) {
      ++runs;
      if (runs > 1 && t - before > longest) longest = t - before;
      before = t;
    }
  }
  // Across the wrap of millis().
  last = 0xFFFFFFF0u;
  const bool wrap_defers = scroll_loop_pacing::defer(true, 0xFFFFFFF8u, last);
  const bool wrap_runs = !scroll_loop_pacing::defer(true, 0x00000008u, last);
  printf("{\"idleRuns\":%d,\"runs\":%d,\"passes\":%d,\"longest\":%u,\"wrapDefers\":%d,\"wrapRuns\":%d}\n",
         idle_runs, runs, passes, longest, wrap_defers ? 1 : 0, wrap_runs ? 1 : 0);
}
`);
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
let result = spawnSync(cxx, ['-std=c++17', '-I', root, source, '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
const run = JSON.parse(result.stdout.trim());
assert.equal(run.idleRuns, 34, 'not scrolling: the services run on every pass');
assert.ok(run.runs >= 13 && run.runs <= 15 && run.passes === 100, `scrolling: about every 20 ms ${JSON.stringify(run)}`);
assert.ok(run.longest <= 21, `never longer than one period and a pass ${JSON.stringify(run)}`);
assert.ok(run.wrapDefers === 1 && run.wrapRuns === 1, 'the clock wrap keeps the period');
console.log(`PASS: services run every 20 ms while scrolling ${JSON.stringify(run)}`);
