// An open popup closes after a set time without a touch (user 2026-12-16),
// off by default. The real viewNavigationServicePopupClose() runs against
// stand-ins for the UI: once per quiet spell, only with a popup open on the
// tiles, the page under it stays, a sleeping display closes it on its wake.
// Storage, the Settings row in "Advanced", Home Assistant's select and the
// texts are checked in the sources.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

import { repoRoot } from '../../lib/admin-source.mjs';
import { compileAndRun } from '../../lib/cpp-host.mjs';
import { cppFunctionDefinitions } from '../../lib/cpp-source.mjs';

const read = (relative) => fs.readFileSync(path.join(repoRoot, relative), 'utf8').replace(/\r\n/g, '\n');
const navigation = read('src/ui/navigation/view_navigation.cpp');
const service = cppFunctionDefinitions(navigation).find((entry) => entry.name === 'viewNavigationServicePopupClose');
assert.ok(service, 'view_navigation.cpp must define viewNavigationServicePopupClose');

const harness = String.raw`
#include <cstdint>
#include <cstdio>
struct Logger { template <class... T> void printf(const char* format, T... values) { std::printf(format, values...); } } Serial;
uint32_t now_ms = 0;
uint32_t millis() { return now_ms; }
struct DeviceConfig { bool popup_close_enabled = false; uint16_t popup_close_seconds = 60; } config;
struct { const DeviceConfig& getConfig() { return config; } } configManager;
bool sleeping = false, popup = false;
unsigned tab = 0, folder = 2, closes = 0;
struct { bool isInSleep() { return sleeping; } } powerManager;
struct { unsigned activeTab() { return tab; } } uiManager;
bool popupShown() { return popup; }
void viewNavigationClosePopups() { popup = false; ++closes; }
${service.source}
int main() {
  auto run = [](uint32_t at, uint32_t activity) { now_ms = at; viewNavigationServicePopupClose(activity); };
  auto expect = [](bool ok, const char* what) { if (!ok) { std::printf("FAIL %s\n", what); } };
  // Off: the popup stays, however long.
  popup = true;
  run(600000, 0); expect(closes == 0 && popup, "off does nothing");
  config.popup_close_enabled = true;
  // On, 60 s: not before, once at the time, the page stays.
  run(659999, 600000); expect(closes == 0, "not before the time");
  run(660000, 600000); expect(closes == 1 && !popup && folder == 2, "closed after the time, the page stays");
  run(700000, 600000); expect(closes == 1, "once per quiet spell");
  // No popup open: nothing to close.
  run(900000, 800000); expect(closes == 1, "nothing without a popup");
  // In Settings nothing closes.
  popup = true; tab = 3;
  run(1100000, 1000000); expect(closes == 1 && popup, "not in Settings");
  tab = 0;
  // Asleep: it waits, closed on the wake.
  sleeping = true;
  run(1300000, 1200000); expect(closes == 1 && popup, "nothing while asleep");
  sleeping = false;
  run(1300100, 1200000); expect(closes == 2 && !popup, "closed on the wake");
  // Switched off again while due: nothing left over.
  popup = true; config.popup_close_enabled = false;
  run(1500000, 1400000); expect(closes == 2 && popup, "off again");
  std::printf("closes=%u\n", closes);
}
`;
const output = compileAndRun({ label: 'Popup closes after inactivity', harness });
if (output !== null) {
  assert.doesNotMatch(output, /FAIL/, output);
  assert.match(output, /closes=2/);
  assert.match(output, /\[PopupClose\] Popup closed after 60 s without a touch/);
}

assert.match(read('HomeTiles.ino'),
  /viewNavigationServiceHomeReturn\(displayManager\.getLastActivityTime\(\)\);\n\s*viewNavigationServicePopupClose\(displayManager\.getLastActivityTime\(\)\);/);

