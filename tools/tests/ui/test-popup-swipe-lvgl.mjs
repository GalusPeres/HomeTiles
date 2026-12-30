// The screen's swipes over an open popup (user 2026-12-16): a touch on a
// popup armed none, the popup lies above the tiles. A swipe to the right
// closes the popup like its X and nothing else, also from the left edge; one
// to the left does nothing. An edge's action closes the popup first, Back is
// that alone. The head's pull opens its cards over the popup, which stays
// open. A control that follows the finger itself keeps its gesture
// (src/ui/shared/touch_drag.h): checked on real LVGL objects below.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {lvglHost} from '../../lib/lvgl-host.mjs';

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
// A press on the open popup arms its gestures before the screensaver's and
// the tiles' rules; every press forgets the last one's popup.
const pressed = slice(manager, 'if (code == LV_EVENT_PRESSED) {', 'if (code == LV_EVENT_RELEASED) {');
assert.match(pressed, /self->access_over_popup = false;/);
assert.ok(pressed.indexOf('popup_shell_contains(pressed_object)') > 0 &&
  pressed.indexOf('popup_shell_contains(pressed_object)') < pressed.indexOf('image_screensaver_overlay()'),
  'the popup comes before the screensaver and the tiles');
assert.match(pressed, /if \(self->active_tab_index == 0 && popup_shell_contains\(pressed_object\)\) \{\s*self->armPopupGesture\(input, pressed_object\);\s*return;/);

const arm = slice(manager, 'void UIManager::armPopupGesture(', '\n}\n');
// The left edge has no action of its own over a popup; an edge or the head
// a control owns that way arms nothing; over the screensaver only the close.
assert.match(arm, /actions\[static_cast<uint8_t>\(SettingsRevealEdge::Left\)\] = swipe_gestures::kOff;/);
assert.match(arm, /const bool own = candidate < 2 \? owned\.sideways : owned\.upright;/);
assert.match(arm, /candidate < swipe_gestures::kEdgeCount && !over_saver;/);
assert.match(arm, /const bool head_pull = swipes_on\(\) && !over_saver && home_bar::in_head\(point\.y\);/);
// The popup does not cut a card's areas along its own edge, also in the
// refresh after the card went: cut, they were narrow pieces the P4 copies
// on the CPU, and the card came up and went in steps.
const coverSource = read('src/ui/shared/card_cover.cpp');
assert.match(coverSource, /bool take_card_area\(lv_area_t\* out\) \{\s*if \(lv_obj_t\* card = shown_card\(\)\) \{\s*\*out = outer_area\(card\);\s*return true;\s*\}\s*if \(!g_gone\) return false;\s*g_gone = false;/);
assert.match(coverSource, /void gone\(lv_obj_t\* card\) \{[\s\S]*?g_gone_area = outer_area\(card\);\s*g_gone = true;/);
assert.match(read('src/ui/popups/popup_shell.cpp'), /const bool card = card_cover::take_card_area\(&card_area\);[\s\S]*?if \(card && area\.x1 >= card_area\.x1 && area\.y1 >= card_area\.y1 && area\.x2 <= card_area\.x2 &&\s*area\.y2 <= card_area\.y2\) \{[\s\S]*?outside\[out\+\+\] = area;\s*continue;/);
assert.match(arm, /const bool close_swipe =\s*swipes_on\(\) && !owned\.sideways && !touch_drag::missed_control\(point, popup_shell_root\(\), settings_gesture_pressed_object_event_cb,\s*kSettingsGestureCaptureWidth\);/);
assert.match(arm, /if \(edge == swipe_gestures::kEdgeOff && !close_swipe && !head_pull\) return;/);
assert.match(arm, /access_over_popup = true;\s*access_page_swipe = close_swipe;/);
assert.match(arm, /touch_drag::owned\(pressed_object, popup_shell_root\(\), settings_gesture_pressed_object_event_cb\)/);

// The sideways swipe over a popup is the popup's: never a page turn.
const turn = slice(manager, 'void UIManager::processPageSwipeMotion(', '\n}\n');
assert.ok(turn.indexOf('if (access_over_popup) {') > 0 && turn.indexOf('if (access_over_popup) {') < turn.indexOf('turnPage('),
  'a popup swipe never reaches turnPage');
const close = slice(manager, 'void UIManager::processPopupSwipeMotion(', '\n}\n');
// Only to the right, further sideways than up or down; the touch is let go
// of first (no tap on the card), then the popup's own X handler closes it.
assert.match(close, /if \(gone \|\| dx < kPopupCloseDistance \|\| dx <= abs_dy\) \{/);
assert.match(manager, /kPopupCloseDistance = std::max<int>\(kSettingsGestureThreshold, popup_layout::kCardWidth \/ 8\);/);
assert.doesNotMatch(close, /abs_dx|-dx/);
assert.match(close, /lv_indev_reset\(input, nullptr\);\s*Serial\.println\("\[Swipe\] popup -> closed"\);\s*popup_shell_request_close\(\);/);
assert.doesNotMatch(close, /turnPage|switchToFolder|runSwipeAction/);

// An edge's action: the popup closes first; Back and a popup that stays end it.
const action = slice(manager, 'void UIManager::runSwipeAction(uint8_t action) {', '\n}\n');
assert.match(action, /if \(access_over_popup\) \{\s*access_over_popup = false;\s*popup_shell_request_close\(\);[\s\S]*?if \(action == swipe_gestures::kBack \|\| popup_shell_active\(\)\) return;\s*\}\s*const uint16_t root/);

// The head's cards lie on the top layer above the popup and do not close it.
const pull = slice(manager, 'void UIManager::processHeadPullMotion(', '\n}\n');
assert.doesNotMatch(pull, /popup_shell_request_close|viewNavigationClosePopups/);
assert.match(read('src/ui/status/status_menu.cpp'), /g_state\.catcher = plain\(lv_layer_top\(\)\);/);
assert.match(read('src/ui/tabs/tiles/page_preview.cpp'), /g_state\.catcher = plain\(lv_layer_top\(\)\);/);
// A page or Settings chosen there closes the popup (the switch's own rule).
assert.match(read('src/ui/tabs/tiles/tab_tiles_unified.cpp'), /void tiles_switch_to_folder\(uint16_t folder_id\) \{\s*g_switch_requested_us = micros\(\);\s*viewNavigationClosePopups\(\);/);
assert.match(manager, /void UIManager::switchToTab\(uint8_t index\) \{[\s\S]*?viewNavigationClosePopups\(\);/);

// The shell closes by its popup's own X handler and refuses while it is disabled.
const shell = read('src/ui/popups/popup_shell.cpp');
const request = slice(shell, 'bool popup_shell_request_close() {', '\n}\n');
assert.match(request, /if \(!close \|\| lv_obj_has_state\(close, LV_STATE_DISABLED\)\) return false;\s*lv_obj_send_event\(close, LV_EVENT_CLICKED, nullptr\);/);

const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: the drag ownership run needs the LVGL host build (source checks passed)');
  process.exit(0);
}
const out = path.join(root, 'build/tests/popup-swipe-lvgl');
fs.mkdirSync(out, {recursive: true});
const cpp = String.raw`
#include <lvgl.h>
#include <cassert>
#include <cstdio>
#include "src/ui/shared/touch_drag.h"
static void watcher(lv_event_t*) {}
static void follows(lv_event_t*) {}
static void tapped(lv_event_t*) {}
static lv_obj_t* box(lv_obj_t* parent, int w, int h) {
  lv_obj_t* obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_set_size(obj, w, h);
  return obj;
}
#define OWNS(obj, side, up) do { \
    const touch_drag::Owned o = touch_drag::owned(obj, root, watcher); \
    if (o.sideways != side || o.upright != up) { \
      std::printf("line %d: sideways %d upright %d\n", __LINE__, o.sideways, o.upright); return 1; } } while (0)
int main() {
  lv_init();
  static uint32_t pixels[800 * 480];
  auto* display = lv_display_create(800, 480);
  lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
  lv_display_set_buffers(display, pixels, nullptr, sizeof(pixels), LV_DISPLAY_RENDER_MODE_FULL);
  lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t*, uint8_t*) { lv_display_flush_ready(d); });
  lv_obj_t* root = box(lv_screen_active(), 800, 480);
  lv_obj_t* card = box(root, 700, 400);

  // A plain button with a click and the screen's own watcher: nothing owned.
  lv_obj_t* button = box(card, 100, 60);
  lv_obj_add_event_cb(button, tapped, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(button, watcher, LV_EVENT_PRESSING, nullptr);
  OWNS(button, false, false);
  lv_obj_t* label = lv_label_create(button);
  lv_label_set_text(label, "Year");
  lv_obj_update_layout(root);
  OWNS(label, false, false);

  // A control that follows the finger through its own pressing handler (the
  // Light popup's color field), also from a child of it.
  lv_obj_t* field = box(card, 200, 200);
  lv_obj_add_event_cb(field, follows, LV_EVENT_PRESSING, nullptr);
  OWNS(field, true, true);
  OWNS(box(field, 10, 10), true, true);
  // The same handler set for presses only is no drag.
  lv_obj_t* press_only = box(card, 50, 50);
  lv_obj_add_event_cb(press_only, follows, LV_EVENT_PRESSED, nullptr);
  OWNS(press_only, false, false);

  // LVGL's own drag widgets.
  OWNS(lv_slider_create(card), true, true);
  OWNS(lv_arc_create(card), true, true);
  OWNS(lv_roller_create(card), true, true);
  // One that takes no part in gestures (level_bar.h, slider_follow.h).
  lv_obj_t* bar = box(card, 300, 20);
  lv_obj_remove_flag(bar, LV_OBJ_FLAG_GESTURE_BUBBLE);
  OWNS(bar, true, true);

  // A list that scrolls up and down owns that way only; one with nothing to
  // scroll owns none; a row that scrolls sideways owns sideways.
  lv_obj_t* list = box(card, 300, 200);
  lv_obj_t* row = box(list, 300, 60);
  lv_obj_set_pos(box(list, 300, 60), 0, 500);
  lv_obj_update_layout(root);
  OWNS(row, false, true);
  lv_obj_t* empty_list = box(card, 300, 200);
  lv_obj_t* short_row = box(empty_list, 300, 60);
  lv_obj_update_layout(root);
  OWNS(short_row, false, false);
  lv_obj_t* strip = box(card, 300, 80);
  lv_obj_t* hour = box(strip, 80, 80);
  lv_obj_set_pos(box(strip, 80, 80), 900, 0);
  lv_obj_update_layout(root);
  OWNS(hour, true, false);
  // Not scrollable although its content is larger.
  lv_obj_remove_flag(strip, LV_OBJ_FLAG_SCROLLABLE);
  OWNS(hour, false, false);
  // The look-up ends at the root: what lies above it does not count.
  lv_obj_add_event_cb(lv_screen_active(), follows, LV_EVENT_PRESSING, nullptr);
  lv_obj_add_event_cb(root, follows, LV_EVENT_PRESSING, nullptr);
  OWNS(label, false, false);

  // A slider missed by a little: no gesture of the screen, whatever object
  // lies under the finger. Further away it is one.
  lv_obj_t* popup = box(root, 700, 400);
  lv_obj_t* level = box(popup, 300, 40);
  lv_obj_set_pos(level, 100, 200);
  lv_obj_remove_flag(level, LV_OBJ_FLAG_GESTURE_BUBBLE);
  lv_obj_t* thin = lv_slider_create(popup);
  lv_obj_set_size(thin, 200, 4);
  lv_obj_set_pos(thin, 450, 60);
  lv_obj_t* tap = box(popup, 80, 80);
  lv_obj_set_pos(tap, 600, 300);
  lv_obj_add_event_cb(tap, tapped, LV_EVENT_CLICKED, nullptr);
  lv_obj_update_layout(root);
  auto missed = [&](int x, int y) { return touch_drag::missed_control(lv_point_t{x, y}, popup, watcher, 56); };
  if (!missed(200, 195) || !missed(200, 245) || !missed(200, 161) || !missed(410, 210)) return 2;
  if (missed(200, 155) || missed(200, 285) || missed(450, 220) || missed(20, 20)) return 3;
  if (!missed(500, 80) || missed(500, 130)) return 4;  // A thin one: half a finger at least.
  if (missed(610, 290) || missed(640, 340)) return 5;  // A button is only tapped.
  lv_obj_add_flag(level, LV_OBJ_FLAG_HIDDEN);
  if (missed(200, 195)) return 6;
  lv_obj_remove_flag(level, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(popup, LV_OBJ_FLAG_HIDDEN);
  if (touch_drag::missed_control(lv_point_t{200, 195}, root, watcher, 56) &&
      !touch_drag::missed_control(lv_point_t{200, 195}, card, watcher, 56)) return 7;
  if (touch_drag::missed_control(lv_point_t{200, 195}, nullptr, watcher, 56)) return 8;
  std::printf("OK\n");
  return 0;
}
`;
const source = path.join(out, 'test.cpp');
fs.writeFileSync(source, cpp);
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
let result = spawnSync(host.cxx, [...host.flags, '-std=c++17', '-Wno-deprecated-declarations', source, host.archive,
  '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
assert.match(result.stdout, /^OK$/m);
console.log('Swipes over an open popup: right closes it, edges close it first, the head pulls its cards over it, drag controls keep their gesture: PASS');
