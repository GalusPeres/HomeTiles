// Push buttons, rotary encoders, DHT sensors and LED strips on the I/O page:
// the real src/io/hardware_io.cpp runs on the host with a file system, a
// network and pins of its own. Saving, restarting, renaming, events, readings,
// light commands and the announcement to the Bridge. Two things must never break an existing setup: firmware
// before v0.9.12 refuses a stored list with a type it does not know (its
// relays would be gone after a downgrade), and a Bridge before v0.9.12 refuses
// a whole "local_io" announcement for the same reason.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

import {repoRoot} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const arduinoJson = [process.env.ARDUINOJSON_INCLUDE,
  path.join(os.homedir(), 'Arduino/libraries/ArduinoJson/src'),
  path.join(os.homedir(), 'Documents/Arduino/libraries/ArduinoJson/src'),
  path.join(repoRoot, 'third_party/ArduinoJson/src')]
  .filter(Boolean).find(folder => fs.existsSync(path.join(folder, 'ArduinoJson.h')));
if (!arduinoJson) {
  console.log('SKIP: the hardware I/O test needs the ArduinoJson library');
  process.exit(0);
}

const files = {
  'Arduino.h': String.raw`
#pragma once
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
class String {
 public:
  String(const char* value = "") : text_(value ? value : "") {}
  explicit String(int value) : text_(std::to_string(value)) {}
  explicit String(unsigned value) : text_(std::to_string(value)) {}
  const char* c_str() const { return text_.c_str(); }
  size_t length() const { return text_.size(); }
  void reserve(size_t size) { text_.reserve(size); }
  char charAt(size_t i) const { return i < text_.size() ? text_[i] : '\0'; }
  bool concat(const char* value) { text_ += value; return true; }
  String& operator+=(const String& value) { text_ += value.text_; return *this; }
  String& operator+=(const char* value) { text_ += value; return *this; }
  String& operator+=(char value) { text_ += value; return *this; }
  friend String operator+(String left, const String& right) { return left += right; }
  friend String operator+(String left, const char* right) { return left += right; }
  bool operator==(const String& other) const { return text_ == other.text_; }
  bool operator==(const char* other) const { return text_ == other; }
  bool equalsIgnoreCase(const String& other) const {
    String left = *this, right = other;
    left.toLowerCase();
    right.toLowerCase();
    return left == right;
  }
  void toLowerCase() { for (char& c : text_) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); }
  void trim() {
    while (!text_.empty() && std::isspace(static_cast<unsigned char>(text_.back()))) text_.pop_back();
    while (!text_.empty() && std::isspace(static_cast<unsigned char>(text_.front()))) text_.erase(0, 1);
  }
 private:
  std::string text_;
};
using std::min;
#define constrain(value, low, high) ((value) < (low) ? (low) : ((value) > (high) ? (high) : (value)))
inline size_t host_strlcpy(char* to, const char* from, size_t size) {
  if (size) std::snprintf(to, size, "%s", from);
  return std::strlen(from);
}
#define strlcpy host_strlcpy
inline char* dtostrf(double value, int width, unsigned precision, char* out) {
  std::sprintf(out, "%*.*f", width, static_cast<int>(precision), value);
  return out;
}
extern uint32_t g_now;
inline uint32_t millis() { return g_now; }
inline void delayMicroseconds(unsigned) {}
inline void noInterrupts() {}
inline void interrupts() {}
struct SerialHost {
  void println(const char*) {}
  void printf(const char* format, ...) {
    char text[256];
    va_list values;
    va_start(values, format);
    std::vsnprintf(text, sizeof(text), format, values);
    va_end(values);
    std::printf("log\t%s", text);
  }
};
extern SerialHost Serial;
`,
  ...(process.platform === 'win32' ? {'strings.h': '#pragma once\n#include <string.h>\n#define strcasecmp _stricmp\n'} : {}),
  'FS.h': String.raw`
#pragma once
#include <Arduino.h>
#include <map>
#define FILE_READ "r"
#define FILE_WRITE "w"
namespace fs {
struct File {
  std::string* text = nullptr;
  size_t at = 0;
  explicit operator bool() const { return text != nullptr; }
  size_t size() const { return text->size(); }
  size_t available() const { return text->size() - at; }
  int read() { return (*text)[at++]; }
  size_t print(const String& value) { *text = value.c_str(); return value.length(); }
  void flush() {}
  void close() {}
};
struct FS {
  std::map<std::string, std::string> files;
  bool exists(const char* name) { return files.count(name) != 0; }
  bool mkdir(const char* name) { files[name] = ""; return true; }
  bool remove(const char* name) { return files.erase(name) != 0; }
  bool rename(const char* from, const char* to) {
    if (!exists(from)) return false;
    files[to] = files[from]; files.erase(from); return true;
  }
  File open(const char* name, const char* mode) {
    File file;
    if (*mode == 'w') files[name] = "";
    if (exists(name)) file.text = &files[name];
    return file;
  }
};
}  // namespace fs
`,
  'driver/gpio.h': String.raw`
#pragma once
#include <cstdint>
typedef int gpio_num_t;
enum { GPIO_MODE_INPUT, GPIO_MODE_OUTPUT, GPIO_MODE_INPUT_OUTPUT_OD };
enum { GPIO_PULLUP_DISABLE, GPIO_PULLDOWN_DISABLE, GPIO_INTR_DISABLE, GPIO_FLOATING };
struct gpio_config_t { uint64_t pin_bit_mask; int mode, pull_up_en, pull_down_en, intr_type; };
extern int g_level[64];
inline void gpio_set_level(gpio_num_t pin, int level) { g_level[pin] = level; }
inline int gpio_get_level(gpio_num_t) { return 1; }
inline void gpio_set_direction(gpio_num_t, int) {}
inline void gpio_set_pull_mode(gpio_num_t, int) {}
inline void gpio_config(const gpio_config_t*) {}
`,
  'src/devices/device.h': String.raw`
#pragma once
#include <FS.h>
#include "src/devices/hardware_io_profile.h"
namespace Device {
struct Profile { const char* key; HardwareIoProfile hardware_io; };
const Profile& profile();
inline const char* displayName() { return "Test Panel"; }
inline bool storageReady() { return true; }
inline fs::FS& storageFS() { static fs::FS storage; return storage; }
}  // namespace Device
`,
  'src/network/bridge/ha_bridge_config.h': String.raw`
#pragma once
#include <Arduino.h>
struct BridgeConfigHost {
  void updateEntityMeta(const String& entity, const String&, const char* unit, const char*) { std::printf("unit\t%s\t%s\n", entity.c_str(), unit); }
  void updateSensorValue(const String& entity, const char* value) { std::printf("value\t%s\t%s\n", entity.c_str(), value); }
};
extern BridgeConfigHost haBridgeConfig;
`,
  'src/network/mqtt/mqtt_topics.h': '#pragma once\n#include <Arduino.h>\nstruct TopicsHost { String deviceBase() const { return "ht"; } };\nextern TopicsHost mqttTopics;\n',
  'src/network/network_manager.h': String.raw`
#pragma once
#include <Arduino.h>
struct NetworkHost {
  bool connected = false;
  bool isMqttConnected() const { return connected; }
  bool mqttEnqueuePublish(const char* topic, const char* payload, bool retain) {
    std::printf("publish\t%s\t%s\t%d\n", topic, payload, retain); return true;
  }
  bool mqttEnqueueSubscribe(const char*) { return true; }
  bool mqttEnqueueUnsubscribe(const char*) { return true; }
};
extern NetworkHost networkManager;
`,
  'Preferences.h': String.raw`
#pragma once
#include <map>
#include <string>
#include <vector>
struct Preferences {
  static std::map<std::string, std::vector<uint8_t>>& store() { static std::map<std::string, std::vector<uint8_t>> s; return s; }
  bool open = false;
  bool begin(const char*, bool read_only) { open = !read_only || !store().empty(); return open; }
  size_t getBytes(const char* key, void* out, size_t size) {
    auto it = store().find(key);
    if (it == store().end() || it->second.size() != size) return 0;
    std::memcpy(out, it->second.data(), size);
    return size;
  }
  size_t putBytes(const char* key, const void* data, size_t size) {
    std::printf("saved\t%s\n", key);
    store()[key].assign(static_cast<const uint8_t*>(data), static_cast<const uint8_t*>(data) + size);
    return size;
  }
  void end() {}
};
`,
  'src/core/config/config_manager.h': '#pragma once\nstruct DeviceConfig { char language[8] = "de"; };\nstruct ConfigHost { DeviceConfig config; const DeviceConfig& getConfig() const { return config; } };\nextern ConfigHost configManager;\n',
  'src/core/i18n/i18n.h': '#pragma once\nnamespace i18n {\nstruct Strings { const char* admin_io_temperature; const char* tile_icon_color_preset_humidity; };\ninline const Strings& strings(const char*) { static const Strings s{"Temperatur", "Luftfeuchte"}; return s; }\n}\n',
  'src/ui/tabs/tiles/tab_tiles_unified.h': String.raw`
#pragma once
enum class GridType { TAB0, TAB1, TAB2, SCREENSAVER };
inline void tiles_update_sensor_by_entity(GridType, const char*, const char*) {}
`,
};

