// The crash log of a panel that never crashed on its own was full of crashes
// (Guition S3, user 2026-12-27): the restart after nearly every update ends
// through the chip's own watchdog, so every version had one entry, and the one
// real dump, from an old build, was printed again with each of them.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const ran = compileAndRun({
  label: 'Crash log rules',
  harness: String.raw`
#include <cstdio>
#include <cstdlib>
#include "src/core/diagnostics/crash_log_rules.h"
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
using namespace crash_log_rules;
struct Panel {
  int firmware = 0, logged_firmware = -1, dump = 0, logged_dump = 0, entries = 0, dumps = 0;
  Entry start(Reset reset) {
    const Entry e = entry({reset, firmware != logged_firmware, dump != 0, dump == logged_dump});
    logged_firmware = firmware;
    if (e.write) ++entries;
    if (e.dump) { ++dumps; logged_dump = dump; }
    return e;
  }
};
int main() {
  Panel panel;
  // Twenty updates, restarts by hand in between: no crash.
  for (int update = 0; update < 20; ++update) {
    ++panel.firmware;
    CHECK(!panel.start(Reset::Watchdog).write);
    CHECK(!panel.start(Reset::Normal).write);
  }
  // b62 crashes once: written down once, whatever is installed afterwards.
  panel.dump = 62;
  const Entry crash = panel.start(Reset::Crash);
  CHECK(crash.write && crash.dump && !crash.earlier);
  for (int update = 0; update < 3; ++update) {
    ++panel.firmware;
    CHECK(!panel.start(Reset::Watchdog).write);
    CHECK(!panel.start(Reset::Normal).write);
  }
  CHECK(panel.entries == 1 && panel.dumps == 1);
  // The same crash again has the same registers and still counts.
  CHECK(panel.start(Reset::Crash).dump && panel.entries == 2);
  // Without an update the chip's watchdog is a real fault, and so is the
  // supply voltage; the old dump is not repeated with them.
  Entry fault = panel.start(Reset::Watchdog);
  CHECK(fault.write && !fault.dump && !fault.earlier);
  fault = panel.start(Reset::Power);
  CHECK(fault.write && !fault.dump);
  ++panel.firmware;
  CHECK(panel.start(Reset::Power).write);
  // A crash whose start was missed, seen at the next one, also after an update.
  panel.dump = 70;
  ++panel.firmware;
  const Entry late = panel.start(Reset::Watchdog);
  CHECK(late.write && late.dump && late.earlier);
  CHECK(!panel.start(Reset::Normal).write);
  // A crash that left no dump.
  panel.dump = 0;
  fault = panel.start(Reset::Crash);
  CHECK(fault.write && !fault.dump);
  std::printf("OK\n");
}
`,
});
if (ran !== null) assert.match(ran, /^OK$/m);

const log = readRepoFile('src/core/diagnostics/crash_log.cpp').replace(/\r\n?/g, '\n');
// The firmware is remembered before a start without an entry returns.
assert.match(log, /if \(!entry\.write && !first_start\) \{\s*free\(summary\);\s*return;\s*\}\s*Device::ScopedStorageWrite storage_write;\s*state\.firmware = FW_VERSION;\s*if \(entry\.dump\) state\.fingerprint = fingerprint;\s*if \(first_start \|\| entry\.dump\) storeState\(state\);\s*if \(!entry\.write\)/);
for (const reason of ['PANIC', 'INT_WDT', 'TASK_WDT', 'CPU_LOCKUP']) {
  assert.match(log.slice(log.indexOf('resetKind(')), new RegExp(`case ESP_RST_${reason}:[\\s\\S]*?return Reset::Crash;`), reason);
}
// Every S3 panel hides its writes, not only the square ones.
assert.doesNotMatch(log, /#if defined\(DEVICE_ESP32_S3_RGB_480\)/);
console.log('Crash log: an update is no crash, and a crash is written down once: PASS');
