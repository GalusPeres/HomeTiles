// The open Sensor popup's value stood still beside its tile (2026-12-22, a
// DHT on the panel's pins). One value waits for the popup's next pass: the
// humidity, queued right after the temperature, took its place. And a stored
// history answer put its older value over the one the panel had.
import assert from 'node:assert/strict';
import {readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const source = readRepoFile('src/ui/popups/sensor/sensor_popup.cpp').replace(/\r\n?/g, '\n');
const definitions = cppFunctionDefinitions(source);
const fn = name => definitions.find(item => item.name === name)?.source ?? '';
const pending = source.match(/struct PendingValueUpdate \{[\s\S]*?\n\};/)?.[0];
assert.ok(pending && fn('queue_sensor_popup_value'));

const output = compileAndRun({label: 'Sensor popup value queue', harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <string>
struct String {
  std::string text;
  String(const char* value = "") : text(value) {}
  bool equalsIgnoreCase(const String& other) const { return text == other.text; }
};
struct SensorPopupContext { String entity_id; bool visible = false; };
struct SensorPopupInit { String entity_id; };
SensorPopupContext* g_sensor_popup_ctx = nullptr;
SensorPopupInit g_pending_sensor_init;
bool g_sensor_open_pending = false;
bool is_popup_visible(SensorPopupContext* ctx) { return ctx->visible; }
${pending}
PendingValueUpdate g_pending_value;
${fn('shown_entity')}
${fn('queue_sensor_popup_value')}

void pass(const char* label) {
  g_pending_value = PendingValueUpdate{};
  queue_sensor_popup_value("sensor.bath_temperature", "21.5", "C", 0xFF);
  queue_sensor_popup_value("sensor.bath_humidity", "45.3", "%", 0xFF);
  std::printf("%s: %s\n", label, g_pending_value.valid ? g_pending_value.value.text.c_str() : "-");
}

int main() {
  pass("no popup");
  SensorPopupContext popup;
  g_sensor_popup_ctx = &popup;
  popup.entity_id = "sensor.bath_temperature";
  pass("closed");
  popup.visible = true;
  pass("temperature");
  popup.entity_id = "sensor.bath_humidity";
  pass("humidity");
  popup.entity_id = "sensor.other";
  pass("other");
  // Opening: the shell shows, the body still has the last entity.
  g_sensor_open_pending = true;
  g_pending_sensor_init.entity_id = "sensor.bath_temperature";
  pass("opening");
}
`});
if (output !== null) {
  assert.deepEqual(output.trim().split('\n'),
    ['no popup: -', 'closed: -', 'temperature: 21.5', 'humidity: 45.3', 'other: -', 'opening: 21.5']);
}

const apply = fn('apply_history_payload');
assert.ok(apply.includes('const String live = haBridgeConfig.findSensorInitialValue(ctx->entity_id);') &&
  apply.includes('update_value_label(ctx, live.length() ? live : String(doc["current"].as<const char*>()), ctx->unit);'),
  'the value the panel has goes before the answer\'s');
console.log('The open Sensor popup follows its own entity');