const harness = String.raw`
#define ARDUINOJSON_ENABLE_ARDUINO_STRING 1
#define ARDUINOJSON_ENABLE_PROGMEM 0
#define ARDUINOJSON_ENABLE_ARDUINO_STREAM 0
#define ARDUINOJSON_ENABLE_ARDUINO_PRINT 0
#include "src/io/hardware_io.cpp"
#include <deque>
#include <iostream>

uint32_t g_now = 1000;
SerialHost Serial;
int g_level[64] = {};
BridgeConfigHost haBridgeConfig;
TopicsHost mqttTopics;
NetworkHost networkManager;
ConfigHost configManager;

namespace dht_reader {
static std::deque<std::pair<Result, dht_frame::Values>> g_answers;
static int8_t g_open = 0;
int8_t open(int8_t gpio, bool dht11) { std::printf("open\tdht%d %d\n", dht11 ? 11 : 22, gpio); return g_open++; }
void close(int8_t slot) { std::printf("close\tdht %d\n", slot); }
bool start(int8_t) { return true; }
Result take(int8_t, dht_frame::Values& out) {
  if (g_answers.empty()) return Result::Busy;
  const auto answer = g_answers.front();
  g_answers.pop_front();
  out = answer.second;
  return answer.first;
}
}  // namespace dht_reader

namespace led_strip {
static int8_t g_open = 0;
int8_t open(int8_t gpio, led_effects::Model model, uint16_t count, uint16_t supply_ma) {
  std::printf("open\tled %d %d %u %u\n", gpio, static_cast<int>(model), count, supply_ma);
  return g_open++;
}
void close(int8_t slot) { std::printf("close\tled %d\n", slot); }
void set(int8_t slot, const led_effects::Light& l) {
  std::printf("strip\t%d %s %u %u,%u,%u %s %u\n", slot, l.on ? "on" : "off", l.brightness, l.color.r, l.color.g, l.color.b,
              led_effects::name(l.effect), l.speed);
}
}  // namespace led_strip

namespace Device {
// Six free header pins and one relay on the board.
constexpr HardwareIoPinOption kPins[] = {
    {1, kHardwareIoPinSwitch | kHardwareIoPinTemperature, "GPIO 1"},
    {2, kHardwareIoPinSwitch | kHardwareIoPinTemperature, "GPIO 2"},
    {3, kHardwareIoPinSwitch | kHardwareIoPinTemperature, "GPIO 3"},
    {4, kHardwareIoPinSwitch | kHardwareIoPinTemperature, "GPIO 4"},
    {5, kHardwareIoPinSwitch | kHardwareIoPinTemperature, "GPIO 5"},
    {6, kHardwareIoPinSwitch | kHardwareIoPinTemperature, "GPIO 6"},
    {7, kHardwareIoPinSwitch | kHardwareIoPinTemperature, "GPIO 7"},
    {8, kHardwareIoPinSwitch | kHardwareIoPinTemperature, "GPIO 8"},
    {9, kHardwareIoPinSwitch | kHardwareIoPinTemperature, "GPIO 9"},
    {10, kHardwareIoPinSwitch | kHardwareIoPinTemperature, "GPIO 10"},
    {40, kHardwareIoPinSwitch | kHardwareIoPinOnboard, "Relay"},
};
const Profile& profile() {
  static Profile value = [] {
    Profile p{"test_panel", {}};
    p.hardware_io.pin_options = kPins;
    p.hardware_io.pin_count = sizeof(kPins) / sizeof(kPins[0]);
    return p;
  }();
  return value;
}
}  // namespace Device

namespace hardware_inputs {
static std::deque<std::pair<int8_t, Event>> g_events;
static int8_t g_slots = 0;
int8_t openButton(int8_t gpio, bool to_ground) { std::printf("open\tbutton %d %s\n", gpio, to_ground ? "ground" : "supply"); return g_slots++; }
int8_t openEncoder(int8_t a, int8_t b, int8_t key) { std::printf("open\tencoder %d %d %d\n", a, b, key); return g_slots++; }
void setEncoder(int8_t slot, bool reversed, uint8_t counts) { std::printf("encoder\t%d %d %u\n", slot, reversed, counts); }
void close(int8_t slot) { std::printf("close\t%d\n", slot); }
bool next(int8_t slot, uint32_t, Event& out) {
  if (g_events.empty() || g_events.front().first != slot) return false;
  out = g_events.front().second;
  g_events.pop_front();
  return true;
}
}  // namespace hardware_inputs

int main() {
  std::string line;
  while (std::getline(std::cin, line)) {
    const std::string command = line.substr(0, line.find('\t'));
    const std::string rest = line.size() > command.size() ? line.substr(command.size() + 1) : "";
    std::printf("> %s\n", command.c_str());
    if (command == "save") {
      String error;
      const bool ok = hardwareIo.replaceFromJson(String(rest.c_str()), error);
      std::printf("save\t%s\n", ok ? "ok" : error.c_str());
    } else if (command == "restart") {
      hardwareIo = HardwareIoManager();
      hardwareIo.load();
      hardwareIo.begin();
    } else if (command == "connect") {
      networkManager.connected = true;
      hardwareIo.subscribeMqttTopics();
    } else if (command == "disconnect") {
      networkManager.connected = false;
    } else if (command == "event") {
      int slot = 0, type = 0, steps = 0;
      std::sscanf(rest.c_str(), "%d %d %d", &slot, &type, &steps);
      hardware_inputs::Event event;
      event.type = static_cast<input_gestures::Event>(type);
      event.steps = static_cast<uint16_t>(steps);
      hardware_inputs::g_events.emplace_back(static_cast<int8_t>(slot), event);
      hardwareIo.service();
    } else if (command == "dht") {
      // "busy" or "fail", or the two values of an answer.
      dht_frame::Values v;
      if (rest == "fail") dht_reader::g_answers.push_back({dht_reader::Result::Failed, v});
      else if (rest != "busy" && std::sscanf(rest.c_str(), "%f %f", &v.temperature, &v.humidity) == 2) dht_reader::g_answers.push_back({dht_reader::Result::Done, v});
      hardwareIo.service();
    } else if (command == "time") {
      g_now += static_cast<uint32_t>(std::atoi(rest.c_str()));
      hardwareIo.service();
    } else if (command == "mqtt") {
      const size_t tab = rest.find('\t');
      const std::string topic = rest.substr(0, tab), body = rest.substr(tab + 1);
      hardwareIo.handleMqttMessage(topic.c_str(), reinterpret_cast<const uint8_t*>(body.data()), body.size());
    } else if (command == "tile") {
      char entity[64] = {}, state[8] = {};
      int pct = -1;
      unsigned color = 0, has_color = 0;
      std::sscanf(rest.c_str(), "%63s %7s %d %u %x", entity, state, &pct, &has_color, &color);
      std::printf("local\t%d\n", hardwareIo.handleLocalLightCommand(entity, state, pct, has_color != 0, color));
    } else if (command == "toggle") {
      std::printf("local\t%d\n", hardwareIo.handleLocalEntityCommand(rest.c_str(), "toggle"));
    } else if (command == "page") {
      std::printf("page\t%s\n", hardwareIo.toJson(true).c_str());
    } else if (command == "file") {
      std::printf("file\t%s\n", Device::storageFS().files["/_hardware_io/config_v1.json"].c_str());
    } else if (command == "announce") {
      String json("{\"x\":1");
      hardwareIo.appendBridgeJson(json);
      std::printf("announce\t%s}\n", json.c_str());
    }
  }
}
`;

