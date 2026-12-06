// Up to v0.9.8 every panel published two temperatures retained every 30
// seconds, "{base}/sensor/outside_c" = 21.7 and "{base}/sensor/inside_c" =
// 22.4. Nothing measured them: they were the start values of two variables
// from the project's first days, which the panel also subscribed to and read
// back. Runs the real snapshot and discovery functions against the real topic
// registry: a panel publishes only what it measured, and the broker is told
// once per connection to forget the two old retained values.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const compiler = [process.env.CXX, 'clang++', 'g++'].filter(Boolean)
  .find(c => spawnSync(c, ['--version']).status === 0);
if (!compiler) {
  console.log('SKIP: measured sensor values check needs a host C++ compiler');
  process.exit(0);
}

const source = fs.readFileSync(path.join(root, 'src/network/mqtt/mqtt_handlers.cpp'), 'utf8');
const definitions = cppFunctionDefinitions(source);
const fn = name => {
  const found = definitions.find(d => d.name === name);
  assert.ok(found, `${name} is missing in mqtt_handlers.cpp`);
  return found.source;
};
const functions = [fn('mqttPublishHomeSnapshot'), fn('mqttPublishDiscovery')].join('\n\n');
// File-scope variables the two functions read, with the start values the
// firmware gives them.
const globals = [...new Set(functions.match(/\bg_\w+/g) ?? [])].map(name => {
  const line = source.match(new RegExp(`^static\\s+[\\w:<>]+\\s+${name}\\s*=[^;\\n]*;`, 'm'));
  assert.ok(line, `start value of ${name} not found`);
  return line[0];
}).join('\n');

const out = path.join(root, 'build/tests/panel-publishes-measured-values');
const stubs = path.join(out, 'stubs');
fs.mkdirSync(stubs, {recursive: true});
fs.writeFileSync(path.join(stubs, 'Arduino.h'), `#pragma once
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
class String : public std::string {
 public:
  String() = default;
  String(const char* value) : std::string(value ? value : "") {}
  String(const std::string& value) : std::string(value) {}
  bool isEmpty() const { return empty(); }
  bool endsWith(const char* suffix) const {
    const size_t n = std::strlen(suffix);
    return size() >= n && compare(size() - n, n, suffix) == 0;
  }
  void remove(size_t index) { erase(index); }
};
`);

const cpp = `
#include "src/network/mqtt/mqtt_topics.h"
#include <iostream>
#include <vector>

struct Publish { std::string topic; std::string payload; bool retain; };
static std::vector<Publish> g_published;
struct {
  bool isMqttConnected() { return true; }
  bool mqttEnqueuePublish(const char* topic, const char* payload, bool retain) {
    g_published.push_back({topic ? topic : "", payload ? payload : "", retain});
    return true;
  }
} networkManager;
struct { void println(const char*) {} } Serial;

static bool g_test_battery = false;
static bool batteryStateSupportsMeasurement() { return g_test_battery; }
static bool batteryStateHasDisplayPercent() { return true; }
static int readBatterySocPercent() { return 57; }
static void buildDeviceId(char* out, size_t size) { snprintf(out, size, "aabbccddeeff"); }
static char* dtostrf(double value, int, unsigned precision, char* out) {
  sprintf(out, "%.*f", static_cast<int>(precision), value);
  return out;
}

${globals}

${functions}

static int fail(const std::string& why) { std::cerr << why << "\\n"; return 1; }

int main() {
  TopicSettings settings;
  settings.device_base = "panel";
  mqttTopics.begin(settings);

  // No fixed topic under {base}/sensor/ but the battery level.
  for (size_t k = 0; k < static_cast<size_t>(TopicKey::COUNT); ++k) {
    const std::string topic = mqttTopics.topic(static_cast<TopicKey>(k));
    if (topic.rfind("panel/sensor/", 0) == 0 && topic != "panel/sensor/soc_pct") {
      return fail("Fixed sensor topic without a measurement behind it: " + topic);
    }
  }

  // A panel without a battery has nothing to report.
  mqttPublishHomeSnapshot();
  for (const Publish& p : g_published) {
    if (!p.payload.empty()) {
      return fail("A panel that measures nothing published " + p.topic + " = " + p.payload);
    }
  }

  // A panel with a battery reports its level, and only that.
  g_published.clear();
  g_test_battery = true;
  mqttPublishHomeSnapshot();
  if (g_published.size() != 1 || g_published[0].topic != "panel/sensor/soc_pct" ||
      g_published[0].payload != "57" || !g_published[0].retain) {
    std::string seen;
    for (const Publish& p : g_published) seen += " " + p.topic + "=" + p.payload;
    return fail("A battery panel must publish its level only, published:" + seen);
  }

  // Each connection clears the two old retained values on the broker.
  g_published.clear();
  mqttPublishDiscovery();
  for (const char* topic : {"panel/sensor/outside_c", "panel/sensor/inside_c"}) {
    bool cleared = false;
    for (const Publish& p : g_published) {
      if (p.topic == topic && p.payload.empty() && p.retain) cleared = true;
    }
    if (!cleared) return fail(std::string("The broker keeps the old invented value of ") + topic);
  }
  std::cout << "The panel publishes measured values only and clears the two old ones\\n";
  return 0;
}
`;
const cppPath = path.join(out, 'test.cpp');
fs.writeFileSync(cppPath, cpp);
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
let result = spawnSync(compiler, ['-std=c++17', '-I', stubs, '-I', root, cppPath,
  path.join(root, 'src/network/mqtt/mqtt_topics.cpp'), '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
console.log(result.stdout.trim());
