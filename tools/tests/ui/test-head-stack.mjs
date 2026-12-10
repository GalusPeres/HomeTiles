// The head's pile of what goes on (user 2026-12-08, mockup
// build/design-mockups/notifications/interactive.html; head_stack.h): the
// turn's numbers on the host (head_stack_math.h), what the pile is made of,
// its touch, the dots before the time, and the Web Admin's switches.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n?/g, '\n');

const stack = read('src/ui/status/head_stack.cpp');
const bar = read('src/ui/tabs/tiles/home_bar.cpp');

// --- What the pile shows ----------------------------------------------------
// Every message first, until it is dismissed, then the running timers, the
// next to end in front.
assert.ok(stack.includes('for (uint8_t i = 0; i < g_count; ++i) g_items[i] = {items[i].timer, items[i].index};'));
assert.ok(stack.includes('status_order::collect(items, static_cast<uint8_t>(kMaxItems), config.head_messages,'));
// A row is a half-height tile of the shown grid with the tile's card and
// frame line (user 2026-12-09), the circle 4 inside, the rows behind 7 lower
// and 14 narrower on each side.
assert.match(stack, /inline int row_height\(\) \{ return \(grid_layout::shown\(\)\.cell_h - GRID_GAP\) \/ 2; \}\s*constexpr int kInset = s\(4\);\s*constexpr int kStepY = s\(7\);\s*constexpr int kStepX = s\(14\);/);
assert.match(stack, /const uint32_t card = tileDefaultBgColor\(\);/);
assert.match(stack, /const bool filled = item\.timer \|\| \(found && message\.fill && message\.has_color\);/);
assert.ok(stack.includes('pile->color[slot] = filled ? settings_style::from_icon_card(card, accent) : c.group;'), 'a plain message is a step lighter than the card');
assert.match(stack, /ui_surface_style::apply_global_tile_border\(row\);/);
// A row behind is darker: its line follows, only when the color changed.
assert.match(stack, /if \(color != pile->shown\[i\]\) \{\s*pile->shown\[i\] = color;\s*lv_obj_set_style_bg_color\(row, lv_color_hex\(color\), 0\);\s*ui_surface_style::refresh_tile_border\(row\);/);
// At rest a pile is its front row and the pills of two behind (every cached
// grid has a head); the other rows exist only while a finger turned it.
assert.match(stack, /pile->built = live \? g_count : \(g_count < 3 \? g_count : 3\);\s*for \(uint8_t i = 0; i < pile->built; \+\+i\) build_row\(pile, i, live \|\| i == 0\);/);
assert.match(stack, /if \(g_glide\.home\) come_to_rest\(\);/);
assert.ok(stack.includes('lv_label_set_long_mode(name_label, LV_LABEL_LONG_DOT);'));
// In the screen's middle when that is free, else at the right.
assert.match(stack, /const int x = mid >= nav_end \+ s\(16\) && mid \+ pile_w <= right \? mid : right - pile_w;/);
// The count from two on, always red.
// One item shows its 1 too.
// The count for a single message too, from one badge shared with the pill
// over a popup (message_banner.cpp).
assert.match(stack, /lv_obj_t\* count_badge\(lv_obj_t\* parent, int right, int top, uint8_t count\) \{\n\s+if \(!parent \|\| !count\) return nullptr;[\s\S]*?lv_obj_set_style_bg_color\(badge, lv_color_hex\(kBadgeRed\), 0\);/);
assert.match(stack, /count_badge\(bar, x \+ pile_w, top, g_count\);/);

// --- Touch --------------------------------------------------------------------
// Its own: no gesture bubbling, so a drag turns the pile and never the page.
assert.match(stack, /lv_obj_remove_flag\(pile->box, static_cast<lv_obj_flag_t>\(LV_OBJ_FLAG_GESTURE_BUBBLE \| LV_OBJ_FLAG_SCROLL_CHAIN\)\);/);
assert.match(read('src/ui/ui_manager.cpp'), /if \(!lv_obj_has_flag\(object, LV_OBJ_FLAG_GESTURE_BUBBLE\)\) drags_itself = true;/);
// A tap opens the status card.
// A tap is a finger that stayed within 12 px of where it came down: further
// and the pile follows it (simulator 2026-12-09: with a whole row a 45 px drag
// opened the status card); the way it trembled in between does not add up.
assert.ok(stack.includes("inline int turn_start() { return s(12); }"));
assert.match(stack, /const int32_t away = now\.y > g_drag_from_y \? now\.y - g_drag_from_y : g_drag_from_y - now\.y;\n\s+if \(away > g_drag_moved\) g_drag_moved = away;/);
assert.match(stack, /if \(g_count < 2 \|\| g_drag_moved < turn_start\(\)\) return;/);
assert.match(stack, /if \(code == LV_EVENT_RELEASED && g_drag_moved < turn_start\(\)\) \{[\s\S]*?status_menu::open\(status_menu::Tab::Status\);/);
// The pile follows the finger over as many rows as it goes and rests on the nearest.
assert.match(stack, /g_drag_front0 = g_live == pile \? roundf\(g_front\) : 0;/);
// A row of the finger's way is the way the leaving card goes: the card stays under the finger.
assert.ok(stack.includes('g_front = g_drag_front0 + head_stack_math::dragged_rows(g_drag_from_y - now.y, turn_start(), leave_y());'));
assert.ok(stack.includes('const int y = d < 0 ? static_cast<int>(lroundf(d * leave_y()))'));
assert.ok(stack.includes('const float to = head_stack_math::rest_dragged(g_drag_front0, g_front);'), 'no flick runs on');
// b776 on the V2: turning the pile downwards armed the top edge's swipe (Settings), which reset the
// input; no release came, the pile stayed half turned with its press pill. No edge swipe starts on a
// pile, a taken touch lets it rest, and a turning pile shows no press.
{
  const manager = read('src/ui/ui_manager.cpp');
  assert.ok(manager.includes('if (over_status || head_stack::contains(pressed_object)) edge = swipe_gestures::kEdgeOff;'));
  assert.match(bar, /void cancel_press\(\) \{\n  if \(g_press_dots\) release_press\(g_press_dots\);\n  head_stack::cancel_touch\(\);\n\}/);
  assert.match(stack, /void cancel_touch\(\) \{\n  if \(!g_dragging\) return;[\s\S]*?let_go\(g_live\);\n\}/);
  assert.match(stack, /if \(g_count < 2 \|\| g_drag_moved < turn_start\(\)\) return;\n[\s\S]{0,200}show_press\(pile, false\);\n    if \(g_live != pile\) \{/);
  assert.ok(stack.includes('if (!pile || g_live != pile) return;'));
}
// The front row's text runs at the Media title's pace; the disc is concentric with the row's corner.
assert.ok(stack.includes('ui_text_scroll::apply_paced(name_label, item.timer ? title : message.text, font, text_w > 1 ? text_w : 1);'));
{
  const scroll = read('src/ui/shared/text_scroll.h');
  // One pace for every length: the run's time comes from the overhang, not from LVGL's capped speed form.
  assert.ok(scroll.includes('constexpr int32_t kPacePxPerSecond = 12;'));
  assert.ok(scroll.includes('const uint32_t run_ms = over > 0 ? static_cast<uint32_t>(over) * 1000U / kPacePxPerSecond : 1000U;'));
}
assert.ok(stack.includes('lv_obj_set_style_radius(disc, tile_radius::inset(ui_surface_style::radius(tile_radius::kMinimum), kInset), 0);'));
// The row is the tiles' corner and shows a finger in its pressed control's color.
// The front card under a finger is a pressed tile: card and circle in the tiles' pressed color; no pill around the pile.
assert.ok(stack.includes('const uint32_t color = on ? tone_color::pressed_card(pile->color[slot]) : pile->color[slot];'));
assert.ok(stack.includes('const uint32_t disc = on ? tone_color::pressed_card(pile->disc_color[slot]) : pile->disc_color[slot];'));
assert.ok(!stack.includes('pile->press'));
assert.ok(stack.includes('lv_obj_set_style_radius(row, ui_surface_style::radius(tile_radius::kMinimum), 0);'));
// A pile deleted under a turn takes the turn with it.
assert.match(stack, /if \(code == LV_EVENT_DELETE\) \{\s*if \(pile == g_live\) \{\s*stop_glide\(\);\s*g_live = nullptr;/);
// The heads are never built again under a finger.
assert.match(stack, /if \(!g_dragging\) \{\s*collect\(\);\s*if \(!g_signature_set \|\| signature\(\) != g_signature\) \{\s*tiles_rebuild_heads\(false\);/);
// Back to the front 5 s after the last touch; the icon shakes every 6 s
// while a message is unseen.
// How often the icon shakes comes from the Notifications page.
assert.match(stack, /const uint32_t shake_every = message_settings::shakeEveryMs\(\);/);
// A message that just came: to the front and a shake at once, not only after the interval.
assert.match(stack, /const bool came = unseen > g_unseen;\n  g_unseen = unseen;\n  if \(came && configManager\.getConfig\(\)\.head_messages\) \{\n    if \(g_live\) \{\n      stop_glide\(\);\n      come_to_rest\(\);\n    \}\n    if \(shake_every\) \{\n      g_shake_ms = now;\n      shake\(\);/);
assert.match(stack, /if \(shake_every && unseen && configManager\.getConfig\(\)\.head_messages\)/);
assert.ok(stack.includes('constexpr uint32_t kReturnAfterMs = 15000;'));
assert.ok(stack.includes('glide(home, kReturnRowMs + static_cast<uint32_t>(way * kReturnRowMs), true);'));
// The front row shows a finger.
assert.ok(stack.includes('show_press(pile, true);') && stack.includes('show_press(pile, false);'));

// --- The head ---------------------------------------------------------------
assert.match(bar, /const int pile_right = dots \? dots_left - popup_layout::scale\(24\)\s*: config\.head_clock \? time_left - popup_layout::scale\(16\) : time_end;/);
assert.match(bar, /const int size = popup_layout::scale\(12\);\s*const int gap = popup_layout::scale\(10\);/);
// The microphone is open while a session records and while the wake word listens.
assert.match(read('src/audio/speaker.cpp'), /bool micListening\(\) \{[\s\S]*?PublicState::Listening\)\) return true;[\s\S]*?return g_mic_enabled\.load\(\) && g_mic_ready\.load\(\) && activeWakeWords\(\) != 0;\n#else\n  return false;\n#endif\n\}/);

// --- Web Admin: the head bar tab ---------------------------------------------
const html = read('src/web/server/render/web_admin_html.cpp');
assert.match(html, /head_toggle\("head-bar-messages", "saveHeadSwitch\('messages', this\.checked\)", display\.head_messages,\s*tr\.head_bar_messages\);/);
assert.match(html, /if \(voice_timers::supported\(\)\) \{\s*head_toggle\("head-bar-timers", "saveHeadSwitch\('timers', this\.checked\)", display\.head_timers,/);
assert.match(html, /if \(speaker::micCapability\(\)\) \{\s*head_toggle\("head-bar-mic-dot", "saveHeadSwitch\('mic-dot', this\.checked\)", display\.head_mic_dot,/);
const config = read('src/core/config/config_manager.cpp');
for (const key of ['head_messages', 'head_timers', 'head_mic_dot']) {
  assert.match(config, new RegExp(`config\\.${key} = prefs\\.getBool\\("${key}", true\\);`), key);
  assert.match(config, new RegExp(`prefs\\.putBool\\("${key}", normalized\\.${key}\\);`), key);
  assert.match(config, new RegExp(`a\\.${key} == b\\.${key} &&`), key);
  assert.ok(key.length <= 15, 'an NVS key has at most 15 characters');
}
// Texts in every language.
const tables = read('src/core/i18n/i18n.cpp');
for (const words of [['Meldungen', 'Timer', 'Mikrofon-Punkt'], ['Messages', 'Timers', 'Microphone dot'],
                     ['Messaggi', 'Timer', 'Punto del microfono'], ['Сообщения', 'Таймеры', 'Точка микрофона']]) {
  assert.ok(tables.includes(words.map((word) => `"${word}"`).join(',\n    ')), words.join(' / '));
}

// --- The turn on the host -----------------------------------------------------
function findCompiler() {
  for (const candidate of [process.env.CXX, 'clang++', 'g++', 'c++'].filter(Boolean)) {
    const check = spawnSync(candidate, ['--version'], {encoding: 'utf8'});
    if (check.status === 0) return candidate;
  }
  return null;
}
const compiler = findCompiler();
if (!compiler) {
  console.log('SKIP: the pile\'s turn needs a host C++ compiler');
  process.exit(0);
}
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'hometiles-head-stack-'));
const cpp = path.join(dir, 'turn.cpp');
const exe = path.join(dir, process.platform === 'win32' ? 'turn.exe' : 'turn');
fs.writeFileSync(cpp, `
#include <cassert>
#include <cmath>
#include "src/ui/status/head_stack_math.h"
using namespace head_stack_math;
static bool near(float a, float b) { return fabsf(a - b) < 0.001f; }
int main() {
  // One row never turns.
  assert(near(behind(0, 0.7f, 1), 0));
  // At rest: the first in front, the next two behind, the fourth hidden.
  assert(near(behind(0, 0, 4), 0) && near(behind(1, 0, 4), 1) && near(behind(2, 0, 4), 2) && near(behind(3, 0, 4), 3));
  assert(!hidden(behind(2, 0, 4)) && hidden(behind(3, 0, 4)));
  // Half a row on: the front leaves upwards, the others come nearer.
  assert(near(behind(0, 0.5f, 3), -0.5f) && near(behind(1, 0.5f, 3), 0.5f) && near(behind(2, 0.5f, 3), 1.5f));
  // A whole row on: the second is the front, the first is the last.
  assert(near(behind(1, 1, 3), 0) && near(behind(2, 1, 3), 1) && near(behind(0, 1, 3), 2));
  // Turned back past the front it wraps the same way.
  assert(near(behind(2, -1, 3), 0) && near(behind(0, -1, 3), 1));
  assert(near(behind(0, 3, 3), 0) && near(behind(0, -6, 3), 0));
  // Steps and fading.
  assert(near(step(-0.5f), 0) && near(step(1.5f), 1.5f) && near(step(2.6f), 2));
  assert(near(content_shown(0), 1) && near(content_shown(-0.3f), 1) && near(content_shown(0.5f), 0.2f) &&
         near(content_shown(1), 0));
  // One touch: a row at most either way.
  assert(near(one_row(2, 2.4f), 2.4f) && near(one_row(2, 5), 3) && near(one_row(2, -4), 1) && near(one_row(0, -0.5f), -0.5f));
  // A quarter of a row is a turn, less falls back; whole rows the finger carried stay.
  assert(near(rest_dragged(2, 2.2f), 2) && near(rest_dragged(2, 2.3f), 3) && near(rest_dragged(2, 1.7f), 1) && near(rest_dragged(2, 1.8f), 2));
  assert(near(rest_dragged(0, 2.1f), 2) && near(rest_dragged(0, 2.3f), 3) && near(rest_dragged(0, -1.1f), -1) && near(rest_dragged(0, -1.4f), -2));
  // The way up to the slop does not count.
  assert(near(dragged_rows(10, 12, 68), 0) && near(dragged_rows(80, 12, 68), 1) && near(dragged_rows(-148, 12, 68), -2));
  // The front's index and the way home.
  assert(front_index(0, 3) == 0 && front_index(4.2f, 3) == 1 && front_index(-1, 3) == 2 && front_index(2, 0) == 0);
  assert(near(home(4, 3), 3) && near(home(-1, 3), 0) && near(home(5, 3), 6) && near(home(1, 2), 2));
  return 0;
}
`);
try {
  const build = spawnSync(compiler, ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-I', root, cpp, '-o', exe],
                          {encoding: 'utf8'});
  assert.equal(build.status, 0, build.stderr);
  const run = spawnSync(exe, [], {encoding: 'utf8'});
  assert.equal(run.status, 0, run.stderr || run.stdout);
} finally {
  fs.rmSync(dir, {recursive: true, force: true});
}
console.log('head pile: items, rows at rest, touch, dots, switches and the turn on the host');

// A released pile turns calmly (user 2026-12-09: 140-230 ms was too fast):
// 240 ms plus up to 260 ms for a whole row.
assert.match(stack,
  /glide\(to, 240 \+ static_cast<uint32_t>\(way > 1 \? 260 : way \* 260\), false\);/);

// One width rule on every panel (user 2026-12-10, 4B b785: a fixed 360 px
// pile left the page's name 81 px and "Sonstiges" fell to the smallest font).
{
  const body = stack.slice(stack.indexOf('int width(int room) {'), stack.indexOf('int build('));
  assert.ok(!body.includes('DEVICE_LAYOUT'), 'the pile width has no panel branch');
  assert.ok(body.includes('return fits > s(360) ? s(360) : (fits < s(150) ? s(150) : fits);'));
}