const relay = {id: 'switch_1', name: 'Door', type: 'relay', gpio: 40, inverted: false, boot_state: 'on', precision: 1};
const bell = {id: 'button_1', name: 'Bell', type: 'button', gpio: 1, inverted: true, boot_state: 'off', precision: 1};
const knob = {id: 'encoder_1', name: 'Living Room', type: 'encoder', gpio: 2, gpio_b: 3, gpio_key: 4, reversed: true, counts_per_click: 2};
const bath = {id: 'temperature_1', name: 'Bath', type: 'temperature', gpio: 5, precision: 2};
const save = channels => `save\t${JSON.stringify({board_variant: 'standard', channels})}`;
const with_ = (channel, change) => ({...channel, ...change});
const EVENT = {press: 1, double: 2, long: 3, left: 4, right: 5};
const bath2 = {id: 'dht_1', name: 'Bath', type: 'dht', model: 22, gpio: 5, precision: 1};
const strip = {id: 'led_1', name: 'Frame', type: 'led', model: 'ws2812b', count: 60, supply_ma: 2000, gpio: 6, boot_state: 'on'};

const steps = [
  'restart',
  save([bell, relay, knob, bath]),
  'file', 'page', 'announce',
  'restart', 'page',
  'connect',
  `event\t2 ${EVENT.press} 0`, `event\t3 ${EVENT.right} 3`, `event\t3 ${EVENT.left} 1`, `event\t3 ${EVENT.long} 0`, `event\t2 ${EVENT.double} 0`,
  'disconnect', `event\t2 ${EVENT.press} 0`, 'connect',
  // A new name keeps the inputs running; the other way round only changes the reading.
  save([with_(bell, {name: 'Door Bell'}), relay, with_(knob, {reversed: false, counts_per_click: 4}), bath]),
  // The other side or another pin is another connection.
  save([with_(bell, {inverted: false}), relay, with_(knob, {gpio_key: -1}), bath]),
  // Removed: closed, and no retained state to clear.
  save([relay, bath]),
  // Refused.
  save([with_(knob, {gpio_b: 2})]), save([with_(knob, {gpio_key: 3})]), save([with_(knob, {gpio_b: undefined})]),
  save([bell, with_(knob, {gpio_key: 1})]), save([knob, with_(bell, {gpio: 3})]), save([with_(bell, {gpio: 40})]),
  save([with_(knob, {counts_per_click: 3})]),
  save([0, 1, 2, 3, 4].map(i => ({id: `encoder_${i}`, name: `Knob ${i}`, type: 'encoder', gpio: 1 + 2 * i, gpio_b: 2 + 2 * i}))),
  save([0, 1, 2, 3].map(i => ({id: `encoder_${i}`, name: `Knob ${i}`, type: 'encoder', gpio: 1 + 2 * i, gpio_b: 2 + 2 * i}))),
  save([{id: 'led_1', name: 'Light', type: 'led', gpio: 1}]),
  save([{id: 'x_1', name: 'X', type: 'servo', gpio: 1}]),
  // A DHT22 and an LED strip beside a relay.
  save([relay, bath2, strip]),
  'file', 'page', 'announce', 'connect',
  'time\t2000', 'dht\tbusy', 'dht\t21.5 45.3', 'time\t4000', 'time\t1100', 'dht\tfail', 'time\t5100', 'dht\tfail', 'time\t5100', 'dht\tfail',
  'time\t5100', 'dht\tfail', 'time\t5100', 'dht\t20 50', 'time\t5100', 'dht\t20.5 50',
  `mqtt\tht/cmnd/io/led_1\t{"state":"on","brightness":200,"rgb_color":[255,0,0],"effect":"rainbow","speed":70}`,
  `mqtt\tht/cmnd/io/led_1\t{"rgb_color":[0,0,255]}`,
  `mqtt\tht/cmnd/io/led_1\t{"effect":"breathe"}`,
  'tile\tlight.test_panel_frame on 50 1 00ff00', 'toggle\tlight.test_panel_frame', 'tile\tsensor.test_panel_bath_temperature on 50 0 0',
  `mqtt\tht/cmnd/io/led_1\tnonsense`,
  'time\t5100', 'restart', 'page',
  // Limits: four DHTs fill the eight channels, a fifth does not fit.
  save([0, 1, 2, 3].map(i => ({...bath2, id: `dht_${i}`, name: `Room ${i}`, gpio: 1 + i}))),
  save([0, 1, 2, 3].map(i => ({...bath2, id: `dht_${i}`, name: `Room ${i}`, gpio: 1 + i})).concat([relay])),
  save([0, 1, 2, 3, 4].map(i => ({...bath2, id: `dht_${i}`, name: `Room ${i}`, gpio: 1 + i}))),
  save([0, 1, 2].map(i => ({...strip, id: `led_${i}`, name: `Strip ${i}`, gpio: 1 + i}))),
  save([{...strip, count: 0}]), save([{...strip, count: 301}]), save([{...strip, model: 'apa102'}]), save([{...bath2, model: 21}]),
  save([{...bath2, name: 'Bath'}, {...bath, id: 'temperature_2', name: 'Bath Humidity', gpio: 6}]),
  // A DS18x20 that does not answer.
  save([bath]), 'time\t5100', 'time\t5100',
];
const output = compileAndRun({label: 'Hardware I/O inputs', files, harness, includes: [arduinoJson], input: steps.join('\n') + '\n'});
if (output === null) process.exit(0);

