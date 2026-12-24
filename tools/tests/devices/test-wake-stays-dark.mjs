// Waking from sleep keeps the panel dark until the new picture is there
// (PowerManager::wakeFromDisplaySleep: brightness 0, display on, draw, then the
// brightness). The S3 boards and the S31 took a brightness of 0 for "none known
// yet" and lit the old picture up at 63 % for that moment. Every RGB driver's
// own backlight functions run through the start, a sleep and a wake here.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {repoRoot} from '../../lib/admin-source.mjs';

const drivers = [];
for (const name of fs.readdirSync(path.join(repoRoot, 'src/devices')).sort()) {
  const file = path.join(repoRoot, 'src/devices', name, `device_${name}.cpp`);
  if (name.startsWith('layout_test') || !fs.existsSync(file)) continue;
  const text = fs.readFileSync(file, 'utf8').replaceAll('\r\n', '\n');
  // No driver makes up a brightness of its own.
  assert.doesNotMatch(text, /g_brightness \? g_brightness :/, `${name}: 0 means dark`);
  const start = text.match(/uint8_t g_brightness = (\d+);/);
  assert.ok(start && Number(start[1]) > 0, `${name}: the start picture needs a brightness`);
  if (/esp_lcd_panel_rgb\.h|esp_panel|Arduino_GFX_Library/.test(text) && /void \w*:*applyBrightness\(|void applyBacklight\(/.test(text)) drivers.push({name, text, start: start[1]});
}
assert.equal(drivers.length, 10, drivers.map((driver) => driver.name).join(', '));

const take = (text, name) => {
  const at = text.search(new RegExp(`^ *(?:static )?(?:void|uint8_t) (?:\\w+::)?${name}\\(`, 'm'));
  assert.ok(at >= 0, name);
  const line = text.slice(at, text.indexOf('\n', at));
  const indent = line.match(/^ */)[0];
  const end = line.endsWith('}') ? at + line.length : text.indexOf(`\n${indent}}\n`, at) + indent.length + 3;
  return text.slice(at, end).replace(/^( *(?:static )?(?:void|uint8_t) )\w+::/, '$1');
};
const names = ['displaySleep', 'displayWake', 'displayWakeDark', 'displayPowerSaveOn', 'displayPowerSaveOff', 'setBrightness', 'getBrightness'];
const boards = drivers.map(({name, text, start}) => {
  const apply = text.includes('void applyBrightness(') ? 'applyBrightness' : 'applyBacklight';
  const dark = name === 'waveshare_s3_touch_lcd_4b' ? 'kBacklightMaxDuty' : name === 'waveshare_s3_touch_lcd_4' || name === 'waveshare_s3_touch_lcd_7b' ? '0xFF' : '0';
  return `namespace ${name} {
uint8_t g_brightness = ${start}, g_applied_brightness = 0;
bool g_backlight_ready = true, g_backlight_on = false;
${[apply, 'displaySleep', 'displayPowerSaveOn', 'displayWake', ...names].filter((entry, index, all) => all.indexOf(entry) === index)
    .map((entry) => take(text, entry)).join('\n')}
int check() {
  g_duty = 1234;
  displaySleep();
  if (g_duty != ${dark}) return 1;
  displayWake();
  if (g_duty == ${dark}) return 2;  // the start picture
  setBrightness(12);
  const uint32_t low = g_duty;
  if (low == ${dark} || getBrightness() != 12) return 3;
  // PowerManager: to sleep and awake again.
  const uint8_t saved = getBrightness();
  setBrightness(0);
  displayPowerSaveOn();
  if (g_duty != ${dark}) return 4;
  setBrightness(0);
  displayPowerSaveOff();
  if (g_duty != ${dark}) return 5;
  setBrightness(saved);
  if (g_duty != low) return 6;
  // A sleep of the display alone keeps the brightness.
  displaySleep();
  if (getBrightness() != 12) return 7;
  displayWake();
  return g_duty == low ? 0 : 8;
}
}`;
});

const out = compileAndRun({
  label: 'wake of the RGB boards',
  harness: `
#include <algorithm>
#include <cstdint>
#include <cstdio>
uint32_t g_duty = 0;
constexpr int kBacklightPin = 1, kTouchSda = 0, kTouchScl = 0, kTouchFrequency = 0;
constexpr uint32_t kBacklightMaxDuty = 1023;
constexpr uint8_t kCh32Address = 0, kCh32RegPwm = 0, kCh422gWriteSetAddress = 1, kCh422gOutputsEnabled = 0,
  kCh422gWriteIoAddress = 2, kCh422gOutputsIdle = 0xFF, kCh422gPinBacklight = 4;
enum class HelperType { None, CH32V003 };
[[maybe_unused]] HelperType g_helper_type = HelperType::CH32V003;
struct { void begin(int, int, int) {} } Wire;
inline bool initBacklight() { return true; }
inline bool initHelperController() { return true; }
inline void ledcWrite(int, uint32_t duty) { g_duty = duty; }
inline void writeI2cRegister(uint8_t, uint8_t, uint8_t value) { g_duty = value; }
inline void ensureCh32Ready() {}
inline void delay(int) {}
inline bool writeCh32Reg(uint8_t, uint8_t value) { g_duty = value; return true; }
inline bool writeCh422gByte(uint8_t address, uint8_t value) { if (address == kCh422gWriteIoAddress) g_duty = (value & kCh422gPinBacklight) != 0; return true; }
${boards.join('\n')}
int main() {
${drivers.map(({name}) => `  std::printf("${name} %d\\n", ${name}::check());`).join('\n')}
}
`,
});
if (out !== null) {
  assert.deepEqual(out.trim().split('\n'), drivers.map(({name}) => `${name} 0`), 'dark until the new picture is there');
}

console.log('No panel lights up between waking and its new picture.');
