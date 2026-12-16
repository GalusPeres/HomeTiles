// Issue #163: back to Home after a set time without a touch. The real
// viewNavigationServiceHomeReturn() runs against stand-ins for the UI: once
// per quiet spell, nothing when Home already shows, popups and Settings close,
// an open Settings dialog or setup stays, and a sleeping display returns on its
// wake. Storage, the Settings row and the texts are checked in the sources.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

import { repoRoot } from '../../lib/admin-source.mjs';
import { compileAndRun } from '../../lib/cpp-host.mjs';
import { cppFunctionDefinitions } from '../../lib/cpp-source.mjs';

const read = (relative) => fs.readFileSync(path.join(repoRoot, relative), 'utf8').replace(/\r\n/g, '\n');
const navigation = read('src/ui/navigation/view_navigation.cpp');
const service = cppFunctionDefinitions(navigation).find((entry) => entry.name === 'viewNavigationServiceHomeReturn');
assert.ok(service, 'view_navigation.cpp must define viewNavigationServiceHomeReturn');

const harness = String.raw`
#include <cstdint>
#include <cstdio>
#include <cstring>
struct Logger { template <class... T> void printf(const char* format, T... values) { std::printf(format, values...); } } Serial;
uint32_t now_ms = 0;
uint32_t millis() { return now_ms; }
struct DeviceConfig { bool home_return_enabled = false; uint16_t home_return_seconds = 60; } config;
struct { const DeviceConfig& getConfig() { return config; } } configManager;
bool sleeping = false, popup = false, pin = false, switch_pending = false, overlay = false;
unsigned tab = 0, folder = 2, closes = 0, homes = 0;
struct { bool isInSleep() { return sleeping; } } powerManager;
struct {
  unsigned activeTab() { return tab; }
  void switchToFolder(uint16_t id) { folder = id; tab = 0; ++homes; }
} uiManager;
struct TileConfig {
  static uint16_t rootFolderId() { return 0; }
  uint16_t getActiveFolderId() { return folder; }
} tileConfig;
namespace settings_screen { bool overlay_open() { return overlay; } }
bool popupShown() { return popup; }
bool is_pin_popup_visible() { return pin; }
bool tiles_folder_switch_pending() { return switch_pending; }
void cancelPending() {}
void viewNavigationClosePopups() { popup = false; ++closes; }
void hide_pin_popup() { pin = false; }
${service.source}
int main() {
  auto run = [](uint32_t at, uint32_t activity) { now_ms = at; viewNavigationServiceHomeReturn(activity); };
  auto expect = [](bool ok, const char* what) { if (!ok) { std::printf("FAIL %s\n", what); } };
  // Off: nothing, however long.
  run(600000, 0); expect(homes == 0, "off does nothing");
  config.home_return_enabled = true;
  // On, 60 s: not before, once at the time, not again in the same quiet spell.
  run(59999, 0); expect(homes == 0, "not before the time");
  run(60000, 0); expect(homes == 1 && folder == 0, "Home after the time");
  run(90000, 0); expect(homes == 1, "once per quiet spell");
  // A touch, then a popup open on another page: both go.
  folder = 2; popup = true;
  run(170000, 100000); expect(homes == 2 && !popup && folder == 0, "popup closed, Home again");
  // Home already shows: nothing to do.
  run(300000, 200000); expect(homes == 2, "nothing on Home");
  // A popup on Home closes.
  popup = true;
  run(400000, 300000); expect(homes == 3 && !popup, "a popup on Home closes");
  // Settings: leaves for Home, but an open dialog or setup stays.
  tab = 3; overlay = true;
  run(500000, 400000); expect(homes == 3 && tab == 3, "a Settings dialog stays");
  overlay = false;
  run(600000, 500000); expect(homes == 4 && tab == 0, "Settings closes for Home");
  // Asleep: no change while the display sleeps, Home on the wake.
  folder = 2; sleeping = true;
  run(700000, 600000); expect(homes == 4 && folder == 2, "nothing while asleep");
  sleeping = false;
  run(700100, 700050); expect(homes == 5 && folder == 0, "Home on the wake");
  // Switched off again while due: nothing left over.
  folder = 2; config.home_return_enabled = false;
  run(900000, 700050); expect(homes == 5, "off again");
  std::printf("homes=%u\n", homes);
}
`;
const output = compileAndRun({ label: 'Back to Home after inactivity', harness });
if (output !== null) {
  assert.doesNotMatch(output, /FAIL/, output);
  assert.match(output, /homes=5/);
  assert.match(output, /\[HomeReturn\] Back to Home after 60 s without a touch/);
}

