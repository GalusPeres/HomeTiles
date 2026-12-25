// The start waited two seconds before its first line on every board. After a
// software restart (update, Web Admin, settings) nothing needs them: the
// chips stayed powered and a UART's port stays open. A cold start, a crash, a
// watchdog and a USB port of the chip itself keep them. Runs the function of
// the sketch.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const sketch = readRepoFile('HomeTiles.ino').replace(/\r\n?/g, '\n');
const start = sketch.slice(sketch.indexOf('void setup() {'));
assert.match(start, /Serial\.begin\(115200\);\n {2}delay\(boot_settle_ms\(\)\);\n/);
const settle = cppFunctionDefinitions(sketch).find(f => f.name === 'boot_settle_ms');
assert.ok(settle, 'boot_settle_ms');

for (const cdc of [0, 1]) {
  const out = compileAndRun({
    label: 'The wait at the start',
    harness: `#include <cstdint>
#include <cstdio>
#define ARDUINO_USB_CDC_ON_BOOT ${cdc}
enum esp_reset_reason_t { ESP_RST_UNKNOWN, ESP_RST_POWERON, ESP_RST_EXT, ESP_RST_SW, ESP_RST_PANIC, ESP_RST_INT_WDT,
                          ESP_RST_TASK_WDT, ESP_RST_WDT, ESP_RST_DEEPSLEEP, ESP_RST_BROWNOUT, kReasons };
static esp_reset_reason_t g_reason;
[[maybe_unused]] static esp_reset_reason_t esp_reset_reason() { return g_reason; }
${settle.source}
int main() {
  for (int reason = 0; reason < kReasons; ++reason) {
    g_reason = static_cast<esp_reset_reason_t>(reason);
    std::printf("%d ", static_cast<int>(boot_settle_ms()));
  }
}
`,
  });
  if (out === null) process.exit(0);
  const waits = out.trim().split(' ').map(Number);
  assert.equal(waits.length, 10);
  waits.forEach((ms, reason) => assert.equal(ms, reason === 3 && !cdc ? 50 : 2000, `reason ${reason}, cdc ${cdc}`));
}
console.log('Start: a software restart no longer waits two seconds');