// What each step printed, in order.
const results = output.split(/^> \w+\n/m).slice(1).map(text => text.split('\n').filter(Boolean).map(line => line.split('\t')));
assert.equal(results.length, steps.length);
let at = 0;
const next = name => { assert.ok(steps[at].startsWith(name), `${steps[at]} is not ${name}`); return results[at++]; };
const of = (lines, kind) => lines.filter(([name]) => name === kind).map(([, ...rest]) => rest.join(' '));
const json = (lines, kind) => JSON.parse(lines.find(([name]) => name === kind)[1]);

next('restart');
const first = next('save');
assert.deepEqual(of(first, 'save'), ['ok']);
assert.deepEqual(of(first, 'open'), ['button 1 ground', 'encoder 2 3 4']);
assert.deepEqual(of(first, 'encoder'), ['1 1 2'], 'reversed, two counts per click');

const file = json(next('file'), 'file');
assert.deepEqual(file.channels.map(c => c.type), ['relay', 'temperature'], 'older firmware reads its own types only');
assert.deepEqual(file.local_devices.map(c => c.type), ['button', 'encoder']);

const page = json(next('page'), 'page');
assert.deepEqual(page.channels.map(c => c.id), ['button_1', 'switch_1', 'encoder_1', 'temperature_1'], 'the order of the page');
assert.equal(page.max_encoders, 4);
assert.deepEqual(page.pin_options.filter(p => p.temperature).map(p => p.gpio), [1, 2, 3, 4, 5, 6, 7, 8, 9, 10], 'a relay on the board takes no input');

