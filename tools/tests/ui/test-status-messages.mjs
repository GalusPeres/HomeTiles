// Home Assistant's messages on the status card (user 2026-12-07, mockup
// build/design-mockups/notifications/interactive.html): the Bridge contract
// (panel_message_contract.h, compiled on the host), the wiring of its topics,
// the encrypted channel and the capability, the bell in the head, the rows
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
assert.match(read('HomeTiles.ino'), /timer_ui::service\(\);\n\s+message_ui::service\(\);/);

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

// The head: the bell with the red count before the time, the timer pill
// before the bell, the title makes room; the status area starts there.
const bar = read('src/ui/tabs/tiles/home_bar.cpp');
assert.match(bar, /const int bell_left = message_ui::add_head_bell\(bar, bell_right, g\.center_y, g\.disc\);/);
assert.match(bar, /const int pill_right = bell \? bell_left - g\.disc \/ 18 : bell_right;/);
assert.match(bar, /pill \? pill_left : bell \? bell_left : config\.head_clock \? time_left : time_left \+ g\.time_w;/);
assert.match(bar, /if \(\(pill \|\| bell\) && status_left - g\.disc \/ 5 < title_end\) title_end = status_left - g\.disc \/ 5;/);
const ui = read('src/ui/status/message_ui.cpp');
assert.match(read('src/ui/status/message_ui.h'), /constexpr uint32_t kBadgeRed = 0xE53935;/);
assert.match(ui, /if \(!parent \|\| count == 0\) return right;/, 'no bell without messages');
assert.match(ui, /lv_obj_set_style_bg_color\(badge, lv_color_hex\(kBadgeRed\), 0\);/);
// A changed count builds the heads again; a new message shows its banner
// only over a tile grid, and a tap on it opens the card.
assert.match(ui, /\} else if \(panel_messages::count\(\) != g_built_count\) \{\n\s+tiles_rebuild_heads\(false\);/);
assert.match(ui, /if \(panel_messages::takeNew\(&fresh\)\) show_banner\(fresh\);/);
assert.match(ui, /!popup_shell_active\(\) &&\n\s+!image_screensaver_covers_ui\(\) && !powerManager\.isInSleep\(\) && !status_menu::is_open\(\);/);
assert.match(ui, /void on_banner\(lv_event_t\*\) \{\n  hide_banner\(\);\n  status_menu::open\(status_menu::Tab::Status\);\n\}/);
assert.match(ui, /constexpr uint32_t kBannerMs = 5000;/);
assert.doesNotMatch(ui, /lv_anim_/);

// The card: the bell stays in its head, the messages are rows under the
// timer with an X, and a changed list builds it again with no finger down.
const card = read('src/ui/status/status_menu.cpp');
assert.match(card, /const int bell_left = message_ui::add_head_bell\(card, right, mid, head\.disc, false\);/);
// Only a head's own bell says what the heads show: a count that changes
// while the card is open still builds the heads again (b694: it did not).
assert.match(ui, /int add_head_bell\(lv_obj_t\* parent, int right, int center_y, int disc, bool head\) \{\n  const uint8_t count = panel_messages::count\(\);\n  if \(head\) g_built_count = count;/);
assert.match(card, /timer_row\(list, list_w, timer, left, true\);\n\s+\}\n\s+for \(uint8_t i = 0; i < panel_messages::count\(\); \+\+i\) \{\n\s+panel_message::Message message;\n\s+if \(panel_messages::at\(i, &message\)\) message_row\(list, list_w, message\);/);
assert.match(card, /if \(!g_state\.row_count && !g_state\.message_count\) \{/, 'the empty text only without rows');
assert.match(card, /panel_messages::dismiss\(g_state\.messages\[index\]\.id\);/);
assert.match(card, /if \(panel_messages::generation\(\) != g_state\.message_generation\) \{\n\s+if \(!finger_down\(\)\) build\(g_state\.tab\);/);
assert.match(card, /message_ui::hide_banner\(\);\n\s+build\(tab\);/);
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
assert.deepEqual(fields.slice(21), ['message_age_now', 'message_age_minutes', 'message_age_hours', 'message_age_days']);
const tables = [...read('src/core/i18n/i18n.cpp').matchAll(/static const Strings kStrings(\w+) = \{\n((?:\s+".*",\n){25})/g)];
assert.equal(tables.length, 9, 'all nine languages');
const ages = {};
for (const [, lang, block] of tables) {
  const values = [...block.matchAll(/^\s+"(.*)",$/gm)].map((m) => m[1]);
  const [now, minutes, hours, days] = values.slice(21);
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
console.log('status messages: contract, wiring, head bell, card rows and ages in nine languages');
