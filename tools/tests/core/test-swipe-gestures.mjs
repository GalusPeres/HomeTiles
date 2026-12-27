// What a swipe from an edge does is the same on every panel (user 2026-12-27:
// "es soll einfach so sein, immer"; until then a menu in the Web Admin, most of
// which did nothing any more with a head bar): up from the bottom edge one level
// up, to the right back, down from the top Settings where no head bar has its
// cards there. The rule (swipe_gestures.h) runs natively; the panel uses it.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n?/g, '\n');

// --- The rule, natively ---------------------------------------------------------------------------
const output = compileAndRun({
  label: 'Swipe gestures',
  harness: String.raw`
#include <cstdio>
#include <initializer_list>
#include "src/core/config/swipe_gestures.h"
using namespace swipe_gestures;
int main() {
  for (bool head_bar : {false, true}) {
    uint8_t a[kEdgeCount];
    actions(head_bar, a);
    std::printf("%u%u%u%u ", a[0], a[1], a[2], a[3]);
  }
}
`});
// Actions per edge: left, right, top, bottom (0 none, 1 Settings, 2 Home, 3 Back).
if (output !== null) assert.equal(output.trim(), '3013 0003', 'classic, then with the head bar');

// --- The panel ------------------------------------------------------------------------------------
const ui = read('src/ui/ui_manager.cpp');
const run = ui.slice(ui.indexOf('void UIManager::runSwipeAction(uint8_t action) {'), ui.indexOf('\nvoid UIManager::settings_gesture_pressed_object_event_cb'));
for (const marker of [
  'case swipe_gestures::kSettings:\n      requestSettingsAccess();',
  'case swipe_gestures::kHome:\n      if (folder != root) switchToFolder(root);',
  'case swipe_gestures::kBack:\n      if (folder != root) switchToFolder(oneBack());',
]) assert.ok(run.includes(marker), `runSwipeAction: ${marker}`);
assert.ok(ui.includes('if (actions[candidate] != swipe_gestures::kOff && distance[candidate] < nearest) {'),
  'a press arms the nearest edge with an action');
assert.ok(ui.includes('actions[access_gesture_edge] != access_gesture_action'), 'a changed layout ends an armed swipe');

// In Settings (user 2026-10-11: "why can't I swipe from Settings to Home"):
// Home leaves Settings for Home, Back closes it like its X; a Settings edge
// does nothing there, and an open list, dialog, entry or the setup blocks
// every swipe.
const settingsRun = run.slice(run.indexOf('if (active_tab_index == kSettingsTab'), run.indexOf('switch (action) {'));
for (const marker of [
  'if (active_tab_index == kSettingsTab && (action == swipe_gestures::kHome || action == swipe_gestures::kBack)) {',
  'settings_screen::close_overlays();',
  'if (action == swipe_gestures::kHome) switchToFolder(root);\n    else switchToTab(0);',
  'return;',
]) assert.ok(settingsRun.includes(marker), `runSwipeAction in Settings: ${marker}`);
assert.ok(read('src/ui/tabs/settings/tab_settings.cpp').includes('void close_settings() { uiManager.switchToTab(0); }'),
  'Back closes Settings exactly like its X');
const press = ui.slice(ui.indexOf('void UIManager::settings_gesture_indev_event_cb'), ui.indexOf('void UIManager::nav_button_event_cb'));
for (const marker of [
  'if (tab != 0 && (tab != kSettingsTab || settings_screen::overlay_open())) return;',
  'if (object == self->tab_panels[tab]) {',
  'if (action == swipe_gestures::kSettings) action = swipe_gestures::kOff;',
  'self->access_gesture_tab = tab;',
]) assert.ok(press.includes(marker), `Settings swipes: ${marker}`);
assert.ok(ui.includes('if (active_tab_index != access_gesture_tab ||'), 'a swipe ends on the tab it started on');
assert.ok(ui.includes('static constexpr uint8_t kSettingsTab = 3;') && ui.includes('build_settings_tab(tab_panels[3], hotspot_cb);'));
const settingsScreen = read('src/ui/tabs/settings/settings_screen.cpp');
assert.match(settingsScreen, /bool overlay_open\(\) \{\n  return settings_parts::options_open\(\) \|\| g_dialog != Dialog::None \|\| settings_entry::is_open\(\) \|\|\n\s*settings_model::setup_step\(\) >= 0;\n\}/);
assert.ok(read('src/ui/tabs/settings/settings_parts.cpp').includes('bool options_open() { return g_options.overlay != nullptr; }'));

// --- Nothing to choose ----------------------------------------------------------------------------
for (const [file, gone] of [
  ['src/core/config/config_manager.h', /swipe_edge/],
  ['src/core/config/config_manager.cpp', /swipe_edge|"sw_(?:home|back|saver)"/],
  ['src/web/server/web_admin.cpp', /display\/gestures/],
  ['src/web/server/handlers/web_admin_handlers.cpp', /handleGestures/],
  ['src/web/server/render/web_admin_html.cpp', /gesture-(?:settings|edge)/],
  ['src/web/assets/admin.js', /gestureActions|GestureEdge|GestureMenu|SettingsSwipeSaved/],
  ['src/web/assets/admin.css', /gesture-settings/],
  ['src/core/i18n/i18n.h', /swipe_gestures_heading|edge_(?:left|right|top|bottom)/],
]) assert.doesNotMatch(read(file), gone, file);
console.log('Swipe gestures: the same on every panel, back from the bottom and the left, Settings from the top without a head bar');
