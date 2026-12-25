// The night mode (#75): between two times of day the display is dimmer or off
// while nobody touches it, and a touch brightens it for a set time. The rules
// (night_mode.h) and PowerManager's own code run here through whole nights
// against a stand-in panel; storage, the topic for Home Assistant, the Settings
// group and the texts are checked in the sources.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

import {repoRoot} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const read = relative => fs.readFileSync(path.join(repoRoot, relative), 'utf8').replace(/\r\n/g, '\n');
const power = read('src/core/power/power_manager.cpp');
const of = name => {
  const start = power.search(new RegExp('^[\\w ]+ PowerManager::' + name + '\\(', 'm'));
  assert.ok(start >= 0, 'power_manager.cpp defines ' + name);
  return power.slice(start, power.indexOf('\n}\n', start) + 3);
};

const harness = String.raw`
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>
${read('src/core/power/night_mode.h').replace('#pragma once', '')}
#define ESP_LOG_NONE 0
#define ESP_LOG_ERROR 1
#define LV_VERSION_MAJOR 9
#define FPS_HIGH 60
#define IDLE_TIMEOUT_MS 3000
#define CPU_FREQ_SLEEP 360
#define CPU_FREQ_HIGH 360
struct lv_timer_t {}; struct lv_display_t {};
lv_timer_t* lv_display_get_refr_timer(lv_display_t*) { return nullptr; }
void lv_timer_pause(lv_timer_t*) {} void lv_timer_resume(lv_timer_t*) {} void lv_timer_set_period(lv_timer_t*, int) {}
int lv_scr_act() { return 0; } void lv_obj_invalidate(int) {} void lv_refr_now(lv_display_t*) {}
void esp_log_level_set(const char*, int) {} void delay(int) {}
struct Logger { template <class... T> void printf(const char*, T...) {} void println(const char*) {} } Serial;
uint32_t now_ms = 1000000;
uint32_t millis() { return now_ms; }
int light = 200;
int wakes = 0, sleeps = 0;
struct BoardHAL {
  static uint8_t getBrightness() { return static_cast<uint8_t>(light); }
  static void setBrightness(uint8_t v) { light = v; }
  static void displayWaitDisplay() {} static void displayPowerSaveOn() { ++sleeps; } static void displayPowerSaveOff() { ++wakes; } static void displayWake() {}
};
struct Device { static uint8_t backlightRawFromPercent(uint8_t p) { return static_cast<uint8_t>(p * 255 / 100); } };
struct DeviceConfig { bool auto_sleep_enabled = false; uint16_t auto_sleep_seconds = 60; uint8_t display_brightness = 200; night_mode::Settings night = night_mode::kDefaults; } config;
struct { const DeviceConfig& getConfig() { return config; } } configManager;
struct { void lockProtectedAccess() {} } uiManager;
struct { uint32_t last = 0; void setInputEnabled(bool) {} void resetActivityTimer() { last = now_ms; } void armWakeTouchGuard() {} } displayManager;
struct { void setSleepWifiProfile(bool) {} void setWifiPowerSaving(bool) {} } networkManager;
namespace local_camera { void releaseForSleep() {} }
void mqttPublishDeviceSettings() {}
int minute = 12 * 60;
bool clock_known = true, saver = false;
namespace theme_schedule { int local_minute() { return clock_known ? minute : -1; } }
bool is_image_screensaver_visible() { return saver; }
struct PowerManager {
  void applyCpuFrequency(int) {}
  void setHighPerformance(bool on) { is_high_performance = on; }
  uint32_t getSleepTimeout() const;
  void update(uint32_t); void enterDisplaySleep(); void wakeFromDisplaySleep(const char*);
  void setDisplayBrightness(uint8_t); void previewDisplayBrightness(uint8_t); uint8_t normalBrightness() const; bool nightTouch();
  void serviceNight(uint32_t); void applyBacklight();
  bool is_high_performance = true, is_display_sleeping = false, display_hw_sleeping = false, sleep_blocked = false;
  uint32_t sleep_block_until = 0;
  lv_display_t* disp = nullptr;
  uint8_t saved_brightness = 150;
  night_mode::Level night_level = night_mode::Level::Day;
  int night_minute = -1; uint32_t night_minute_ms = 0; bool night_preview = false, asleep_by_night = false;
} power;
${['getSleepTimeout', 'serviceNight', 'applyBacklight', 'normalBrightness', 'nightTouch', 'update', 'enterDisplaySleep', 'wakeFromDisplaySleep', 'setDisplayBrightness', 'previewDisplayBrightness'].map(of).join('\n')}

int failures = 0;
void expect(bool ok, const char* what) { if (!ok) { ++failures; std::printf("FAIL %s (backlight %d, asleep %d)\n", what, light, power.is_display_sleeping); } }
uint32_t half_seconds = 0;
void run(int seconds) {  // the loop, four times a second
  for (int i = 0; i < seconds * 4; ++i) { now_ms += 250; if (++half_seconds % 240 == 0) minute = (minute + 1) % 1440; power.update(displayManager.last); }
}
void at(int hour, int min) { minute = hour * 60 + min; half_seconds = 0; run(2); }
// A finger as touch_cb reports it: true when a tile gets it.
bool touch() {
  if (power.is_display_sleeping) { power.wakeFromDisplaySleep("touch"); return false; }
  const bool swallowed = power.nightTouch();
  displayManager.last = now_ms; power.setHighPerformance(true);
  return !swallowed;
}
int pct(int p) { return p * 255 / 100; }

int main() {
  using namespace night_mode;
  // The window, also over midnight.
  assert(inside(22 * 60, 7 * 60, 23 * 60) && inside(22 * 60, 7 * 60, 0) && inside(22 * 60, 7 * 60, 6 * 60 + 59));
  assert(!inside(22 * 60, 7 * 60, 7 * 60) && !inside(22 * 60, 7 * 60, 21 * 60 + 59) && inside(22 * 60, 7 * 60, 22 * 60));
  assert(inside(60, 120, 60) && !inside(60, 120, 120) && !inside(60, 60, 60) && !inside(60, 120, -1));
  // Home Assistant's times.
  assert(parse_time("22:00") == 1320 && parse_time("07:05:00") == 425 && parse_time("0:30") == 30);
  for (const char* bad : {"", "22", "24:00", "7:60", "7:5:99", "a:b", "007:00", "7:00x", "7:00:00:00"}) assert(parse_time(bad) == -1);
  assert(parse_time(nullptr) == -1);
  assert(parse_mode("off") == 2 && parse_mode("dim") == 1 && parse_mode("normal") == 0 && parse_mode("di") == -1 && parse_mode("offx") == -1);
  char json[128];
  assert(state_json(json, sizeof(json), kDefaults) < 128);
  assert(!strcmp(json, "{\"mode\":\"normal\",\"start\":\"22:00\",\"end\":\"07:00\",\"brightness\":5,\"touch_brightness\":40,\"after\":30}"));
  const Settings odd = normalized({9, 5000, 1440, 0, 101, 30});
  assert(odd.mode == 0 && odd.start == 1320 && odd.end == 420 && odd.brightness_pct == 5 && odd.touch_pct == 40);

  // Normal: the night changes nothing.
  displayManager.last = now_ms;
  at(23, 0); run(600);
  expect(light == 200 && !power.is_display_sleeping, "normal stays as it is");
  expect(touch(), "and every touch is a touch");

  // Dim: at 22:00 dark at once when nobody is there, a touch brightens it.
  config.night.mode = 1;
  at(21, 50); run(300);
  expect(light == 200, "not before the time");
  at(21, 59); run(120);
  expect(light == pct(5), "dim at 22:00");
  expect(!touch(), "the first touch only brightens");
  expect(light == pct(40), "to its brightness");
  expect(touch(), "the next one is for the tiles");
  run(28); expect(light == pct(40), "for its time");
  run(5); expect(light == pct(5), "then dim again");
  // The screensaver ends with the first touch as always, and is no brighter at night.
  saver = true; power.setDisplayBrightness(100);
  expect(light == pct(5), "the screensaver is dim, too");
  expect(touch(), "a touch ends the screensaver");
  saver = false; power.setDisplayBrightness(config.display_brightness);
  expect(light == pct(40), "and the page comes back brighter for a while");
  // A message that wakes the display, or Home Assistant's command, is seen; it
  // takes no touch from the tiles.
  run(35); expect(light == pct(5), "dim before the message");
  power.wakeFromDisplaySleep("message"); run(1);
  expect(light == pct(40), "a message brightens the display");
  expect(touch(), "and the next touch is for the tiles");
  run(35); expect(light == pct(5) && !sleeps, "for its time");
  // A slider in Settings shows its level under the finger; Home Assistant's change does not light the room.
  touch(); power.previewDisplayBrightness(230);
  expect(light == 230, "the slider is seen");
  config.display_brightness = 230; run(40);
  expect(light == pct(5) && power.normalBrightness() == 230, "dim again, the new brightness kept");
  power.setDisplayBrightness(180); config.display_brightness = 180;
  expect(light == pct(5) && power.normalBrightness() == 180, "a change from Home Assistant waits for the day");
  at(6, 59); run(90);
  expect(light == 180, "the day brings the normal brightness");
  const uint32_t touched = displayManager.last;
  power.wakeFromDisplaySleep("message"); run(1);
  expect(light == 180 && displayManager.last == touched, "by day a message changes nothing");
  expect(!sleeps, "Dim never sleeps");
  // Never brighter than the day.
  config.night.touch_pct = 100; config.night.brightness_pct = 90; power.setDisplayBrightness(60);
  at(23, 0); touch(); run(1); expect(light == 60, "touched");
  run(60); expect(light == 60, "resting");
  power.setDisplayBrightness(200); config.display_brightness = 200; config.night.touch_pct = 40; config.night.brightness_pct = 5;

  // Off: the display sleeps after the time without a touch and wakes in the morning.
  at(12, 0); run(60); config.night.mode = 2; wakes = sleeps = 0;
  at(21, 59); run(180);
  expect(power.is_display_sleeping && light == 0 && sleeps == 1, "asleep at night");
  touch();
  expect(!power.is_display_sleeping && light == pct(40), "a touch wakes it, not too bright");
  run(20); expect(!power.is_display_sleeping, "awake for a while");
  run(15); expect(power.is_display_sleeping, "asleep again");
  at(6, 59); run(90);
  expect(!power.is_display_sleeping && light == 200 && wakes == 2, "awake in the morning");
  // A panel that sleeps by itself in the day stays asleep in the morning.
  config.auto_sleep_enabled = true; config.auto_sleep_seconds = 3600;
  at(23, 0); run(60); expect(power.is_display_sleeping, "asleep");
  at(7, 0); run(60); expect(power.is_display_sleeping, "its own sleep goes on");
  touch(); expect(light == 200, "and wakes to the normal brightness");
  config.auto_sleep_enabled = false;
  // Put to sleep by Home Assistant: the morning leaves it alone.
  config.night.mode = 1; at(23, 0); power.enterDisplaySleep();
  at(7, 0); run(60); expect(power.is_display_sleeping, "somebody else's sleep");
  power.wakeFromDisplaySleep("mqtt"); expect(light == 200, "normal by day");
  // Awake at night while a camera streams or somebody touches all the time.
  config.night.mode = 2; at(23, 0); touch();
  for (int i = 0; i < 100; ++i) { displayManager.last = now_ms; run(1); }
  expect(!power.is_display_sleeping, "somebody is there");
  // Without a clock there is no night; switched off it is day at once.
  config.night.mode = 1; run(60); expect(light == pct(5), "dim");
  clock_known = false; run(3); expect(light == 200, "no clock, no night");
  clock_known = true; run(60); expect(light == pct(5), "dim again");
  config.night.mode = 0; run(2); expect(light == 200, "switched off");
  std::printf("night ok, %d failures\n", failures);
  return failures != 0;
}
`;
const output = compileAndRun({label: 'Night mode', harness});
if (output !== null) assert.match(output, /night ok, 0 failures/, output);

