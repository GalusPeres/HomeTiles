// The swipe up from the bottom edge goes one level up, as on a phone (user
// 2026-12-27, tried on an iPhone): a popup, a card or Settings closes and what
// lay under it stays, a folder gives way to its page, a page to Home, and on
// Home the screensaver opens. The panel's own functions run here from one level
// to the next.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const manager = fs.readFileSync(path.join(root, 'src/ui/ui_manager.cpp'), 'utf8').replace(/\r\n/g, '\n');
const take = (start) => {
  const at = manager.indexOf(`\n${start}`) + 1;
  assert.ok(at > 0, start);
  return manager.slice(at, manager.indexOf('\n}\n', at) + 3);
};
// The page goes with the finger to the same place.
assert.match(manager, /if \(access_gesture_action == swipe_gestures::kBack && !status_menu::is_open\(\) && slideFromEdge\(input, oneBack\(\), released\)\) return;/);

const switchOff = manager.slice(manager.indexOf('static bool swipes_on()'), manager.indexOf('// An armed swipe inside the screen that turns the page'));
assert.match(switchOff, /^static bool swipes_on\(\)[\s\S]*static void swipe_actions\(/);

const out = compileAndRun({
  label: 'one level up',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <string>
#include "src/core/config/swipe_gestures.h"
enum class SettingsRevealEdge : uint8_t { Left = 0, Right = 1, Top = 2, Bottom = 3 };
struct lv_indev_t {}; struct lv_point_t { int32_t x = 0, y = 0; };
lv_point_t g_now;
void lv_indev_get_point(lv_indev_t*, lv_point_t* p) { *p = g_now; }
void lv_indev_wait_release(lv_indev_t*) {}
void lv_indev_reset(lv_indev_t*, void*) {}
struct { template <typename... A> void printf(const char*, A...) {} void println(const char*) {} } Serial;
bool g_head_bar = true;
struct { struct Config { bool swipes = true, settings_tile_hidden = false; } config; const Config& getConfig() const { return config; } } configManager;
// Home 0; the pages 3 and 7, the second one's tile lies in folder 5; folder 5
// on page 3, folder 6 in it.
struct {
  uint16_t active = 0;
  uint16_t rootFolderId() const { return 0; }
  uint16_t getActiveFolderId() const { return active; }
  uint16_t getFolderParent(uint16_t f) const { return f == 5 ? 3 : f == 6 || f == 7 ? 5 : 0; }
} tileConfig;
namespace tile_layouts { int page_number(uint16_t f) { return f == 0 ? 0 : f == 3 ? 1 : f == 7 ? 2 : -1; } }
namespace scroll_lock { bool scrolls_upright(const lv_indev_t*) { return false; } }
namespace home_bar { void cancel_press() {} bool in_head(int32_t y) { return y < 60; } }
namespace grid_layout { bool head_bar() { return g_head_bar; } int32_t screen_w() { return 480; } int32_t screen_h() { return 480; } }
${switchOff}
struct lv_obj_t {}; struct lv_event_t {};
using lv_event_cb_t = void (*)(lv_event_t*);
enum { LV_EVENT_PRESSING, LV_EVENT_DELETE };
void lv_obj_add_event_cb(lv_obj_t*, lv_event_cb_t, int, void*) {}
void settings_gesture_pressed_object_event_cb(lv_event_t*) {}
lv_obj_t* popup_shell_root() { return nullptr; }
bool popup_shell_over_screensaver() { return false; }
namespace touch_drag {
struct Owned { bool sideways = false, upright = false; };
Owned owned(lv_obj_t*, lv_obj_t*, lv_event_cb_t) { return {}; }
bool missed_control(const lv_point_t&, lv_obj_t*, lv_event_cb_t, int32_t) { return false; }
}
bool g_overview = false, g_status = false, g_popup = false, g_overlay = false, g_saver = false;
namespace page_preview { bool is_open() { return g_overview; } void close() { g_overview = false; } }
namespace status_menu { bool is_open() { return g_status; } void close() { g_status = false; } }
namespace settings_screen { void close_overlays() { g_overlay = false; } }
bool popup_shell_active() { return g_popup; }
void popup_shell_request_close() { g_popup = false; }
void show_image_screensaver() { g_saver = true; }
static constexpr uint8_t kPageSwipe = 0xFE, kScreensaverSwipe = 0xFD, kHeadPull = 0xFC, kSettingsTab = 3;
static constexpr int kSettingsGestureThreshold = 48, kSettingsGestureCaptureWidth = 34;
struct UIManager {
  uint8_t active_tab_index = 0, access_gesture_tab = 0, access_gesture_edge = 0, access_gesture_action = 0;
  bool access_gesture_eligible = false, access_gesture_triggered = false, access_page_swipe = false, access_over_popup = false, home_stood = false;
  lv_point_t access_gesture_start;
  lv_obj_t* access_gesture_pressed_object = nullptr;
  void armPopupGesture(lv_indev_t* input, lv_obj_t* pressed_object);
  void detachSettingsGesturePressedObject() {}
  void cancelTouchGesture() {}
  bool pulledSideways(bool) { return false; }
  void processPageSwipeMotion(lv_indev_t*, bool) {}
  void processScreensaverSwipeMotion(lv_indev_t*, bool) {}
  void processHeadPullMotion(lv_indev_t*, bool) {}
  void requestSettingsAccess() {}
  void switchToFolder(uint16_t f) { active_tab_index = 0; tileConfig.active = f; }
  void switchToTab(uint8_t t) { active_tab_index = t; }
  void processSettingsGestureMotion(lv_indev_t* input, bool released);
  uint16_t oneBack() const;
  void runSwipeAction(uint8_t action);
  // A finger that comes down at an edge, as the press handler arms it.
  void swipe(uint8_t edge) {
    uint8_t actions[swipe_gestures::kEdgeCount];
    swipe_actions(actions);
    access_gesture_edge = edge; access_gesture_action = actions[edge]; access_gesture_tab = active_tab_index;
    access_gesture_eligible = actions[edge] != swipe_gestures::kOff; access_gesture_triggered = false; access_over_popup = g_popup;
    home_stood = active_tab_index == 0 && tileConfig.active == 0 && !g_overview && !g_status && !g_popup;
    access_gesture_start = g_now = edge == 3 ? lv_point_t{240, 470} : lv_point_t{4, 240};
    lv_indev_t input;
    if (g_popup) {
      // Over a popup its own arming decides.
      lv_obj_t pressed;
      access_gesture_eligible = access_over_popup = false; access_gesture_action = 0; access_gesture_edge = 4;
      armPopupGesture(&input, &pressed);
    }
    g_now = edge == 3 ? lv_point_t{240, 380} : lv_point_t{94, 240};
    processSettingsGestureMotion(&input, false);
  }
  std::string where() const {
    if (g_saver) return "saver";
    return (active_tab_index == kSettingsTab ? "settings " : "") + std::to_string(tileConfig.active) + (g_popup ? " popup" : "") + (g_status ? " status" : "") + (g_overview ? " overview" : "");
  }
} ui;
${['void UIManager::armPopupGesture(', 'void UIManager::processSettingsGestureMotion(', 'uint16_t UIManager::oneBack() const {', 'void UIManager::runSwipeAction('].map(take).join('\n')}
int main() {
  const auto line = [](const char* name, int swipes, uint8_t edge = 3) {
    std::printf("%s: %s", name, ui.where().c_str());
    for (int i = 0; i < swipes; ++i) { ui.swipe(edge); std::printf(" > %s", ui.where().c_str()); }
    std::puts("");
    g_saver = g_popup = g_status = g_overview = false; ui.active_tab_index = 0; tileConfig.active = 0;
  };
  tileConfig.active = 6; g_popup = true; line("popup", 5);
  tileConfig.active = 7; line("page", 2);
  tileConfig.active = 3; g_popup = true; line("popup on a page", 3);
  tileConfig.active = 3; ui.active_tab_index = 3; line("settings", 2);
  tileConfig.active = 3; g_status = true; line("status", 2);
  g_overview = true; line("overview", 2);
  g_status = true; line("status at home", 2);
  // The classic layout has the same from the bottom edge; from the left one it
  // is only the way back: Home stays.
  g_head_bar = false;
  tileConfig.active = 6; g_popup = true; line("classic", 5);
  tileConfig.active = 5; line("side", 3, 0);
  // Switched off (Global tab, user 2026-12-30): no swipe does anything, over a
  // popup neither.
  configManager.config.swipes = false;
  tileConfig.active = 5; line("off, side", 2, 0);
  for (bool bar : {true, false}) {
    g_head_bar = bar;
    tileConfig.active = 6; g_popup = true; line("off, popup", 2);
    tileConfig.active = 3; line("off, page", 2);
    line("off, home", 2);
  }
}
`,
});
if (out !== null) {
  assert.deepEqual(out.trim().split(/\r?\n/), [
    'popup: 6 popup > 6 > 5 > 3 > 0 > saver',
    'page: 7 > 0 > saver',
    'popup on a page: 3 popup > 3 > 0 > saver',
    'settings: settings 3 > 3 > 0',
    'status: 3 status > 3 > 0',
    'overview: 0 overview > 0 > saver',
    'status at home: 0 status > 0 > saver',
    'classic: 6 popup > 6 > 5 > 3 > 0 > saver',
    'side: 5 > 3 > 0 > 0',
    'off, side: 5 > 5 > 5',
    ...['popup: 6 popup > 6 popup > 6 popup', 'page: 3 > 3 > 3', 'home: 0 > 0 > 0',
      'popup: 6 popup > 6 popup > 6 popup', 'page: 3 > 3 > 3', 'home: 0 > 0 > 0'].map(line => `off, ${line}`),
  ]);
}
console.log('Swipe up: a popup, a folder, a page, Home, the screensaver, one after the other');
