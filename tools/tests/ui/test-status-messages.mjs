// Home Assistant's messages on the status card (user 2026-12-07, mockup
// build/design-mockups/notifications/interactive.html): the Bridge contract
// (panel_message_contract.h, compiled on the host), the wiring of its topics,
// the encrypted channel and the capability, the pile in the head, the rows
// in the card, and the ages in every language.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n?/g, '\n');

// --- Wiring (no compiler needed) -------------------------------------------
const topics = read('src/network/mqtt/mqtt_topics.cpp');
assert.match(topics, /\{TopicKey::MESSAGES_CMND, TopicDomain::Command, "messages"\}/);
assert.match(topics, /\{TopicKey::MESSAGES_STAT, TopicDomain::State, "messages"\}/);
const handlers = read('src/network/mqtt/mqtt_handlers.cpp');
assert.match(handlers, /if \(panel_messages::handleMqttMessage\(topic, payload, length\)\) return;/);
assert.match(handlers, /if \(const char\* messages_topic = panel_messages::commandTopic\(\)\) \{\n\s+if \(networkManager\.mqttEnqueueSubscribe\(messages_topic\)\) \+\+queued;/);
// A retained list never replays; a paired panel takes it only sealed.
assert.match(read('src/network/network_manager.cpp'),
             /speaker::isAssistCommandTopic\(topic\) \|\| panel_messages::isCommandTopic\(topic\)\)\) \{/);
const channel = read('src/network/secure/command_channel.cpp');
assert.match(channel, /strcmp\(header\.name, panel_message::kSealedDataName\) == 0\) \{\n\s+panel_messages::handleCommandPayload\(body, length\);/);
assert.match(channel, /speaker::isAssistCommandTopic\(topic\) \|\|\n\s+panel_messages::isCommandTopic\(topic\);/);
// Every panel announces the capability; the Bridge creates its notify entity.
assert.match(read('src/network/bridge/ha_bridge_config.cpp'), /json \+= ",\\"messages\\":true";/);
assert.match(read('HomeTiles.ino'), /timer_ui::service\(\);\n\s+assist_card::service\(\);\n\s+head_stack::service\(\);/);

// The list: bounded, validated, replaced as a whole, ages counted on.
const store = read('src/ui/status/panel_messages.cpp');
assert.match(store, /length > panel_message::kMaxPayloadBytes/);
assert.match(store, /if \(s->count >= panel_message::kMaxMessages\) break;/);
assert.match(store, /if \(!panel_message::validId\(id\) \|\| !text \|\| !\*text\) return false;/);
assert.match(store, /message\.age_s \+ \(millis\(\) - s->received_ms\) \/ 1000u/);
// A dismissed message goes at once and Home Assistant hears it.
assert.match(store, /--g_state->count;\n\s+\+\+g_generation;/);
assert.match(store, /networkManager\.mqttEnqueuePublish\(topic, request, false\);/);
assert.match(store, /mqttTopics\.topic\(TopicKey::MESSAGES_STAT\)/);

