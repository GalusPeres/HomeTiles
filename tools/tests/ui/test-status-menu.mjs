// The status card (user 2026-12-07, mockup
// build/design-mockups/notifications/interactive.html): the head's right
// side opens it, the gear lives in it, its Timer tab is the Timers popup,
// and every text comes from the central Strings in every language.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n?/g, '\n');

const card = read('src/ui/status/status_menu.cpp');
const bar = read('src/ui/tabs/tiles/home_bar.cpp');
const timers = read('src/ui/timers/timer_ui.cpp');

// The head: no gear any more; its right side is one touch area as high as
// the X's box that opens the card, up to the screen's right on every level.
assert.doesNotMatch(bar, /on_gear|"cog"/);
assert.match(bar, /void on_status\(lv_event_t\*\) \{ status_menu::open\(status_menu::Tab::Status\); \}/);
assert.match(bar, /const int right = grid_layout::screen_w\(\) - GRID_GAP;[\s\S]*?const int time_side = right - \(time_left \+ g\.time_w\);\s*const bool time_alone = config\.head_clock && !dots;\s*int left = status_left - \(time_alone && time_side > places\.frame \? time_side : places\.frame\);\s*if \(right - left < g\.close\) left = right - g\.close;/);
assert.match(bar, /lv_obj_set_size\(status, right - left, g\.close\);[\s\S]*?lv_obj_add_event_cb\(status, on_status, LV_EVENT_CLICKED, nullptr\);/);
// The pile of what goes on has its own touch beside it (head_stack.h).
assert.doesNotMatch(timers, /add_head_pill/);

