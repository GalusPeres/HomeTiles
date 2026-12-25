// The finger comes before the browser: while the panel is touched the Web
// Admin's next request waits, a folder's answer takes the loop 0.25 to 0.35 s
// (2026-12-25). A finger that stays down lets one through now and then.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const out = compileAndRun({
  label: 'web touch first',
  harness: `#include <cstdio>
#include "src/web/server/web_touch_first.h"
// Requests that go through in 10 s of a loop pass every 5 ms; touched(ms) says when.
template <typename Touched>
void run(const char* name, uint32_t start, Touched touched) {
  WebTouchFirst first;
  uint32_t last_touch = start - 100000, through = 0, longest = 0, waited_from = 0;
  bool waiting = false;
  for (uint32_t ms = 0; ms < 10000; ms += 5) {
    const uint32_t now = start + ms;
    if (touched(ms)) last_touch = now;
    if (first.waits(now, last_touch)) {
      if (!waiting) { waiting = true; waited_from = ms; }
      if (ms - waited_from + 5 > longest) longest = ms - waited_from + 5;
    } else {
      waiting = false;
      ++through;
    }
  }
  std::printf("%s %u %u\\n", name, static_cast<unsigned>(through), static_cast<unsigned>(longest));
}
int main() {
  run("untouched", 5000, [](uint32_t) { return false; });
  run("tap", 5000, [](uint32_t ms) { return ms >= 1000 && ms < 1100; });
  run("held", 5000, [](uint32_t) { return true; });
  // The clock wraps after 49 days.
  run("wrap", 0xFFFFFFFFu - 1050, [](uint32_t ms) { return ms >= 1000 && ms < 1100; });
}
`,
});
if (out !== null) {
  const [untouched, tap, held, wrap] = out.trim().split('\n').map((line) => line.split(' ').slice(1).map(Number));
  assert.deepEqual(untouched, [2000, 0]);
  assert.ok(tap[1] >= 390 && tap[1] <= 400, `a tap: ${tap[1]} ms`);
  assert.deepEqual(wrap, tap, 'also when the clock wraps');
  assert.ok(held[0] >= 6 && held[0] <= 7 && held[1] === 1500, `held down: ${held}`);
}
const admin = readRepoFile('src/web/server/web_admin.cpp').replace(/\r\n/g, '\n');
assert.match(admin, /void WebAdminServer::handle\(\) \{\n  if \(!running\) return;\n[\s\S]{0,400}?if \(s_touch_first\.waits\(millis\(\), displayManager\.getLastActivityTime\(\)\)\) \{\n    webAdminServiceOta\(\);\n    return;\n  \}\n[\s\S]*?server\.handleClient\(\);/,
  'before the next request, the update goes on');
console.log('Web Admin: the finger first, 0.4 s after a tap, once every 1.5 s while held');