// The head: every message is a pill of the pile (head_stack.h) until it is
// dismissed (user 2026-12-09: one look at the status card emptied the head) with
// the red count at its corner; the Web Admin's head bar tab switches it.
const bar = read('src/ui/tabs/tiles/home_bar.cpp');
assert.match(bar, /head_stack::build\(bar, pile_right, nav\.right \+ g\.close \/ 3, g\.center_y, head_base\(\)\);/);
const ui = read('src/ui/status/head_stack.cpp');
assert.match(read('src/ui/status/head_stack.h'), /constexpr uint32_t kBadgeRed = 0xE53935;/);
assert.ok(ui.includes('g_count = status_order::collect(items, static_cast<uint8_t>(kMaxItems), config.head_messages,'));
assert.doesNotMatch(ui, /panel_messages::seen\(/, 'a seen message stays in the head');
assert.match(ui, /if \(shake_every && unseen && configManager\.getConfig\(\)\.head_messages\)/, 'seen only ends the shake');
assert.match(ui, /if \(!bar \|\| !g_count\) return right;/, 'no pile without anything to show');
assert.match(ui, /lv_obj_set_style_bg_color\(badge, lv_color_hex\(kBadgeRed\), 0\);/);
// A message is seen once the card that listed it closes, and stays seen when
// the Bridge sends the list again.
assert.match(store, /if \(strcmp\(seen_ids\[k\], s->list\[s->count\]\.id\) == 0\) s->seen\[s->count\] = true;/);
assert.match(store, /void markAllSeen\(\) \{\n  if \(!unseenCount\(\)\) return;\n  for \(uint8_t i = 0; i < g_state->count; \+\+i\) g_state->seen\[i\] = true;\n  \+\+g_generation;\n\}/);

// The card: the messages are rows under the timers with an X, and a changed
// list builds it again with no finger down.
const card = read('src/ui/status/status_menu.cpp');
// A filled message (user 2026-12-09: "ich möchte gerne eine fill option auch
// haben"): its pill in the head and its row in the card take the card "From
// icon" gives its color, like a timer's; never without a color.
assert.match(store, /out->fill = out->has_color && entry\["fill"\]\.is<bool>\(\) && entry\["fill"\]\.as<bool>\(\);/);
assert.ok(ui.includes('pile->color[slot] = filled ? settings_style::from_icon_card(card, accent) : c.group;'));
assert.ok(card.includes("const bool filled = message.fill && message.has_color;"));
assert.match(card, /press_area\(box, button, button, filled \? tone\.control : c\.button, on_message_dismiss,/);
assert.match(card, /if \(!is_open\(\)\) return;\s*const bool listed = g_state\.tab == Tab::Status;[\s\S]*?if \(listed\) set_kept_shown\(false\);\s*else teardown\(\);[\s\S]*?if \(listed\) head_stack::card_closed\(\);/);
// The Status tab stays built while closed (user 2026-12-09: the card opened
// slowly): an opening shows the kept card when it still fits, else builds;
// a stale one is built again hidden, never under or right after a touch.
assert.match(card, /bool is_open\(\) \{ return g_state\.catcher != nullptr && g_state\.shown; \}/);
assert.match(card, /const bool kept = !was_open && tab == Tab::Status && kept_fresh\(\);\s*if \(kept\) \{\s*set_kept_shown\(true\);[\s\S]*?refresh\(\);\s*\} else \{\s*build\(tab\);/);
assert.match(card, /g_state\.generation == voice_timers::generation\(\) &&\s*g_state\.message_generation == panel_messages::generation\(\) && g_state\.live == live_rows\(\) &&\s*g_state\.hours == hours && g_state\.kept_card == card_color\(\) &&\s*g_state\.kept_text == ui_theme::text\(\) && g_state\.kept_strings == &tr\(\) &&/);
assert.match(card, /if \(g_state\.shown \|\| finger_down\(\) \|\| lv_display_get_inactive_time\(nullptr\) < kKeepQuietMs\) return;\s*if \(!kept_fresh\(\)\) build\(Tab::Status, true\);/);
// Shown and hidden without a whole-screen redraw under the catcher.
assert.match(card, /if \(display\) lv_display_enable_invalidation\(display, false\);\s*if \(shown\) \{\s*lv_obj_remove_flag\(g_state\.catcher, LV_OBJ_FLAG_HIDDEN\);/);
assert.ok(card.includes('if (panel_messages::at(items[i].index, &message)) message_row(list, list_w, message);'));
// The newest first, a test message at its age's place (user 2026-12-09: it always stood first).
const order = read('src/ui/status/status_order.h');
assert.ok(order.includes('while (at > 0 && age[at - 1] > age_s) {'));
assert.ok(read('src/ui/status/panel_messages.cpp').includes('while (at < keep && ageNow(s, s->list[at]) < age) ++at;'));
// A dismissed row goes at once and the list keeps its scroll position.
assert.ok(card.includes('lv_async_call(on_list_changed, nullptr);'));
assert.ok(card.includes('if (scrolled > 0 && reach > 0) lv_obj_scroll_to_y(list, scrolled < reach ? scrolled : reach, LV_ANIM_OFF);'));
// A row is the head's pill: the tile's card and corner, pressed like the head bar's press pill.
assert.ok(card.includes('settings_style::Colors pill_colors() { return settings_style::colors(tileDefaultBgColor()); }'));
// A row does nothing under a finger and shows no press.
assert.ok(!card.includes('press_tint') && !/void pill_surface[\s\S]*?LV_STATE_PRESSED[\s\S]*?\n\}/.test(card.slice(card.indexOf('void pill_surface'), card.indexOf('void pill_surface') + 600)));
// A message without Fill takes the status card's group color, lighter than the card.
assert.ok(card.includes('pill_surface(box, filled ? settings_style::from_icon_card(c.card, message.color) : c.group);'));
assert.match(card, /lifted than the card|lighter than the card/);
assert.ok(card.includes('lv_obj_set_style_radius(dismiss, pill_inner_radius(inset), 0);'));
assert.ok(card.includes('ui_text_scroll::apply_paced(text, message.text, font, text_w > 1 ? text_w : 1);'));
// The empty text sits in the list's place, which is known before the layout runs.
assert.ok(card.includes('lv_obj_set_pos(empty, g_state.list_x, g_state.list_y + s(70));'));
assert.ok(card.includes('lv_obj_set_style_radius(box, ui_surface_style::radius(tile_radius::kMinimum), 0);'));
assert.ok(card.includes('if (!g_state.row_count && !g_state.message_count) {'), 'the empty text only without rows');
assert.match(card, /panel_messages::dismiss\(g_state\.messages\[index\]\.id\);/);
assert.ok(card.includes('if (panel_messages::generation() != g_state.message_generation) {'));
// The rows of the list are as tall as the head's pill on every screen (user
// 2026-12-16: the fixed 68 only matched the 1280x800 panels).
assert.equal((card.match(/const int height = head_stack::row_px\(\);/g) || []).length, 2, 'the timer and the message row');
assert.doesNotMatch(card, /const int height = s\(68\);/);
// An unknown icon falls back to the bell.
assert.match(card, /getMdiChar\(message\.icon\)\.length\(\) \? message\.icon : "bell"/);

// Texts: the ages come from Strings in all nine languages, each with its
// number once.
for (const field of ['message_age_now', 'message_age_minutes', 'message_age_hours', 'message_age_days']) {
  assert.match(card, new RegExp(`tr\\(\\)\\.${field}`), field);
}
const header = read('src/core/i18n/i18n.h');
const fields = [...header.slice(header.indexOf('struct Strings {'), header.indexOf('const char* code;'))
  .matchAll(/const char\* (\w+);/g)].map((m) => m[1]);
assert.deepEqual(fields.slice(89), ['message_age_now', 'message_age_minutes', 'message_age_hours', 'message_age_days']);
const tables = [...read('src/core/i18n/i18n.cpp').matchAll(/static const Strings kStrings(\w+) = \{\n((?:\s+".*",\n){93})/g)];
assert.equal(tables.length, 9, 'all nine languages');
const ages = {};
for (const [, lang, block] of tables) {
  const values = [...block.matchAll(/^\s+"(.*)",$/gm)].map((m) => m[1]);
  const [now, minutes, hours, days] = values.slice(89);
  assert.ok(now && !now.includes('%'), `${lang}: now`);
  for (const text of [minutes, hours, days]) {
    assert.equal((text.match(/%d/g) || []).length, 1, `${lang}: "${text}" has its number once`);
    assert.equal((text.match(/%/g) || []).length, 1, `${lang}: "${text}" has no other placeholder`);
  }
  assert.equal(new Set([now, minutes, hours, days]).size, 4, `${lang}: four different texts`);
  ages[lang] = [now, minutes, hours, days];
}
assert.deepEqual(ages.De, ['gerade eben', 'vor %d min', 'vor %d h', 'vor %d Tg.']);
assert.deepEqual(ages.En, ['just now', '%d min ago', '%d h ago', '%d d ago']);

// --- The contract on the host ----------------------------------------------
function findCompiler() {
  for (const candidate of [process.env.CXX, 'clang++', 'g++', 'c++'].filter(Boolean)) {
    const check = spawnSync(candidate, ['--version'], {encoding: 'utf8'});
    if (check.status === 0) return candidate;
  }
  return null;
}
const compiler = findCompiler();
if (!compiler) {
  console.log('SKIP: the message contract program needs a host C++ compiler');
  process.exit(0);
}
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'hometiles-messages-'));
const cpp = path.join(dir, 'contract.cpp');
const exe = path.join(dir, process.platform === 'win32' ? 'contract.exe' : 'contract');
const cString = (text) => JSON.stringify(text);
fs.writeFileSync(cpp, `
#include <cassert>
#include <cstdio>
#include <cstring>
#include "src/ui/status/panel_message_contract.h"
using namespace panel_message;
int main() {
  assert(validId("wash") && validId("a-B_9") && !validId("") && !validId(nullptr) && !validId("a b"));
  char id[kMaxIdChars + 2];
  memset(id, 'x', sizeof(id));
  id[kMaxIdChars] = 0;
  assert(validId(id));
  id[kMaxIdChars] = 'x';
  id[kMaxIdChars + 1] = 0;
  assert(!validId(id));
  assert(validIcon("washing-machine") && !validIcon("mdi:bell") && !validIcon("Bell") && !validIcon(""));
  uint32_t color = 0;
  assert(parseColor("4DA3FF", &color) && color == 0x4DA3FF);
  assert(parseColor("ff9a3d", &color) && color == 0xFF9A3D);
  assert(!parseColor("#4DA3FF", &color) && !parseColor("fff", &color) && !parseColor("zzzzzz", &color) &&
         !parseColor(nullptr, &color));
  // A cut never splits a UTF-8 character.
  char small[6];
  copyText(small, sizeof(small), "ab\\xC3\\xA4\\xC3\\xA4\\xC3\\xA4");
  assert(strcmp(small, "ab\\xC3\\xA4") == 0);
  copyText(small, sizeof(small), nullptr);
  assert(small[0] == 0);
  char request[kRequestBytes];
  assert(buildDismissRequest("wash", request, sizeof(request)) == strlen(request));
  assert(strcmp(request, "{\\"v\\":1,\\"op\\":\\"dismiss\\",\\"id\\":\\"wash\\"}") == 0);
  assert(buildDismissRequest("a b", request, sizeof(request)) == 0);
  assert(buildDismissRequest(id, request, 8) == 0);
  assert(ageOf(0).unit == AgeUnit::Now && ageOf(59).unit == AgeUnit::Now);
  assert(ageOf(60).unit == AgeUnit::Minutes && ageOf(60).value == 1 && ageOf(3599).value == 59);
  assert(ageOf(3600).unit == AgeUnit::Hours && ageOf(86399).value == 23);
  assert(ageOf(86400).unit == AgeUnit::Days && ageOf(3 * 86400 + 5).value == 3);
  // The row's second line in every language.
  struct Lang { const char* name; const char* now; const char* minutes; const char* hours; const char* days; };
  const Lang langs[] = {
${Object.entries(ages).map(([lang, t]) => `    {${cString(lang)}, ${t.map(cString).join(', ')}},`).join('\n')}
  };
  for (const Lang& lang : langs) {
    char out[48];
    formatAge(20, lang.now, lang.minutes, lang.hours, lang.days, out, sizeof(out));
    assert(strcmp(out, lang.now) == 0);
    formatAge(12 * 60, lang.now, lang.minutes, lang.hours, lang.days, out, sizeof(out));
    assert(strstr(out, "12") && !strchr(out, '%'));
    formatAge(5 * 3600, lang.now, lang.minutes, lang.hours, lang.days, out, sizeof(out));
    assert(strstr(out, "5") && !strchr(out, '%'));
    formatAge(9 * 86400, lang.now, lang.minutes, lang.hours, lang.days, out, sizeof(out));
    assert(strstr(out, "9") && !strchr(out, '%'));
    printf("%s: %s\\n", lang.name, out);
  }
  char de[48];
  formatAge(180, "gerade eben", "vor %d min", "vor %d h", "vor %d Tg.", de, sizeof(de));
  assert(strcmp(de, "vor 3 min") == 0);
  return 0;
}
`);
try {
  const build = spawnSync(compiler, ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-I', root, cpp, '-o', exe],
                          {encoding: 'utf8'});
  assert.equal(build.status, 0, build.stderr);
  const run = spawnSync(exe, [], {encoding: 'utf8'});
  assert.equal(run.status, 0, run.stderr || run.stdout);
  assert.equal(run.stdout.trim().split('\n').length, 9);
} finally {
  fs.rmSync(dir, {recursive: true, force: true});
}
console.log('status messages: contract, wiring, head pile, card rows and ages in nine languages');
