// AVATTO HA-XS01 (PR #212, 4 inch 720 x 720, ESP32-P4 v3.1+): its profile, the
// camera as on the Waveshare 4B, and a touch controller that stops answering.
import assert from 'node:assert/strict';
import {getBuildProfile} from '../../device-catalog.js';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n?/g, '\n');
const dir = 'src/devices/avatto_ha_xs01';
const profile = getBuildProfile('avatto_ha_xs01');
assert.equal(profile.define, 'DEVICE_AVATTO_HA_XS01');
assert.equal(profile.chipFamily, 'ESP32-P4');
assert.equal(profile.flashSize, 32 * 1024 * 1024);
assert.deepEqual([profile.siliconVariant, profile.minimumRevision, profile.maximumRevision], ['post_v3', 301, 399]);
assert.equal(profile.installer.status, 'validation-pending');

// --- The camera: Home Assistant's cameras in full screen and on a turned panel, line by line the 4B's.
const part = (file, name) => {
  const source = read(file);
  const from = source.indexOf(`bool ${name}::displayTryFullFramePreview(`);
  const to = source.indexOf(`void ${name}::displayWaitDMA()`);
  assert.ok(from > 0 && to > from, file);
  return source.slice(from, to).replace(/^\s*\/\/.*\n/gm, '').replaceAll(name, 'Board').replace(/\[Device\/\w+\]/g, '[Device]');
};
assert.equal(part(`${dir}/device_avatto_ha_xs01.cpp`, 'DeviceAvattoHaXs01'),
  part('src/devices/waveshare_4b/device_waveshare_4b.cpp', 'DeviceWaveshare4B'));

// --- The touch, natively: one read every 20 ms.
const bare = file => read(file).replace(/^#(?:include|pragma|if|endif).*$/gm, '');
const out = compileAndRun({
  label: 'CHSC5448 touch',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
typedef int esp_err_t; constexpr esp_err_t ESP_OK = 0, ESP_FAIL = 264;
const char* esp_err_to_name(esp_err_t) { return "ESP_FAIL"; }
typedef int gpio_num_t; constexpr int GPIO_MODE_OUTPUT = 1;
void gpio_set_direction(gpio_num_t, int) {} void gpio_set_level(gpio_num_t, int) {}
struct Bus {}; typedef Bus* i2c_master_bus_handle_t; struct Dev {}; typedef Dev* i2c_master_dev_handle_t;
struct i2c_device_config_t { int device_address; int scl_speed_hz; };
Dev g_dev; uint32_t g_now = 1000;
esp_err_t i2c_master_bus_add_device(i2c_master_bus_handle_t, const i2c_device_config_t*, i2c_master_dev_handle_t* out) { *out = &g_dev; return ESP_OK; }
uint32_t millis() { return g_now; } void delay(uint32_t) {} void delayMicroseconds(uint32_t) {}
struct { template <typename... A> void printf(const char*, A...) {} void println(const char*) {} } Serial;
enum Reply { kDown, kUp, kNack, kIdle } g_reply = kNack;
esp_err_t i2c_master_transmit_receive(i2c_master_dev_handle_t, const uint8_t*, size_t, uint8_t* to, size_t size, int) {
  if (size == 4) { memcpy(to, "CHSC", 4); return ESP_OK; }
  if (g_reply == kNack) return ESP_FAIL;
  memset(to, 0xFF, size);
  if (g_reply == kIdle) return ESP_OK;
  // 300, 500: low bytes, then both high nibbles; event and id of the finger.
  const uint8_t frame[8] = {0xFF, static_cast<uint8_t>(g_reply == kDown ? 1 : 0), 300 & 0xFF, 500 & 0xFF, 0, (300 >> 8) | ((500 >> 8) << 4), 0x80, 0};
  memcpy(to, frame, 8);
  return ESP_OK;
}
${bare(`${dir}/vendor/chsc5448.h`)}
${bare(`${dir}/vendor/chsc5448.cpp`)}
DeviceAvattoHaXs01::Chsc5448Touch touch;
// How many of the reads in a row still hold the finger down.
int reads(Reply reply, int count) {
  int down = 0;
  for (int i = 0; i < count; ++i) {
    g_reply = reply; g_now += 20;
    int16_t x = 0, y = 0;
    if (touch.read(x, y)) { ++down; if (x != 300 || y != 500) std::printf("at %d,%d ", x, y); }
  }
  return down;
}
int main() {
  Bus bus;
  std::printf("begin %d\n", touch.begin(&bus, 23, 720, 720));
  std::printf("down %d of 10\n", reads(kDown, 10));
  std::printf("one lost read %d of 1, then %d of 5\n", reads(kNack, 1), reads(kDown, 5));
  std::printf("up %d of 5\n", reads(kUp, 5));
  for (Reply lost : {kNack, kIdle}) {
    reads(kDown, 5);
    std::printf("lost %d of 100\n", reads(lost, 100));
    const int again = reads(kDown, 5), up = reads(kUp, 5);
    std::printf("again %d of 5, up %d of 5\n", again, up);
  }
}
`});
if (out !== null) {
  assert.deepEqual(out.trim().split(/\r?\n/), [
    'begin 1',
    'down 9 of 10',
    'one lost read 1 of 1, then 5 of 5',
    'up 1 of 5',
    // 300 ms after the last word the finger is gone, and the next touch works.
    'lost 14 of 100', 'again 4 of 5, up 1 of 5',
    'lost 14 of 100', 'again 4 of 5, up 1 of 5',
  ]);
}
console.log('AVATTO HA-XS01: profile, camera like the Waveshare 4B, a silent touch controller lets go');