const announced = json(next('announce'), 'announce');
assert.deepEqual(announced.local_io.map(c => c.type), ['relay', 'temperature'], 'an older Bridge reads its own types only');
assert.deepEqual(announced.local_devices, [
  {id: 'button_1', entity_id: 'event.test_panel_bell', type: 'button', name: 'Bell'},
  {id: 'encoder_1', entity_id: 'event.test_panel_living_room', type: 'encoder', name: 'Living Room', button: true}]);

const restarted = next('restart');
assert.deepEqual(of(restarted, 'open'), ['button 1 ground', 'encoder 2 3 4']);
assert.deepEqual(json(next('page'), 'page').channels, page.channels, 'a restart brings everything back in its order');

const connected = next('connect');
assert.deepEqual(of(connected, 'publish').map(line => line.split(' ')[0]), ['ht/stat/io/switch_1', 'ht/stat/io/temperature_1'], 'an input has no state');
assert.deepEqual([first, restarted, connected].flatMap(lines => of(lines, 'value')).filter(line => line.startsWith('event.')), []);

assert.deepEqual(['event', 'event', 'event', 'event', 'event'].flatMap(name => of(next(name), 'publish')), [
  'ht/stat/io/button_1 {"event_type":"press"} 0',
  'ht/stat/io/encoder_1 {"event_type":"turn_right","steps":3} 0',
  'ht/stat/io/encoder_1 {"event_type":"turn_left","steps":1} 0',
  'ht/stat/io/encoder_1 {"event_type":"long_press"} 0',
  'ht/stat/io/button_1 {"event_type":"double_press"} 0']);
