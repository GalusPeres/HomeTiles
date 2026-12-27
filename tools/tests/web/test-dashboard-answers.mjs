// A question of Home Assistant to the panel whose answer got lost cost twenty
// seconds (Guition S3, 2 of some 1000 after a start or a save, 2026-12-27). The
// Bridge asks again under the same id; the panel's own functions send the
// answer once more and never do a change twice.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

import {repoRoot} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const remote = fs.readFileSync(path.join(repoRoot, 'src/web/server/handlers/web_admin_remote.cpp'), 'utf8').replace(/\r\n/g, '\n');
const fn = name => {
  const found = cppFunctionDefinitions(remote).filter(one => one.name === name);
  assert.equal(found.length, 1, name);
  return found[0].source;
};
const constant = name => remote.match(new RegExp(`constexpr \\w+ ${name} = [^;]+;`))[0];

const receive = fn('handleMqttMessage');
assert.ok(receive.indexOf('if (asked_before(id)) return true;') > receive.indexOf('valid_id('), 'a real id first');
assert.ok(receive.indexOf('if (asked_before(id)) return true;') < receive.indexOf('new (std::nothrow) Request()'), 'before it waits a second time');
assert.match(fn('info'), /doc\["resend"\] = true;/, 'the Bridge repeats a change only when it reads this');

const said = compileAndRun({label: 'Answers asked for again', files: {'fakes.h': `#pragma once
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <vector>
struct String : std::string { using std::string::string; String() {} String(const std::string& s) : std::string(s) {} };
inline String operator+(const String& a, const char* b) { return String(std::string(a) + b); }
struct { template <typename... A> void printf(const char*, A...) {} } Serial;
inline uint32_t now_ms = 1000;
inline uint32_t millis() { return now_ms; }
struct PsramBytes { std::string bytes; const uint8_t* data() const { return (const uint8_t*)bytes.data(); } size_t size() const { return bytes.size(); }
  bool failed() const { return false; } void reset() { bytes.clear(); } };
struct HomeTilesNetworkManager { enum class StreamPublishResult { Pending, Sent, Failed };
  std::vector<std::string> out; bool connected = true, queue_full = false, active = false, lost_stream = false; int busy = 0; std::string topic; const uint8_t* bytes = nullptr; size_t size = 0;
  bool mqttEnqueuePublish(const char* t, const uint8_t* b, size_t n, bool) { if (queue_full) return false; out.push_back(std::string(t) + "=" + std::string((const char*)b, n).substr(0, 12)); return true; }
  bool mqttStreamPublishSubmit(const char* t, const uint8_t* b, size_t n, uint32_t) { if (!connected || active) return false; active = true; busy = 3; topic = t; bytes = b; size = n; return true; }
  StreamPublishResult mqttStreamPublishWait(uint32_t, bool) { assert(active); if (--busy > 0) return StreamPublishResult::Pending; active = false;
    if (!connected || lost_stream) { lost_stream = false; return StreamPublishResult::Failed; }
    out.push_back(topic + "=" + std::string((const char*)bytes, size).substr(0, 12)); return StreamPublishResult::Sent; } };
inline HomeTilesNetworkManager networkManager;
struct { String deviceBase() const { return "p"; } } mqttTopics;
struct WebAdminServer {}; struct Route { void (*run)(WebAdminServer&); };
`}, harness: `
#include "fakes.h"
${['kIdChars', 'kShortAnswer', 'kSendWithinMs', 'kLogPrefix'].map(name => name === 'kLogPrefix' ? remote.match(/constexpr const char\* kLogPrefix = [^;]+;/)[0] : constant(name)).join('\n')}
struct Request { char id[kIdChars + 1]; };
constexpr int kWaiting = 4;
Request* g_waiting[kWaiting] = {};
${remote.match(/PsramBytes g_answer;\n[\s\S]*?uint32_t g_answer_ms = 0;/)[0]}
${fn('forget_answer')}
${fn('send_step')}
${fn('asked_before')}
static const char* const kId = "0123456789abcdef"; static const char* const kNext = "fedcba9876543210";
// As service(): run, then a step per pass of the loop.
static void answer(const char* id, size_t size) { g_answer.reset(); memcpy(g_answer_id, id, 17); g_answer.bytes = "200 a/b" + std::string(size, 'x'); g_answer_ms = now_ms; g_answering = true; send_step(); }
static void passes(int n) { while (n--) { now_ms += 5; if (g_answering) send_step(); } }
int main() {
  auto& net = networkManager;
  for (const size_t size : {size_t{50}, kShortAnswer + 1000}) {
    net.out.clear();
    answer(kId, size); passes(10);
    assert(net.out.size() == 1 && !g_answering && net.out[0].rfind("p/stat/dashboard/0123456789abcdef=200 a/bx", 0) == 0);
    // It got lost on the way: the same bytes once more, and again.
    for (int i = 2; i < 5; ++i) { assert(asked_before(kId)); passes(10); assert(net.out.size() == (size_t)i && net.out.back() == net.out[0]); }
    // Asked while a long one is on its way: one answer. A short one is out at once.
    answer(kNext, size); assert(asked_before(kNext)); passes(10); assert(net.out.size() == (size > kShortAnswer ? 5u : 6u));
    assert(!asked_before(kId));  // Another question came since.
  }
  // Waiting or running: it stays one.
  Request waiting; memcpy(waiting.id, kId, 17); g_waiting[2] = &waiting; assert(asked_before(kId) && !g_answering); g_waiting[2] = nullptr;
  // A connection that ends under a long answer, or a full queue: later.
  net.out.clear(); net.lost_stream = true; answer(kId, 9000); passes(10); assert(net.out.size() == 1 && !g_answering);
  net.out.clear(); net.connected = false; answer(kId, 9000); passes(100); assert(net.out.empty() && g_answering); net.connected = true; passes(10); assert(net.out.size() == 1);
  net.out.clear(); net.queue_full = true; answer(kId, 10); passes(100); assert(net.out.empty() && g_answering); net.queue_full = false; passes(1); assert(net.out.size() == 1 && !g_answering);
  // Nobody there for good: an end.
  net.connected = false; answer(kId, 9000); now_ms += kSendWithinMs; passes(2); assert(!g_answering); net.connected = true;
  forget_answer(); assert(!asked_before(kId) && !g_answer.size());
  printf("ok");
}
`});
if (said !== null) assert.equal(said, 'ok');
// The answer is kept longer than the Bridge asks (dashboard_link.py TIMEOUT_S = 20).
assert.ok(+remote.match(/kKeepAnswerMs = (\d+)/)[1] > 20000);
console.log('PASS: a question that comes again gets its answer again, and a change is done once');
