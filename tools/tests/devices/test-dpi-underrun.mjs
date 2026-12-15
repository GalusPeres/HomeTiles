// Blue flashes on P4 panels are DPI underruns, and ESP-IDF reports them only
// on the ROM console, which never reaches the USB CDC log (user 2026-10-31:
// three blue flashes after a start, nothing in the log). Test builds take the
// bridge's underrun bit over and log each burst once with the loop step that
// was running.
import assert from 'node:assert/strict';

import {readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const watch = readRepoFile('src/core/diagnostics/dpi_underrun.h').replace(/\r\n/g, '\n');
const sketch = readRepoFile('HomeTiles.ino').replace(/\r\n/g, '\n');

// ---- Wiring ---------------------------------------------------------------------
assert.match(watch, /#if \(defined\(HOMETILES_ISSUE38_BETA\) \|\| defined\(HOMETILES_TEST_BETA\) \|\| defined\(HOMETILES_CAMERA_BETA\)\) && \\\s*defined\(ESP_PLATFORM\)\s*#include <sdkconfig.h>\s*#if CONFIG_IDF_TARGET_ESP32P4\s*#define HOMETILES_DPI_UNDERRUN 1/,
  'only P4 test builds watch the bridge');
assert.match(watch, /MIPI_DSI_BRIDGE\.int_ena\.underrun_int_ena = 0;\s*MIPI_DSI_BRIDGE\.int_clr\.underrun_int_clr = 1;/,
  'the watch takes the bit over from the ESP-IDF interrupt, which would clear it first');
assert.match(watch, /sample\.underrun = MIPI_DSI_BRIDGE\.int_raw\.underrun_int_raw;\s*if \(sample\.underrun\) MIPI_DSI_BRIDGE\.int_clr\.underrun_int_clr = 1;/,
  'each poll reads and clears the sticky raw bit');
// b826 flashed without an underrun line: the host's error registers and the
// PLL lock are read with every poll and printed with the burst.
assert.match(watch, /sample\.host0 = MIPI_DSI_HOST\.int_st0\.val;\s*sample\.host1 = MIPI_DSI_HOST\.int_st1\.val;\s*sample\.pll_unlocked = !MIPI_DSI_HOST\.phy_status\.phy_lock;/,
  'each poll reads the DSI host errors and the PLL lock');
assert.match(watch, /\[Display\] DSI fault \(blue flash\): underrun=%u polls, host0=0x%08x host1=0x%08x pll_unlocked=%u, /,
  'the burst line names what the DSI path reported');
assert.match(watch, /const uint32_t boot0 = MIPI_DSI_HOST\.int_st0\.val;\s*const uint32_t boot1 = MIPI_DSI_HOST\.int_st1\.val;/,
  'errors of the panel start-up commands are read away before the watch starts');
assert.match(watch, /args\.dispatch_method = ESP_TIMER_TASK;/, 'the poll runs while the loop is blocked');
assert.match(sketch, /Serial\.println\("\[Setup\] BoardHAL OK"\);\n[^\n]*\n  dpi_underrun::begin\(\);/,
  'the watch starts as soon as the panel runs, before the start-up work');

// ---- Bursts and the loop step ---------------------------------------------------
const harness = String.raw`
#include <cstdio>
#include <Arduino.h>
#include "src/core/diagnostics/dpi_underrun.h"
#include "src/core/diagnostics/loop_stall.h"
uint32_t now_ms = 0;
uint32_t millis() { return now_ms; }
SerialShim Serial;
int main() {
  std::printf("before %s\n", loop_stall::currentStepName());
  loop_stall::enter(loop_stall::Step::WebAdmin);
  std::printf("entered %s\n", loop_stall::currentStepName());
  dpi_underrun::Burst b;
  int ended = 0;
  // A flash: three polls in a row see the bit, then it stays clear.
  for (uint32_t t = 0; t <= 300; t += dpi_underrun::kPollMs) {
    const bool hit = t >= 20 && t <= 30;
    if (b.poll(hit, t, loop_stall::currentStepName())) {
      ++ended;
      std::printf("burst %u %u %u %s ended %u\n", b.first_ms, b.last_ms, b.hits, b.step, t);
    }
  }
  // Two hits 50 ms apart are one burst; the step of its first hit is kept.
  loop_stall::enter(loop_stall::Step::Lvgl);
  for (uint32_t t = 400; t <= 700; t += dpi_underrun::kPollMs) {
    if (t == 460) loop_stall::enter(loop_stall::Step::Services);
    const bool hit = t == 410 || t == 460;
    if (b.poll(hit, t, loop_stall::currentStepName())) {
      ++ended;
      std::printf("burst %u %u %u %s ended %u\n", b.first_ms, b.last_ms, b.hits, b.step, t);
    }
  }
  std::printf("ended %d\n", ended);
  // A flash without an underrun: host errors alone open a burst, and the
  // burst keeps every bit its polls saw.
  dpi_underrun::Burst h;
  for (uint32_t t = 1000; t <= 1300; t += dpi_underrun::kPollMs) {
    dpi_underrun::Sample s;
    if (t == 1010) s.host1 = 1u << 19;
    if (t == 1015) { s.host0 = 1u << 16; s.underrun = true; }
    if (t == 1020) s.pll_unlocked = true;
    if (h.poll(s, t, "lvgl")) {
      std::printf("fault %u %u hits %u underrun %u host0 %08x host1 %08x pll %d\n", h.first_ms, h.last_ms, h.hits,
                  h.underrun_hits, h.seen.host0, h.seen.host1, h.seen.pll_unlocked ? 1 : 0);
    }
  }
  // A bit that never clears is reported in stretches instead of never.
  dpi_underrun::Burst stuck;
  int stretches = 0;
  for (uint32_t t = 0; t <= 5000; t += dpi_underrun::kPollMs) {
    dpi_underrun::Sample s;
    s.host1 = 2;
    if (stuck.poll(s, t, "lvgl")) ++stretches;
  }
  std::printf("stretches %d\n", stretches);
  return 0;
}
`;
const out = compileAndRun({
  label: 'DPI underrun watch',
  harness,
  files: {
    'Arduino.h': '#pragma once\n#include <cstdint>\n#include <cstdio>\n#include <cstdarg>\nuint32_t millis();\n' +
      'struct SerialShim { void printf(const char*, ...) {} };\nextern SerialShim Serial;\n',
    // loop_stall.cpp names the step that kept internal RAM (b845).
    'esp_heap_caps.h': '#pragma once\n#include <cstddef>\n#include <cstdint>\n' +
      '#define MALLOC_CAP_INTERNAL 1u\n#define MALLOC_CAP_SPIRAM 2u\n' +
      'inline size_t heap_caps_get_free_size(uint32_t) { return 200u * 1024u; }\n' +
      'inline size_t heap_caps_get_largest_free_block(uint32_t) { return 100u * 1024u; }\n' +
      'inline size_t heap_caps_get_minimum_free_size(uint32_t) { return 150u * 1024u; }\n',
  },
  sources: ['src/core/diagnostics/loop_stall.cpp'],
});
if (out !== null) {
  const lines = out.trim().split('\n');
  assert.deepEqual(lines, [
    'before setup',
    'entered web-admin',
    'burst 20 30 3 web-admin ended 130',
    'burst 410 460 2 lvgl ended 560',
    'ended 2',
    'fault 1010 1020 hits 3 underrun 1 host0 00010000 host1 00080000 pll 1',
    'stretches 2',
  ], out);
  console.log('DPI underrun watch: P4 test builds read the bridge bit themselves, one line per burst with the loop step it began in');
}