// Storage: off by default, stored like Back to Home.
const config = read('src/core/config/config_manager.cpp');
assert.match(config, /config\.popup_close_enabled = false;\s*config\.popup_close_seconds = 60;/);
assert.match(config, /config\.popup_close_enabled = prefs\.getBool\("popup_cl_en", false\);\s*config\.popup_close_seconds = normalize_sleep_seconds\(prefs\.getUShort\("popup_cl_sec", 60\)\);/);
assert.match(config, /prefs\.putBool\("popup_cl_en", normalized\.popup_close_enabled\);\s*prefs\.putUShort\("popup_cl_sec", normalize_sleep_seconds\(normalized\.popup_close_seconds\)\);/);
assert.match(config, /bool ConfigManager::savePopupClose\(bool enabled, uint16_t seconds\) \{[\s\S]*?prefs\.putUShort\("popup_cl_sec", normalized_seconds\);/);
assert.match(config, /a\.popup_close_enabled == b\.popup_close_enabled &&\s*a\.popup_close_seconds == b\.popup_close_seconds/);

// The Settings row: the page's last group, under Back to Home, with an icon
// the panel has without its icon file.
const screen = read('src/ui/tabs/settings/settings_screen.cpp');
assert.match(screen, /set_step_text\(g_home_return_value, values\.home_return_index\);\s*display_slider_row\(advanced, "window-restore", s\.settings_popup_close, width, 0, never,\s*values\.popup_close_index, on_popup_close, &g_popup_close_value\);\s*set_step_text\(g_popup_close_value, values\.popup_close_index\);\s*\}/);
assert.match(read('tools/icons/core-icons.txt'), /^window-restore$/m);
assert.match(read('src/ui/tabs/settings/tab_settings.cpp'),
  /void popup_close_changed\(int index, bool final\) \{[\s\S]*?configManager\.savePopupClose\(enabled, enabled \? sleep_seconds_from_index\(index\) : cfg\.popup_close_seconds\);\s*(?:\/\/[^\n]*\n\s*)*mqttPublishDeviceSettings\(\);/);

// Home Assistant: its own capability, command and state like home_after.
assert.match(read('src/network/bridge/ha_bridge_config.cpp'), /json \+= ",\\"popup_close\\":true";/);
const topics = read('src/network/mqtt/mqtt_topics.cpp');
assert.match(topics, /\{TopicKey::POPUP_AFTER_CMND, TopicDomain::Command, "popup_after"\},\s*\{TopicKey::POPUP_AFTER_STAT, TopicDomain::State, "popup_after"\},/);
const handlers = read('src/network/mqtt/mqtt_handlers.cpp');
assert.match(handlers, /static void handlePopupAfterCommand\(const char\* payload, size_t\) \{[\s\S]*?if \(!parseSleepPayload\(payload, &enabled, &seconds\)\) return;[\s\S]*?configManager\.savePopupClose\(enabled, enabled \? seconds : cfg\.popup_close_seconds\);\s*mqttPublishDeviceSettings\(\);/);
assert.match(handlers, /\{TopicKey::POPUP_AFTER_CMND, handlePopupAfterCommand, false\},/);
assert.match(handlers, /publish_state\(TopicKey::POPUP_AFTER_STAT,\s*sleepLabelFromConfig\(cfg\.popup_close_enabled, cfg\.popup_close_seconds\)\);/);

// The two texts in every language, before the Night mode's eight (#75).
const expected = {
  De: ['Erweitert', 'Popup schließen'], En: ['Advanced', 'Close popup'], Fr: ['Avancé', 'Fermer le popup'],
  Pl: ['Zaawansowane', 'Zamknij popup'], Cs: ['Pokročilé', 'Zavřít popup'], Es: ['Avanzado', 'Cerrar popup'],
  Sk: ['Rozšírené', 'Zavrieť popup'], Ru: ['Дополнительно', 'Закрыть окно'], It: ['Avanzate', 'Chiudi popup'],
};
const i18n = read('src/core/i18n/i18n.cpp');
const tables = [...i18n.matchAll(/^static const Strings kStrings(\w+) = \{\n([\s\S]*?)\n\};/gm)];
assert.equal(tables.length, Object.keys(expected).length, 'every language');
for (const [, code, body] of tables) {
  const lines = body.split('\n').map((line) => line.trim());
  assert.deepEqual(lines.slice(-10, -8), expected[code].map((text) => `"${text}",`), code);
}
assert.match(read('src/core/i18n/i18n.h'), /const char\* settings_advanced;\s*const char\* settings_popup_close;/);

console.log('An open popup closes after inactivity, off by default: PASS');
