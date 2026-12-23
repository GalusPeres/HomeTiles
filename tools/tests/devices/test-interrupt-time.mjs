// The time since a stamp that an interrupt sets: an interrupt between reading
// the clock and reading the stamp makes the stamp the later one, and the
// difference wraps to 71 minutes. The V2's self-test took that for a panel
// that had stopped, broke off its picture, and the head moved along with the
// pages until the next firmware (b22, 2026-12-23).
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const root = fileURLToPath(new URL('../../../', import.meta.url));
const header = fs.readFileSync(path.join(root, 'src/devices/common/interrupt_time.h'), 'utf8').replace(/^#include <esp_.*$/gm, '').replace('#pragma once', '');
const out = compileAndRun({
  label: 'interrupt time',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
// The interrupt fires right after the clock was read, at the next picture's end.
static uint32_t g_now = 0;
static volatile uint32_t g_stamp = 0;
static bool g_fires = false;
int64_t esp_timer_get_time() {
  const uint32_t read = g_now;
  if (g_fires) { g_now += 3; g_stamp = g_now; }
  return read;
}
${header}
int main() {
  long wrong = 0;
  for (uint32_t i = 0; i < 200000; ++i) {
    g_now += 40;
    g_fires = i % 364 == 0;
    const uint32_t since = since_us(g_stamp);
    if (since > 6 * 14564) ++wrong;
  }
  std::printf("%ld\n", wrong);
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), '0', 'an interrupt between the two never makes a running panel look stopped');

// Nobody takes the clock before the stamp any more.
const files = (dir) => fs.readdirSync(dir, {withFileTypes: true}).flatMap((entry) => entry.isDirectory() ? files(path.join(dir, entry.name)) : /\.(cpp|h)$/.test(entry.name) ? [path.join(dir, entry.name)] : []);
for (const file of files(path.join(root, 'src/devices/common'))) {
  assert.doesNotMatch(fs.readFileSync(file, 'utf8'), /(?:esp_timer_get_time\(\)\)|now_us\(\)|micros\(\)) - g_(?:last_us|frame_us|last_refresh_us)\b/, path.basename(file));
}
console.log('interrupt time: the stamp is read before the clock');