// The loop calls it with the display's last activity, awake and asleep.
assert.match(read('HomeTiles.ino'),
  /service_image_screensaver_auto\(displayManager\.getLastActivityTime\(\)\);\n\s*viewNavigationServiceHomeReturn\(displayManager\.getLastActivityTime\(\)\);/);

// Storage: off by default, stored like the screensaver time.
const config = read('src/core/config/config_manager.cpp');
assert.match(config, /config\.home_return_enabled = false;\s*config\.home_return_seconds = 60;/);
assert.match(config, /config\.home_return_enabled = prefs\.getBool\("home_ret_en", false\);/);
assert.match(config, /prefs\.putBool\("home_ret_en", normalized\.home_return_enabled\);/);
assert.match(config, /bool ConfigManager::saveHomeReturn\(bool enabled, uint16_t seconds\) \{[\s\S]*?prefs\.putUShort\("home_ret_sec", normalized_seconds\);/);
assert.match(config, /a\.home_return_enabled == b\.home_return_enabled &&\s*a\.home_return_seconds == b\.home_return_seconds/);

// The Settings row: the sleep steps, in the page's last group "Advanced"
// (user 2026-12-16; until then under Sleep).
const screen = read('src/ui/tabs/settings/settings_screen.cpp');
assert.match(screen, /settings_parts::section\(page, s\.settings_advanced, false\);\s*lv_obj_t\* advanced = settings_parts::group\(page, palette\);\s*display_slider_row\(advanced, "home-import-outline", s\.settings_home_return, width, 0, never,\s*values\.home_return_index, on_home_return, &g_home_return_value\);/);
assert.match(read('src/ui/tabs/settings/tab_settings.cpp'),
  /void home_return_changed\(int index, bool final\) \{[\s\S]*?configManager\.saveHomeReturn\(enabled, enabled \? sleep_seconds_from_index\(index\) : cfg\.home_return_seconds\);/);

// The label in every language, right after Sleep.
const expected = {
  De: ['Standby', 'Zurück zu Home'], En: ['Sleep', 'Back to Home'], Fr: ['Veille', "Retour à l'accueil"],
  Pl: ['Uśpienie', 'Powrót do startu'], Cs: ['Uspání', 'Zpět domů'], Es: ['Reposo', 'Volver a inicio'],
  Sk: ['Spánok', 'Späť domov'], Ru: ['Сон', 'Возврат домой'], It: ['Standby', 'Torna alla Home'],
};
const i18n = read('src/core/i18n/i18n.cpp');
const tables = [...i18n.matchAll(/^static const Strings kStrings(\w+) = \{\n([\s\S]*?)\n\};/gm)];
assert.equal(tables.length, Object.keys(expected).length, 'every language');
for (const [, code, body] of tables) {
  const [sleep, back] = expected[code];
  const lines = body.split('\n').map((line) => line.trim());
  const at = lines.findIndex((line, index) => line === `"${sleep}",` && lines[index + 1] === `"${back}",`);
  assert.ok(at >= 0, `${code}: "${back}" right after "${sleep}"`);
}
assert.match(read('src/core/i18n/i18n.h'), /const char\* settings_sleep;\n(?:\s*\/\/[^\n]*\n)*\s*const char\* settings_home_return;/);

console.log('Back to Home after inactivity (#163): PASS');