// The card mirrors the pages' overview: one grid gap from the right and the
// top, the head's frame and corner, the head's time in the head's place.
assert.match(card, /p\.card_x = screen_w - GRID_GAP - p\.card_w;\s*p\.card_y = head\.center_y - head\.disc \/ 2 - nav\.frame;/);
assert.match(card, /lv_obj_set_style_radius\(card, head\.disc \/ 2 \+ p\.frame, 0\);/);
assert.match(card, /const int time_left = home_bar::time_x\(\) - p\.card_x;\s*if \(config\.head_clock\) home_bar::create_time\(card, time_left, mid\);/);
// On an upright or square screen the mockup's 600 of 720 pixels (b694 HW:
// the whole width was too wide on the 480 panel).
assert.match(card, /p\.card_w = screen_w > grid_layout::screen_h\(\) \? s\(624\) : screen_w \* 5 \/ 6;/);
// The head's right side closes the card again where it opened it (b694 HW:
// it could not be closed there); no X of a folder's ends it any more.
assert.doesNotMatch(card.slice(card.indexOf('void build_head('), card.indexOf('// A slider row')), /window-close/);
assert.match(card, /const int area_right = p\.card_w;\s*int area_left = right - p\.frame;\s*if \(area_right - area_left < head\.close\) area_left = area_right - head\.close;/);
assert.match(card, /lv_obj_set_size\(area, area_right - area_left, head\.close\);[\s\S]*?lv_obj_add_event_cb\(area, on_outside, LV_EVENT_CLICKED, nullptr\);/);
// Sleep draws the screen without the card before the drawing stops (b698
// HW: the wake showed the card's last picture, as if it had stayed open).
assert.match(card, /void on_sleep\(lv_event_t\*\) \{[\s\S]*?close\(\);\s*if \(display\) lv_refr_now\(display\);\s*powerManager\.enterDisplaySleep\(\);/);
// The card's head shows the time only: the pile stays where it is under the
// card (user 2026-12-08).
assert.doesNotMatch(card, /add_head_pill|add_head_bell/);
// Untouched it closes after the same time as the pages card on the left.
assert.match(card, /constexpr uint32_t kIdleCloseMs = 10000;/);
assert.match(card, /void on_tick\(lv_timer_t\*\) \{\s*if \(lv_display_get_inactive_time\(nullptr\) >= kIdleCloseMs\) \{\s*close\(\);/);
// No dimming, no whole-screen redraw: built and removed like the overview.
assert.match(card, /lv_display_enable_invalidation\(display, false\);\s*g_state\.catcher = plain\(lv_layer_top\(\)\);/);
assert.doesNotMatch(card, /LV_OPA_60|lv_anim_/);

// The Settings' own sliders and values; the volume only with a speaker.
assert.match(card, /settings_model::brightness_changed\(value, final\);/);
assert.match(card, /settings_model::volume_changed\(value, final\);/);
assert.match(card, /p\.volume = settings_model::sound_values\(\)\.speaker;/);
assert.match(card, /if \(p\.volume\) \{[\s\S]*?slider_row\(card, p, y, "volume-high"/);
// Sleep and Settings close the card first; Settings through the PIN gate.
assert.match(card, /void on_settings\(lv_event_t\*\) \{\n  close\(\);\n  uiManager\.requestSettingsAccess\(\);\n\}/);

// The Timer tab only with voice timers; it starts, pauses, adds and cancels
// through the Bridge requests, and a changed list builds the card again
// only while no finger is down.
assert.match(card, /if \(tab == Tab::Timer && !p\.timers\) tab = Tab::Status;/);
assert.match(card, /if \(!p\.timers\) return;\n\n  const int inset = s\(4\);/, 'no tabs without timers');
assert.match(card, /constexpr uint32_t kPresetMinutes\[\] = \{1, 3, 5, 10, 15, 30\};/);
assert.match(card, /if \(voice_timers::requestStart\(seconds\)\) open\(Tab::Status\);/);
for (const op of ['"pause" : "resume"', '"cancel"']) assert.ok(card.includes(op), op);
assert.match(card, /voice_timers::requestAdd\(row->id, 60\);/);
assert.ok(card.includes('if (!finger_down()) list_changed();'));
// The status list shows the next timer only; the Timer tab every one.
// One order for timers and messages (status_order.h), the newest first.
assert.ok(card.includes('const uint8_t count = status_order::collect(items, status_order::kMaxItems, true, timers);'));
assert.ok(card.includes('if (voice_timers::timerAt(items[i].index, &timer, &left)) timer_row(list, list_w, timer, left, true);'));
// The list is cut hard: no fade, no rounding (user 2026-12-07).
const list = card.slice(card.indexOf('lv_obj_t* row_list('), card.indexOf('void build_status('));
assert.doesNotMatch(list, /grad|lv_obj_set_style_radius\(list, [^,]+, 0\)/);
// The icons stand in by the same step as the list's rows on both sides, so
// a row's circle stays under the slider icons (user 2026-12-09).
assert.match(card, /int row_inset\(\) \{ return s\(4\); \}/);
assert.match(card, /lv_obj_set_pos\(icon, side \+ row_inset\(\), /);
assert.match(card, /const int list_x = p\.pad \+ row_inset\(\);\s+const int list_w = p\.card_w - 2 \* list_x;\s+(?:\/\/[^\n]*\n\s+)*lv_obj_t\* list = row_list\(card, list_x, y, list_w, s\(264\) \+ \(p\.volume \? 0 : s\(72\)\)\);/);
// The card is as tall on every board (user 2026-12-12: the S3's, without the
// volume slider, was a row shorter than the 4B's): the list takes its place.
assert.match(card, /p\.nav_y = p\.body_y \+ 2 \* s\(72\) \+ s\(13\) \+ s\(264\) \+ s\(16\);/);
// It scrolls like the Media popup's library list (user 2026-12-09): a thin
// round scrollbar right of the rows, a rubber band at its ends, momentum.
assert.ok(list.includes('lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);'));
assert.ok(list.includes('LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_MOMENTUM));'));
assert.ok(!list.includes('LV_SCROLLBAR_MODE_OFF'));
assert.ok(list.includes('lv_obj_set_size(list, w + list_bar_gap() + list_bar_width(), h);'));
assert.ok(list.includes('lv_obj_set_style_radius(list, LV_RADIUS_CIRCLE, LV_PART_SCROLLBAR);'));
// The list takes the finger itself: a message's row is not clickable, so a
// drag on it went to the card behind and nothing scrolled (user 2026-12-09).
assert.match(list, /lv_obj_add_flag\(list, static_cast<lv_obj_flag_t>\(LV_OBJ_FLAG_SCROLLABLE \| LV_OBJ_FLAG_CLICKABLE\)\);/);

// Every popup hide path takes the card away (the Timers popup's paths).
assert.match(timers, /void hide_popup\(\) \{ status_menu::close\(\); \}/);
assert.match(timers, /bool popup_visible\(\) \{ return status_menu::timer_tab_open\(\); \}/);

// Texts: only from Strings, in all nine languages, after the timer texts.
for (const field of ['status_title', 'status_empty', 'timers_title', 'timer_minutes', 'timer_add_minute']) {
  assert.match(card, new RegExp(`tr\\(\\)\\.${field}`), field);
}
for (const call of card.matchAll(/lv_label_set_text(?:_fmt)?\([^,]+,\s*"([^"]*)"/g)) {
  assert.doesNotMatch(call[1].replace(/%[sdu]/g, ''), /[A-Za-z]/, `literal display text: "${call[1]}"`);
}
assert.doesNotMatch(card, /text_label\([^;]*, "[A-Za-z][^"]*"\)/, 'no literal words in labels');
const header = read('src/core/i18n/i18n.h');
const fields = [...header.slice(header.indexOf('struct Strings {'), header.indexOf('const char* code;'))
  .matchAll(/const char\* (\w+);/g)].map((m) => m[1]);
// The Notifications page's 62 texts sit between the rows and the fields.
const statusOf = (list) => [...list.slice(14, 20), ...list.slice(82, 85)];
assert.deepEqual(statusOf(fields), ['status_title', 'status_empty', 'status_mic_title', 'status_mic_listening',
                                    'status_camera_title', 'status_camera_running', 'timer_field_hours',
                                    'timer_field_minutes', 'timer_field_seconds']);
const tables = [...read('src/core/i18n/i18n.cpp').matchAll(/static const Strings kStrings(\w+) = \{\n((?:\s+".*",\n){85})/g)];
assert.equal(tables.length, 9, 'all nine languages');
for (const [, lang, block] of tables) {
  const values = statusOf([...block.matchAll(/^\s+"(.*)",$/gm)].map((m) => m[1]));
  assert.equal(values.length, 9, lang);
  for (const value of values) assert.ok(value.length > 0, `${lang} has every status text`);
  // The three fields are two letters each, so the box keeps its width.
  for (const value of values.slice(6)) assert.equal([...value].length, 2, `${lang} field "${value}"`);
}
const byLang = new Map(tables.map(([, lang, block]) => [lang, [...block.matchAll(/^\s+"(.*)",$/gm)].map((m) => m[1])]));
assert.equal(byLang.get('De')[14], 'Status');
assert.equal(byLang.get('De')[15], 'Nichts Neues');
assert.equal(byLang.get('En')[15], 'Nothing new');
// What records has its row: the microphone and the built-in camera, in the
// head dots' colors; a tap leads to Settings, the camera's X ends its stream.
assert.deepEqual(byLang.get('De').slice(16, 20), ['Mikrofon', 'Hört zu', 'Kamera', 'Kamera läuft']);
assert.match(card, /return \(speaker::micListening\(\) \? 1 : 0\) \| \(local_camera::indicatorActive\(\) \? 2 : 0\);/);
// What records stands small before the time, not as a row (user 2026-12-09).
assert.ok(card.includes('if (live & 1) mark(home_bar::kMicDot, "microphone", on_settings);'));
assert.ok(!card.includes('live_row('));
assert.ok(card.includes('if (live & 2) mark(home_bar::kCameraDot, "webcam", on_camera_end);'));
assert.ok(card.includes('lv_obj_t* disc = press_area(card, size, size, live_tone.control, on_click, nullptr);'));
// The marks: the icon in the dot's color, no circle at rest, the head dots' order (camera, then microphone).
// The status card is the popups' card (the tile's darker one went back, b778).
assert.ok(card.includes('home_bar::apply_head_card_frame(card);'), 'with the head cards frame line');
assert.ok(card.includes('lv_obj_center(icon_label(disc, icon, color));'));
assert.ok(card.includes('uint32_t card_color() { return home_bar::head_card(); }'));
assert.ok(card.indexOf('if (live & 1) mark(home_bar::kMicDot') < card.indexOf('if (live & 2) mark(home_bar::kCameraDot') && card.indexOf('if (live & 1) mark(home_bar::kMicDot') > 0);

// The kept Status card is built again when the Settings PIN changes, so the
// gear's lock mark comes and goes with it (user 2026-12-13: the lock stayed
// after the PIN was removed until a restart).
assert.match(card, /g_state\.kept_pin == configManager\.getConfig\(\)\.settings_pin_enabled &&/);
assert.match(card, /g_state\.kept_pin = configManager\.getConfig\(\)\.settings_pin_enabled;/);
assert.ok(card.indexOf('bool kept_fresh()') < card.indexOf('g_state.kept_pin == configManager'));

console.log('Status card: opened from the head, gear and timers inside, texts central');
