// The screensaver behind Home's own swipe (user 2026-12-23: paging back one
// too many ended in it): Home's edge swipe once more, on Home, opens it, up
// from the bottom edge on a new panel. The swipe back the way it came in goes
// to Home, also one from right to left as before (user 2026-10-22). A tap on
// its free background still closes it and its tiles keep their taps.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const slice = (text, start, end) => {
  const from = text.indexOf(start);
  assert.ok(from >= 0, 'missing ' + start);
  const to = text.indexOf(end, from + start.length);
  assert.ok(to > from, 'missing end ' + end);
  return text.slice(from, to + end.length);
};

const manager = read('src/ui/ui_manager.cpp');
const saver = read('src/ui/screensaver/image_screensaver.cpp');

// Paging back ends on Home, however often.
const turn = slice(manager, 'void UIManager::turnPage(int step) {', '\n}\n');
assert.doesNotMatch(turn, /screensaver\(/);
assert.match(turn, /if \(page >= 0\) \{\s*showPage\(page \+ step\);\s*return;\s*\}/);
assert.match(slice(manager, 'void UIManager::showPage(int number) {', '\n}\n'), /if \(number < 0 \|\| number > count \|\| number == current\) return;/);
// The way in: Home's edge swipe, or the one from the bottom edge that goes one
// level up (test-swipe-one-up.mjs), while Home alone stood on the screen as the
// finger came down, so neither the end of a swipe to Home nor one over a popup,
// the overview or a card. Like the edge swipe of its own it opens the
// screensaver also when it never starts on its own.
const edge = slice(manager, 'void UIManager::processSettingsGestureMotion(', '\n}\n');
assert.match(edge, /lv_indev_reset\(input, nullptr\);[\s\S]*?if \(\(access_gesture_action == swipe_gestures::kHome \|\| up\) && home_stood && !access_over_popup\) \{\s*Serial\.println\("\[Swipe\] Home again -> screensaver"\);\s*show_image_screensaver\(\);\s*return;\s*\}[\s\S]*?page_preview::close\(\);[\s\S]*?\n  runSwipeAction\(access_gesture_action\);/);
assert.match(manager, /self->home_stood = self->active_tab_index == 0 && tileConfig\.getActiveFolderId\(\) == tileConfig\.rootFolderId\(\) &&\s*!tiles_folder_switch_pending\(\) && !page_slide::active\(\) && !page_preview::is_open\(\) &&\s*!status_menu::is_open\(\) && !popup_shell_active\(\);/);
assert.ok(manager.indexOf('self->home_stood =') < manager.indexOf('self->armPopupGesture(input, pressed_object);'));
assert.doesNotMatch(edge, /auto_screensaver/);
const action = slice(manager, 'void UIManager::runSwipeAction(uint8_t action) {', '\n}\n');
assert.match(action, /case swipe_gestures::kScreensaver:\s*show_image_screensaver\(\);/);

// The overlay is known while it is shown.
assert.match(read('src/ui/screensaver/image_screensaver.h'), /lv_obj_t\* image_screensaver_overlay\(\);/);
assert.match(slice(saver, 'lv_obj_t* image_screensaver_overlay() {', '\n}\n'), /return g_state \? g_state->overlay : nullptr;/);

// The way back: a press on the screensaver, on any tab, arms only its own
// swipe; a control that drags itself keeps its gesture.
const press = slice(manager, 'void UIManager::settings_gesture_indev_event_cb(lv_event_t* event) {', '\n}\n');
const armed = slice(press, 'if (lv_obj_t* saver = image_screensaver_overlay()) {', '\n      return;\n    }\n');
assert.ok(press.indexOf('image_screensaver_overlay()') < press.indexOf('const uint8_t tab = self->active_tab_index;'),
  'The screensaver is checked before the tab');
assert.match(armed, /if \(object == saver\) \{\s*on_saver = true;\s*break;\s*\}\s*if \(!lv_obj_has_flag\(object, LV_OBJ_FLAG_GESTURE_BUBBLE\)\) drags_itself = true;/);
assert.match(armed, /if \(!on_saver \|\| drags_itself\) return;/);
assert.match(armed, /self->access_gesture_action = kScreensaverSwipe;/);
assert.match(armed, /self->access_gesture_eligible = true;/);
assert.match(armed, /lv_obj_add_event_cb\(pressed_object, settings_gesture_pressed_object_event_cb, LV_EVENT_PRESSING, self\);/);
// Its taps stay as they are: no touch watching that would swallow them.
assert.doesNotMatch(armed, /touch_watched|lv_indev_stop_processing/);
// Its own marker beside the page swipe's.
assert.match(manager, /static constexpr uint8_t kPageSwipe = 0xFE;\s*\/\/[^\n]*\n\s*static constexpr uint8_t kScreensaverSwipe = 0xFD;/);

const motion = slice(manager, 'void UIManager::processSettingsGestureMotion(', '\n}\n');
assert.match(motion, /if \(access_gesture_action == kScreensaverSwipe\) \{\s*processScreensaverSwipeMotion\(input, released\);\s*return;\s*\}/);

// Past the swipe distance (swipe_gestures::leaves_screensaver); the touch is
// let go of first (no tap on a tile or the background), then the
// screensaver closes and Home shows (from Settings too).
const back = slice(manager, 'void UIManager::processScreensaverSwipeMotion(lv_indev_t* input, bool released) {', '\n}\n');
assert.match(back, /if \(!swipe_gestures::leaves_screensaver\(configManager\.getConfig\(\)\.home_swipe_edge, dx, dy, kSettingsGestureThreshold\) \|\|\s*!is_image_screensaver_visible\(\)\) \{\s*if \(released\) \{\s*access_gesture_eligible = false;\s*detachSettingsGesturePressedObject\(\);\s*\}\s*return;\s*\}/);
assert.match(back, /if \(!released\) lv_indev_wait_release\(input\);\s*lv_indev_reset\(input, nullptr\);\s*Serial\.println\("\[Swipe\] screensaver -> Home"\);\s*hide_image_screensaver\(\);\s*runSwipeAction\(swipe_gestures::kHome\);/);
assert.match(action, /if \(active_tab_index == kSettingsTab && \(action == swipe_gestures::kHome \|\| action == swipe_gestures::kBack\)\) \{\s*settings_screen::close_overlays\(\);\s*if \(action == swipe_gestures::kHome\) switchToFolder\(root\);/);
// Leaving the screensaver runs this one too: it must not open it again.
assert.match(action, /case swipe_gestures::kHome:\s*if \(folder != root\) switchToFolder\(root\);/);

// A tap on the free background still closes it.
assert.match(slice(saver, 'void on_global_screensaver_clicked(lv_event_t* e) {', '\n}\n'),
  /if \(g_state && lv_event_get_target\(e\) == g_state->overlay\) \{\s*hide_image_screensaver\(\);/);
assert.match(saver, /lv_obj_add_event_cb\(st->overlay, on_global_screensaver_clicked,\s*LV_EVENT_CLICKED, nullptr\);/);

const out = compileAndRun({label: 'leaves screensaver', harness: `
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include "src/core/config/swipe_gestures.h"
using swipe_gestures::leaves_screensaver;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\\n", __LINE__, #x); return 1; } } while (0)
int main() {
  constexpr int32_t least = 48;
  // Home from the bottom edge, or none: down goes out, up stays.
  for (uint8_t home : {uint8_t(3), uint8_t(4)}) {
    CHECK(leaves_screensaver(home, 10, 60, least) && !leaves_screensaver(home, 10, -60, least) && !leaves_screensaver(home, 60, 10, least));
  }
  CHECK(leaves_screensaver(2, 0, -60, least) && !leaves_screensaver(2, 0, 60, least));
  CHECK(leaves_screensaver(1, 60, 0, least) && leaves_screensaver(1, 0, 60, least) && !leaves_screensaver(0, 60, 0, least));
  // From right to left always, never short of the distance nor aslant.
  for (uint8_t home = 0; home < 5; ++home) {
    CHECK(leaves_screensaver(home, -60, 20, least));
    CHECK(!leaves_screensaver(home, -47, 0, least) && !leaves_screensaver(home, 0, 47, least) && !leaves_screensaver(home, 0, 0, least) && !leaves_screensaver(home, 60, 60, least));
  }
  std::puts("ok");
  return 0;
}
`});
assert.ok(out === null || out.trim() === 'ok', out);
console.log('Screensaver swipe: Home again opens it, the way back or a tap closes it, paging back ends on Home');