// Stored with the display settings, off from the start, cleared with the rest.
const config = read('src/core/config/config_manager.cpp');
assert.equal((config.match(/config\.night = night_mode::kDefaults;/g) ?? []).length, 2, 'a new panel and a reset');
for (const key of ['night_mode', 'night_start', 'night_end', 'night_pct', 'night_touch', 'night_after']) {
  assert.ok(key.length <= 15, 'an NVS key has 15 characters');
  assert.equal(config.split(`"${key}"`).length - 1, 2, key + ' is read and written');
}
assert.match(config, /night_mode::same\(a\.night, b\.night\) &&/);
assert.match(read('src/core/power/night_mode.h'), /kDefaults = \{static_cast<uint8_t>\(Mode::Normal\), 22 \* 60, 7 \* 60, 5, 40, 30\}/);

// The touch path asks before LVGL or a page gets the finger.
const touch = cppFunctionDefinitions(read('src/core/display/display_manager.cpp')).find(entry => entry.name === 'DisplayManager::touch_cb').source;
assert.ok(touch.indexOf('powerManager.nightTouch()') < touch.indexOf('page_slide::touch(true'), 'a swallowed touch moves no page');
assert.match(touch, /if \(powerManager\.nightTouch\(\)\) \{\s*last_activity_time = millis\(\);\s*powerManager\.setHighPerformance\(true\);\s*g_ignore_touch_until_release = true;/);

// Home Assistant: one topic with every setting, a command changes the ones it names.
const topics = read('src/network/mqtt/mqtt_topics.cpp');
assert.match(topics, /\{TopicKey::NIGHT_MODE_CMND, TopicDomain::Command, "night_mode"\},\s*\{TopicKey::NIGHT_MODE_STAT, TopicDomain::State, "night_mode"\},/);
const handlers = read('src/network/mqtt/mqtt_handlers.cpp');
assert.match(handlers, /\{TopicKey::NIGHT_MODE_CMND, handleNightModeCommand, false\},/);
assert.match(handlers, /publish_state\(TopicKey::NIGHT_MODE_STAT, night\);/);
assert.match(read('src/network/bridge/ha_bridge_config.cpp'), /json \+= ",\\"night_mode\\":true";/);

// Settings: the group between Screensaver and Advanced, built from the page's own parts.
const screen = read('src/ui/tabs/settings/settings_screen.cpp');
const page = screen.slice(screen.indexOf('void build_display_page('));
assert.ok(page.indexOf('s.settings_screensaver') < page.indexOf('build_night_group(page, palette, width);') &&
  page.indexOf('build_night_group(page, palette, width);') < page.indexOf('s.settings_advanced'), 'its place on the page');
// A tapped mode shows at once: stored, and only the rows that belong to it built
// anew, after the picture with it. The whole page came first until b65, 210 to
// 310 ms on the S3 (user log 2026-12-25). The heading stands in the group too.
const chosen = screen.slice(screen.indexOf('void apply_night_mode(lv_timer_t*) {'));
assert.match(chosen, /settings_model::night_mode_selected\(g_night_mode_tapped\);\s*if \(!g_night_group\) return;/, 'stored also when the page has gone');
assert.match(chosen, /while \(lv_obj_get_child_count\(g_night_group\) > g_night_kept\) lv_obj_delete\(lv_obj_get_child\(g_night_group, -1\)\);/);
assert.match(chosen, /page_of\(Category::Display\)\.key = page_key\(Category::Display\);/, 'the kept page is current');
const group = chosen.slice(chosen.indexOf('void build_night_group('), chosen.indexOf('\n}\n', chosen.indexOf('void build_night_group(')));
assert.match(group, /g_night_mode_tapped = index;[\s\S]*lv_timer_create\(apply_night_mode, kNightModeAfterMs, nullptr\)/);
assert.doesNotMatch(group, /night_mode_selected|rebuild_display_async/);
assert.ok(group.indexOf('settings_parts::segment(') < group.indexOf('g_night_kept = lv_obj_get_child_count(g_night_group);') &&
  group.indexOf('g_night_kept =') < group.indexOf('build_night_rows(g_night_group'));
assert.match(screen, /void clear_display_refs\(\) \{[^}]*g_night_group = nullptr;/);
const icons = read('tools/icons/core-icons.txt').split(/\r?\n/);
for (const icon of ['weather-night', 'clock-start', 'clock-outline', 'brightness-4', 'brightness-6', 'timer-outline']) {
  assert.ok(screen.includes(`"${icon}"`) && icons.includes(icon), icon + ' is built in');
}
const i18n = read('src/core/i18n/i18n.cpp');
const tables = [...i18n.matchAll(/^static const Strings kStrings(\w+) = \{\n([\s\S]*?)\n\};/gm)];
assert.equal(tables.length, 9, 'every language');
const expected = {De: ['Nachtmodus', 'Normal', 'Dunkler', 'Aus', 'Beginn', 'Ende', 'Bei Berührung', 'Dunkel nach'],
  En: ['Night mode', 'Normal', 'Dimmed', 'Off', 'Start', 'End', 'On touch', 'Dark after']};
for (const [, code, body] of tables) {
  const last = body.split('\n').slice(-8).map(line => line.trim().replace(/^"|",$/g, ''));
  assert.ok(last.every(text => text.length > 1), code);
  if (expected[code]) assert.deepEqual(last, expected[code], code);
}
console.log('Night mode: dimmer or off between two times, a touch brightens it for a while');