next('disconnect');
assert.deepEqual(of(next('event'), 'publish'), [], 'not connected');
assert.ok(!of(next('connect'), 'publish').some(line => line.includes('event_type')), 'an event nobody received is over');

const renamed = next('save');
assert.deepEqual([of(renamed, 'save'), of(renamed, 'open'), of(renamed, 'close'), of(renamed, 'encoder')], [['ok'], [], [], ['3 0 4']]);
const rewired = next('save');
assert.deepEqual([of(rewired, 'save'), of(rewired, 'close'), of(rewired, 'open')],
  [['ok'], ['2', '3'], ['button 1 supply', 'encoder 2 3 -1']], 'closed before anything opens');
const removed = next('save');
assert.deepEqual([of(removed, 'save'), of(removed, 'close'), of(removed, 'open')], [['ok'], ['4', '5'], []]);
assert.ok(!of(removed, 'publish').some(line => /button_1|encoder_1/.test(line)));

const refused = [/only be assigned once/, /only be assigned once/, /two GPIOs/, /only be assigned once/, /only be assigned once/,
  /GPIO 40 is not available/, /1, 2 or 4 counts/, /Too many encoders/];
for (const reason of refused) assert.match(of(next('save'), 'save')[0], reason);
assert.deepEqual(of(next('save'), 'save'), ['ok'], 'four encoders');
assert.match(of(next('save'), 'save')[0], /Invalid LED strip/, 'led without its count');
assert.match(of(next('save'), 'save')[0], /Unknown channel type/);

