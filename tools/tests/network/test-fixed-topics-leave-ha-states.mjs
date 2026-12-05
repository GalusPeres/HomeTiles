// A fixed topic route runs before the tile routes and ends the dispatch
// (processMqttMessage: processed_static -> return). A fixed topic under the
// Home Assistant state prefix therefore swallowed every state of that entity:
// the old "sensor/og_wohnbereich_sensor_temperatur/state" route discarded the
// states of a Sensor tile showing that entity, which kept the value of the
// last configuration while its popup (History answer) showed the right one.
// The real registry must not place any fixed topic under the state prefix.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const compiler = [process.env.CXX, 'clang++', 'g++'].filter(Boolean)
  .find(c => spawnSync(c, ['--version']).status === 0);
if (!compiler) {
  console.log('SKIP: fixed topic registry check needs a host C++ compiler');
  process.exit(0);
}

const out = path.join(root, 'build/tests/fixed-topics-leave-ha-states');
const stubs = path.join(out, 'stubs');
fs.mkdirSync(stubs, {recursive: true});
fs.writeFileSync(path.join(stubs, 'Arduino.h'), `#pragma once
#include <cstddef>
#include <cstdint>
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
  bool startsWith(const String& prefix) const { return compare(0, prefix.size(), prefix) == 0; }
  void remove(size_t index) { erase(index); }
};
`);

const cpp = `
#include "src/network/mqtt/mqtt_topics.h"
#include <iostream>
int main() {
  struct Case { const char* base; const char* prefix; } cases[] = {
    {"", ""}, {"hometiles_v2", "ha/statestream"}, {"panel/", "homeassistant/"}};
  int checked = 0;
  for (const Case& c : cases) {
    MqttTopicRegistry registry;
    TopicSettings settings;
    settings.device_base = c.base;
    settings.ha_prefix = c.prefix;
    registry.begin(settings);
    const String states = registry.haPrefix() + "/";
    for (size_t k = 0; k < static_cast<size_t>(TopicKey::COUNT); ++k) {
      const String topic = registry.topic(static_cast<TopicKey>(k));
      if (topic.startsWith(states)) {
        std::cerr << "Fixed topic " << k << " lies under the state prefix and would swallow "
                  << "a tile's entity states: " << topic << "\\n";
        return 1;
      }
      ++checked;
    }
  }
  std::cout << "Fixed topics leave Home Assistant states to the tile routes (" << checked << " topics)\\n";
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
