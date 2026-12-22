// The graph of a sensor on the panel's own pins stayed empty (user
// 2026-12-18): its tile, its popup and the finger coming down never asked for
// a history, although Home Assistant records the sensor and the Bridge
// answers for it. The real functions run on the host; hardwareIo says that
// the sensor is the panel's own.
import assert from 'node:assert/strict';
import {readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const functions = (file, names) => {
  const found = cppFunctionDefinitions(readRepoFile(file).replace(/\r\n?/g, '\n'));
  return names.map(name => {
    const item = found.find(definition => definition.name === name);
    assert.ok(item, `${file}: ${name}`);
    return item.source;
  }).join('\n\n');
};

const harness = String.raw`
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <string>
struct String {
  std::string text;
  String(const char* value = "") : text(value) {}
  String(unsigned value) : text(std::to_string(value)) {}
  size_t length() const { return text.size(); }
  const char* c_str() const { return text.c_str(); }
  bool startsWith(const char* start) const { return text.rfind(start, 0) == 0; }
  String& operator+=(const char* value) { text += value; return *this; }
  String& operator+=(const String& value) { text += value.text; return *this; }
};
struct { void printf(const char*, ...) {} } Serial;
struct {
  bool isMqttConnected() const { return true; }
  const char* getHistoryRequestTopic() const { return "ht/history/request"; }
  bool mqttEnqueuePublishWithLargeBuffer(const char*, const char* payload, bool, int, bool) {
    std::printf("%s\n", payload);
    return true;
  }
} networkManager;
struct { bool isLocalEntityId(const char*) const { return true; } } hardwareIo;
uint32_t millis() { return 1; }
void normalize_history_range(uint16_t&, uint16_t&, uint16_t&) {}
bool has_valid_local_time_for_history() { return true; }
bool replay_history_response(const char*, uint16_t, uint16_t, uint16_t) { return false; }
bool fresh_history_replay(const char*, uint16_t, uint16_t, uint16_t) { return false; }
bool history_request_on_its_way(const char*, uint16_t, uint16_t, uint16_t) { return false; }
void clear_pending_history_request(const char*) {}
void mark_pending_history_request(const char*, uint32_t, uint16_t, uint16_t, uint16_t) {}
bool is_internal_tab5_entity(const char*) { return false; }
bool queue_history_fallback_for_entity(const char*, bool, const char*, uint16_t, uint16_t, uint16_t) { return false; }

${functions('src/network/mqtt/mqtt_handlers.cpp',
  ['send_history_request', 'mqttPublishHistoryRequest', 'mqttPrefetchHistoryRequest'])
  .replace('void mqttPublishHistoryRequest(const char* entity_id,\n                               uint16_t hours,\n                               uint16_t period_minutes,\n                               uint16_t points)',
    'void mqttPublishHistoryRequest(const char* entity_id, uint16_t hours = 24, uint16_t period_minutes = 5, uint16_t points = 288)')}

${functions('src/tiles/runtime/tile_renderer.cpp', ['request_tile_graph_history'])}

${functions('src/ui/popups/sensor/sensor_popup.cpp', ['should_request_history'])}

int main() {
  const char* entity = "sensor.test_panel_bath_temperature";
  request_tile_graph_history(entity);
  mqttPublishHistoryRequest(entity, 6, 1, 360);
  mqttPrefetchHistoryRequest(entity, 1, 1, 60);
  std::printf("popup %d %d\n", should_request_history(entity), should_request_history("__preload"));
  (void)hardwareIo.isLocalEntityId(entity);
}
`;

const output = compileAndRun({label: 'History of the panel\'s own sensors', harness});
if (output !== null) {
  const ask = (hours, minutes, points) =>
    `{"entity_id":"sensor.test_panel_bath_temperature","hours":${hours},"period_minutes":${minutes},"points":${points},"stat":"mean"}`;
  assert.deepEqual(output.trim().split('\n'),
    [ask(24, 5, 288), ask(6, 1, 360), ask(1, 1, 60), 'popup 1 0'],
    'the tile, the popup and the finger on the tile ask');
  console.log('Sensors on the panel\'s own pins ask for their history like any other');
}