const mixed = next('save');
assert.deepEqual([of(mixed, 'save'), of(mixed, 'open')], [['ok'], ['dht22 5', 'led 6 0 60 2000']]);
assert.deepEqual([...new Set(of(mixed, 'unit'))].filter(line => line.startsWith('sensor.test_panel_bath_')),
  ['sensor.test_panel_bath_temperature °C', 'sensor.test_panel_bath_humidity %'], 'tiles and popups show the units of Home Assistant');
assert.deepEqual(of(mixed, 'strip'), ['0 on 128 255,180,107 off 50'], 'a new strip starts warm white at half, as set for a restart');
const stored = json(next('file'), 'file');
assert.deepEqual(stored.channels.map(c => c.type), ['relay'], 'older firmware keeps its relay');
assert.deepEqual(stored.local_devices.map(c => [c.type, c.model]), [['dht', 22], ['led', 'ws2812b']], 'no humidity: it is made from its DHT');
const shown = json(next('page'), 'page');
assert.deepEqual(shown.channels.map(c => c.id), ['switch_1', 'dht_1', 'led_1']);
assert.deepEqual([shown.max_dht, shown.max_strips, shown.max_leds], [4, 2, 300]);
const told = json(next('announce'), 'announce');
assert.deepEqual(told.local_io.map(c => [c.id, c.type, c.entity_id, c.name]), [
  ['switch_1', 'relay', 'switch.test_panel_door', 'Door'],
  ['dht_1', 'temperature', 'sensor.test_panel_bath_temperature', 'Bath Temperatur']], 'an older Bridge shows the DHT\'s temperature');
assert.deepEqual(told.local_devices, [
  {id: 'dht_1_humidity', entity_id: 'sensor.test_panel_bath_humidity', type: 'humidity', name: 'Bath Luftfeuchte', unit: '%', precision: 1},
  {id: 'led_1', entity_id: 'light.test_panel_frame', type: 'led', name: 'Frame',
    effects: ['off', 'rainbow', 'color_cycle', 'breathe', 'chase', 'sparkle', 'fire']}]);
