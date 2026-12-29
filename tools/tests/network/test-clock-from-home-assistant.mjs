// A panel kept off the internet takes the time from Home Assistant (#211: the
// head showed no time, the Clock no hands and the Calendar "--" after a power
// cut). A time server that answers stays the first choice.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const output = compileAndRun({label: 'Clock from Home Assistant', harness: `
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "src/network/bridge/bridge_clock_rule.h"
using bridge_clock::Asker;
static long long read(const char* json) {
  int64_t at = 0;
  return bridge_clock::parse(json, (int)strlen(json), at) ? (long long)at : -1;
}
// The seconds at which it asks, looked at every two seconds like the loop does.
template <class Step> static std::vector<unsigned> asked(uint32_t start, unsigned seconds, Step step) {
  Asker asker; std::vector<unsigned> out;
  for (unsigned s = 0; s <= seconds; s += 2) if (step(asker, s, start + s * 1000)) out.push_back(s);
  return out;
}
static void print(const char* name, const std::vector<unsigned>& list) {
  std::printf("%s", name); for (unsigned s : list) std::printf(" %u", s); std::printf("\\n");
}
int main() {
  assert(read("{\\"utc_ms\\":1767031234567}") == 1767031234567LL);
  assert(read("{ \\"utc_ms\\": 1767031234567 }") == 1767031234567LL);
  for (const char* bad : {"", "{}", "null", "{\\"utc_ms\\":null}", "{\\"utc_ms\\":\\"1767031234567\\"}", "{\\"utc_ms\\":0}",
                          "{\\"utc_ms\\":-5}", "{\\"utc_ms\\":1767031234}", "{\\"utc_ms\\":99999999999999999999}"}) assert(read(bad) == -1);
  // Without the internet and without an answer (an older Bridge).
  for (uint32_t start : {0u, 0xFFFFF000u}) {
    print("silent", asked(start, 9000, [](Asker& a, unsigned, uint32_t now) { return a.due(now, true); }));
    // Without the internet, the Bridge answers at once.
    print("answered", asked(start, 9000, [](Asker& a, unsigned, uint32_t now) { const bool ask = a.due(now, true); if (ask) a.settle(now); return ask; }));
    // A time server answers after two seconds and every hour.
    print("server", asked(start, 40000, [](Asker& a, unsigned s, uint32_t now) { if (s % 3600 == 2) a.server_answered(now); return a.due(now, true); }));
    // It answers until 10000 s, then the internet is gone.
    print("gone", asked(start, 30000, [](Asker& a, unsigned s, uint32_t now) { if (s % 3600 == 2 && s < 10000) a.server_answered(now); const bool ask = a.due(now, true); if (ask) a.settle(now); return ask; }));
    // The Bridge comes after a minute.
    print("late", asked(start, 200, [](Asker& a, unsigned s, uint32_t now) { const bool ask = a.due(now, s >= 60); if (ask) a.settle(now); return ask; }));
  }
}`});
if (output !== null) {
  const lines = output.trim().split(/\r?\n/).map(line => line.split(' '));
  assert.equal(lines.length, 10);
  for (const [name, ...times] of lines) {
    const at = times.map(Number);
    if (name === 'silent') assert.deepEqual(at, [6, 16, 46, 166, 3766, 7366], 'a few times, then once an hour');
    if (name === 'answered') assert.deepEqual(at, [6, 3606, 7206]);
    if (name === 'server') assert.deepEqual(at, [], 'a time server that answers keeps the Bridge out of it');
    if (name === 'gone') assert.ok(at[0] === 7202 + 3 * 3600 && at[1] === at[0] + 3600, `three hours after its last answer: ${at}`);
    if (name === 'late') assert.deepEqual(at, [66]);
  }
}

const read = file => readRepoFile(file).replace(/\r\n/g, '\n');
const network = read('src/network/network_manager.cpp');
assert.match(network, /time_request_topic_ = base \+ "\/time\/request";\n\s*time_response_topic_ = base \+ "\/time\/response";/);
assert.match(network, /mqtt_client\.subscribe\(time_response_topic_\.c_str\(\)\);/);
assert.match(read('src/network/mqtt/mqtt_handlers.cpp'), /strcmp\(topic, time_topic\) == 0\) \{\n\s*bridge_clock::take\(/);
assert.match(read('src/ui/ui_manager.cpp'), /void UIManager::serviceNtpSync\(\) \{[\s\S]{0,120}bridge_clock::begin\(\);\n\s*bridge_clock::service\(\);[\s\S]*?configTzTime\(/,
  'it hears the first answer of a server');
const clock = read('src/network/bridge/bridge_clock.cpp');
// A computer's clock is never touched (Windows program, browser, Linux).
assert.match(clock, /#if defined\(ESP_PLATFORM\)\n#include <esp_sntp\.h>\n#define BRIDGE_CLOCK_SETS_TIME 1\n#else/);
assert.match(clock, /void take\([^)]*\) \{\n#if BRIDGE_CLOCK_SETS_TIME[\s\S]*settimeofday/);
assert.ok(!/ESP_PLATFORM/.test(read('pc/CMakeLists.txt')));
console.log('Clock: from Home Assistant only while no time server answers.');