assert.ok(of(next('connect'), 'publish').some(line => line.startsWith('ht/stat/io/led_1 {"state":"on","brightness":128')));
assert.deepEqual(of(next('time'), 'publish'), [], 'asked');
assert.deepEqual(of(next('dht'), 'publish'), [], 'still busy');
const read = next('dht');
assert.deepEqual(of(read, 'publish'), ['ht/stat/io/dht_1 21.5 1', 'ht/stat/io/dht_1_humidity 45.3 1']);
assert.deepEqual(of(read, 'log'), ["[HardwareIO] DHT22 'dht_1' GPIO 5: 21.5 C, 45.3 %"], 'the first reading is in the log');
assert.deepEqual(next('time').length, 0, 'the next reading only after 5 s');
next('time');
assert.deepEqual(of(next('dht'), 'publish'), [], 'one failed answer changes nothing');
next('time');
assert.deepEqual(of(next('dht'), 'publish'), [], 'neither does a second');
next('time');
const lost = next('dht');
assert.deepEqual(of(lost, 'publish'), ['ht/stat/io/dht_1 unavailable 1', 'ht/stat/io/dht_1_humidity unavailable 1'], 'the third does');
assert.deepEqual(of(lost, 'log'), ["[HardwareIO] DHT22 'dht_1' GPIO 5: no valid answer, values unavailable"]);
next('time');
assert.deepEqual(of(next('dht'), 'log'), [], 'said once');
next('time');
assert.deepEqual(of(next('dht'), 'log'), ["[HardwareIO] DHT22 'dht_1' GPIO 5: 20.0 C, 50.0 %"], 'and once when it is back');
next('time');
assert.deepEqual(of(next('dht'), 'log'), [], 'not every reading');

const lit = next('mqtt');
assert.deepEqual(of(lit, 'strip'), ['0 on 200 255,0,0 rainbow 70']);
assert.deepEqual(of(lit, 'publish'), ['ht/stat/io/led_1 {"state":"on","brightness":200,"brightness_pct":78,"rgb_color":[255,0,0],"effect":"rainbow","speed":70,"color_mode":"rgb","supported_color_modes":["rgb"]} 1']);
assert.deepEqual(of(next('mqtt'), 'strip'), ['0 on 200 0,0,255 off 70'], 'a color ends an effect with colors of its own');
assert.deepEqual(of(next('mqtt'), 'strip'), ['0 on 200 0,0,255 breathe 70']);
const tile = next('tile');
assert.deepEqual([of(tile, 'local'), of(tile, 'strip')], [['1'], ['0 on 128 0,255,0 breathe 70']], 'the light tile, without Home Assistant');
assert.deepEqual(of(next('toggle'), 'strip'), ['0 off 128 0,255,0 breathe 70']);
assert.deepEqual(of(next('tile'), 'local'), ['0'], 'a sensor is no light');
assert.deepEqual(of(next('mqtt'), 'strip'), [], 'a broken command changes nothing');
assert.deepEqual(of(next('time'), 'saved'), ['led_1'], 'kept 5 s after the last change');
const again = next('restart');
assert.deepEqual(of(again, 'strip'), ['1 on 128 0,255,0 breathe 70'], 'after a restart: on, as set, with its last color');
assert.deepEqual(json(next('page'), 'page').channels.map(c => c.id), ['switch_1', 'dht_1', 'led_1']);

assert.deepEqual(of(next('save'), 'save'), ['ok'], 'four DHTs are eight channels');
for (const reason of [/Too many channels/, /Too many channels|Too many DHT/, /Too many LED strips/, /Invalid LED strip/, /Invalid LED strip/,
  /Invalid LED strip/, /DHT11 or a DHT22/, /unique entity IDs/]) {
  assert.match(of(next('save'), 'save')[0], reason);
}
assert.deepEqual(of(next('save'), 'save'), ['ok']);
const silent = next('time');
assert.deepEqual(of(silent, 'log'), ["[HardwareIO] DS18x20 'temperature_1' GPIO 5: no valid answer, value unavailable"]);
assert.deepEqual(of(silent, 'publish'), ['ht/stat/io/temperature_1 unavailable 1']);
assert.deepEqual(of(next('time'), 'log'), [], 'said once too');
assert.equal(at, steps.length);
console.log('Buttons, encoders, DHT sensors and LED strips are stored, announced and reported');
