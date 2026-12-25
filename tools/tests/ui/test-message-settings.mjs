// The Web Admin page "Notifications" (user 2026-12-08, mockup
// build/design-mockups/notifications/webadmin-notifications.html): the
// panel's sources, its own rules, sound and attention. The requests to the
// Bridge on the host (panel_message_contract.h), the stored settings, the
// page, its API, its script and its texts in every language.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n?/g, '\n');

// --- The settings on the panel ------------------------------------------------
const settings = read('src/ui/status/message_settings.cpp');
// One small file, kept in PSRAM, written through a temporary file.
assert.match(settings, /constexpr const char\* kFile = "\/_notifications\.json";/);
assert.match(settings, /heap_caps_malloc\(sizeof\(Settings\), MALLOC_CAP_SPIRAM \| MALLOC_CAP_8BIT\)/);
assert.match(settings, /if \(fs\.exists\(kFile\)\) fs\.remove\(kFile\);\n\s+ok = fs\.rename\(tmp, kFile\);/);
// Nothing is stored unless every value is valid, and a failed write keeps
// the old settings.
assert.match(settings, /const bool valid = read_settings\(doc\.as<JsonObjectConst>\(\), \*s, next, error\);\n\s+if \(valid\) \{[\s\S]*?swap_settings\(s, next\);\n\s+if \(!store\(\)\) \{\n\s+swap_settings\(s, next\);/);
assert.match(settings, /return panel_message::validRule\(\*out\);/);
// The Bridge gets the sources on every connect and after every change, one
// request per round; rules switched off stay stored but are not sent.
assert.match(settings, /if \(connected && !g_connected\) \{\n\s+g_sync = 0;/);
assert.match(settings, /\/\/ The Bridge gets the new sources at once\.\n\s+g_sync = 0;/);
assert.match(settings, /const uint8_t rules = s->rules_on \? s->rule_count : 0;/);
assert.match(settings, /if \(length && !networkManager\.mqttEnqueuePublish\(topic, request, false\)\) return;/);
// A new message: its sound once, unless it is quiet, the sound is off, a
// chime already plays or the quiet time runs; asleep it may wake the display.
assert.match(settings, /if \(!panel_messages::takeNew\(&message\)\) return false;/);
// On the Audio page's speakers (audio_out.h), also without a speaker of the
// panel's own (user 2026-12-12).
assert.match(settings, /if \(!s\.sound \|\| !audio_out::anyOutput\(\) \|\| speaker::chimePlaying\(\)\) return;\n\s+if \(panel_message::inQuietTime\(s\.quiet_from, s\.quiet_to, minute_of_day\(\)\)\) return;/);
assert.match(settings, /if \(!message\.quiet\) chime\(s, rule \? rule->chime : panel_message::kRuleChimeDefault\);/);
// A rule's own sound, else the one of all messages.
assert.match(settings, /const uint8_t id = own >= 0 && own < timer_chime::kTimerChimeCount \? static_cast<uint8_t>\(own\) : s\.chime;\n(?:\s*\/\/[^\n]*\n)*\s+audio_out::playChime\(id, 1, 1\.0f\);/);
// What a rule does when it comes true (user 2026-12-10): the Bridge's
// message "rule_<n>" is the signal; the panel opens the rule's view, which
// always wakes the display, and shows the message's pill over a popup unless
// the rule has no message or opens a camera's full screen.
assert.match(settings, /const int index = panel_message::ruleIndex\(message\.id\);\n\s+if \(index >= 0 && index < s\.rule_count\) rule = &s\.rules\[index\];/);
assert.match(settings, /const bool opens = rule && rule->open\[0\] && viewNavigationOpenTarget\(rule->open, rule->close_s\);/);
assert.match(settings, /\n {2}\*wake = s\.wake \|\| opens;/);
assert.match(settings, /if \(\(!rule \|\| rule->message\) && !full\) message_banner::show\(message\);/);
// Rules stored before b787 keep their message and open nothing.
assert.match(settings, /out->message = true;\n\s+if \(!read_bool\(object, "message", &out->message\)\) return false;\n\s+long chime = panel_message::kRuleChimeDefault;/);
for (const key of ['message', 'chime', 'open', 'close']) {
  assert.ok(settings.includes(`out += ",\\"${key}\\":";`), `a rule's ${key} is stored`);
}
// A rule without a message keeps none in the list, but still fires.
{
  const messages = read('src/ui/status/panel_messages.cpp');
  assert.match(messages, /if \(hiddenRuleMessage\(s->list\[s->count\]\)\) \{\n\s+if \(fresh && strcmp\(s->list\[s->count\]\.id, fresh\) == 0\) \{\n\s+s->fresh = s->list\[s->count\];\n\s+s->has_fresh = true;\n\s+\}\n\s+continue;/);
  assert.match(messages, /return index >= 0 && index < settings\.rule_count && !settings\.rules\[index\]\.message;/);
}
// The opened view goes again after its time without a touch, and the folder
// before it comes back; a view command of the Bridge ends that.
{
  const navigation = read('src/ui/navigation/view_navigation.cpp');
  assert.match(navigation, /const uint32_t untouched_ms = lv_display_get_inactive_time\(nullptr\);\n\s+if \(\(open_ms < untouched_ms \? open_ms : untouched_ms\) < auto_close\.after_ms\) return;/);
  assert.match(navigation, /if \(auto_close\.tile && popupShown\(\) && popup_source == auto_close\.tile\) viewNavigationClosePopups\(\);/);
  assert.match(navigation, /uiManager\.switchToFolder\(auto_close\.back_folder\);/);
  assert.match(navigation, /cancelPending\(\);\n\s+auto_close\.active = false;\n\s+viewNavigationClosePopups\(\);/);
  assert.match(navigation, /if \(!target \|\| !\*target \|\| !catalog_complete \|\| !networkManager\.isMqttConnected\(\)\) return false;/);
}
// The card in the middle (user 2026-12-16, mockup notify-center): a new
// message comes as the Assist card over the dimmed page, stands for the Web
// Admin's time, fades and stays in the pile. It replaced the pill that only
// showed over a popup.
{
  const banner = read('src/ui/status/message_banner.cpp');
  // Over everything, popups too, dimmed like the timer's alert.
  assert.match(banner, /lv_obj_t\* dim = plain\(lv_layer_top\(\)\);/);
  assert.match(banner, /constexpr lv_opa_t kBackdropOpa = LV_OPA_60;/);
  assert.doesNotMatch(banner, /viewNavigationPopupOpen|head_stack::message_row|count_badge/, 'the pill is gone');
  // The Assist card's size, growing with a longer text.
  assert.match(banner, /int card_w = screen_w > screen_h \? popup_layout::scale\(624\) : screen_w \* 5 \/ 6;/);
  assert.match(banner, /const int body_h = LV_MAX\(popup_layout::scale\(146\), text_h \+ 2 \* popup_layout::scale\(24\)\);/);
  assert.match(banner, /lv_label_set_long_mode\(text, LV_LABEL_LONG_WRAP\);/);
  // The title from Strings, the age under it, no close button.
  assert.match(banner, /card_label\(card, title_font, ui_theme::text\(\), tr\(\)\.notify_card_title\);/);
  assert.match(banner, /g_card_age = card_label\(card, small, ui_theme::text_secondary\(\), age\);\n[\s\S]*?lv_obj_set_pos\(g_card_age, name_x, top \+ title_line\);/);
  assert.match(banner, /panel_message::formatAge\(age, tr\(\)\.message_age_now, tr\(\)\.message_age_minutes,/);
  assert.doesNotMatch(banner, /"close"|window-close/);
  // The message's colors as in its row at the top: a filled one fills the card.
  assert.match(banner, /const bool filled = g_message\.fill && g_message\.has_color;\n\s+const uint32_t surface = filled \? settings_style::from_icon_card\(base, g_message\.color\) : c\.group;/);
  assert.match(banner, /lv_color_hex\(tinted \? tone\.disc : c\.button\)/);
  assert.match(banner, /const char\* name = g_message\.icon\[0\] && getMdiChar\(g_message\.icon\)\.length\(\) \? g_message\.icon : "bell";/);
  // Its time from the settings; none: until a tap. A tap anywhere ends it.
  assert.match(banner, /card_build\(static_cast<uint32_t>\(card_s\) \* 1000U\);/);
  assert.match(banner, /if \(g_card_stay_ms && now - g_card_shown_ms >= g_card_stay_ms\) \{\n\s+card_leave\(\);/);
  assert.match(banner, /lv_obj_add_event_cb\(dim, card_tapped, LV_EVENT_CLICKED, nullptr\);\n\s+lv_obj_add_event_cb\(dim, card_forget, LV_EVENT_DELETE, nullptr\);/);
  // It fades in and out on its place.
  assert.match(banner, /lv_obj_set_style_opa\(dim, LV_OPA_TRANSP, 0\);\n\s+fade\(dim, LV_OPA_COVER, kFadeInMs, lv_anim_path_ease_out, nullptr\);/);
  assert.match(banner, /fade\(g_card, LV_OPA_TRANSP, kFadeOutMs, lv_anim_path_ease_in, card_gone\);/);
  // Never over the camera's full screen, a ringing timer or Assist; asleep
  // it waits for the wake.
  assert.match(banner, /if \(powerManager\.isInSleep\(\) \|\| camera_popup_is_full_screen\(\)\) return;\n\s+if \(timer_ui::alert_showing\(\) \|\| assist_card::showing\(\)\) return;\n\s+g_wanted = false;/);
  assert.match(read('src/ui/timers/timer_ui.cpp'), /bool alert_showing\(\) \{ return g_alert\.backdrop && !lv_obj_has_flag\(g_alert\.backdrop, LV_OBJ_FLAG_HIDDEN\); \}/);
  assert.match(read('src/ui/assist/assist_card.cpp'), /bool showing\(\) \{ return g_phase != Phase::Hidden; \}/);
  // One message at the top carries no "1" (user 2026-12-16).
  assert.match(read('src/ui/status/head_stack.cpp'), /if \(!parent \|\| count < 2\) return nullptr;/);
  assert.match(read('src/ui/status/head_stack.cpp'), /count_badge\(bar, x \+ pile_w, top, g_count\);/);
  // Awake, a message that wakes the display brightens one that is dim at night.
  assert.match(settings, /if \(announce\(&wake\) && wake\) powerManager\.wakeFromDisplaySleep\("message"\);\n\s+message_banner::service\(\);/);
  // Switched off in the Web Admin: no card, the message only comes to the head.
  assert.match(banner, /if \(card_s == message_settings::kCardOff\) \{\n\s+g_wanted = false;\n\s+card_drop\(\);\n\s+return;/);
  assert.match(read('src/ui/status/message_settings.h'), /constexpr int16_t kCardOff = -1;/);
  // The time: ten seconds unless set, kept by settings stored before it.
  assert.match(settings, /s->card_s = kDefaultCardSeconds;/);
  assert.match(read('src/ui/status/message_settings.h'), /constexpr int16_t kDefaultCardSeconds = 10;/);
  assert.match(settings, /else if \(!read_int\(object, "card_s", kCardOff, kMaxCardSeconds, &card_s\)\) bad = "card_s";/);
  assert.match(settings, /out->card_s = static_cast<int16_t>\(card_s\);/);
}
assert.match(settings, /if \(!announce\(&wake\) \|\| !wake\) return false;\n\s+powerManager\.wakeFromDisplaySleep\("message"\);/);
const ino = read('HomeTiles.ino');
assert.match(ino, /speaker::begin\(\);\n(?:[^\n]*\n){0,4}\s+message_settings::begin\(\);/);
assert.match(ino, /head_stack::service\(\);\n\s+message_settings::service\(\);/);
assert.match(ino, /if \(message_settings::serviceSleep\(\)\) \{\n\s+was_asleep = false;\n\s+return;/);

// The list: where a message comes from, messages to the notify entity can be
// switched off, and the Web Admin's test message is the panel's own.
const store = read('src/ui/status/panel_messages.cpp');
assert.match(store, /out->source = panel_message::parseSource\(/);
assert.match(store, /out->quiet = entry\["quiet"\]\.is<bool>\(\) && entry\["quiet"\]\.as<bool>\(\);/);
assert.match(store, /source == panel_message::Source::Panel && !message_settings::get\(\)\.panel\) continue;/);
assert.match(store, /const bool test = g_state->has_test && strcmp\(id, kTestId\) == 0;[\s\S]*?if \(test\) return;\n\s+const char\* topic/,
             'the Bridge never hears about the test message');
assert.match(store, /void clearAll\(\) \{[\s\S]*?panel_message::buildClearRequest\(request, sizeof\(request\)\)/);

// --- The API ----------------------------------------------------------------
const routes = read('src/web/server/web_admin.cpp');
assert.match(routes, /server\.on\("\/api\/notifications", HTTP_GET,\n\s+guarded\(\[this\]\(\) \{ this->handleNotifications\(\); \}\)\);/);
assert.match(routes, /server\.on\("\/api\/notifications", HTTP_POST,\n\s+guarded\(withStorageHold\(\[this\]\(\) \{ this->handleNotifications\(\); \}\)\)\);/);
assert.match(routes, /server\.on\("\/api\/notifications\/action", HTTP_POST,\n\s+guarded\(\[this\]\(\) \{ this->handleNotificationAction\(\); \}\)\);/);
const handler = read('src/web/server/handlers/web_admin_notifications.cpp');
assert.match(handler, /message_settings::applyJson\(body\.c_str\(\), body\.length\(\), &error\)/);
// The test message; from a rule's Test button with the rule's look, checked.
assert.ok(handler.includes('text.length() ? text.c_str() : i18n::strings(configManager.getConfig().language).notify_test_text,'));
assert.ok(handler.includes('(icon.length() && !panel_message::validIcon(icon.c_str()))'));
assert.ok(handler.includes('has_color && server.arg("fill") == "1"'));
assert.ok(!read('src/web/server/render/web_admin_html.cpp').includes('notifyCurrent') && read('src/web/server/render/web_admin_html.cpp').includes('id="notifyRuleTest"'));
assert.match(handler, /if \(!panel_message::validId\(id\.c_str\(\)\)\) \{/);
assert.match(handler, /web_admin_handlers::appendJsonEscaped\(json, String\(message\.text\)\);/);

// --- The page ---------------------------------------------------------------
const html = read('src/web/server/render/web_admin_html.cpp');
assert.match(html, /appendSettingsNavItem\(html, "notifications", "#EF5350", "bell", tr\.notify_title,/);
assert.match(html, /<section class="settings-page" data-settings-page="notifications">\)html";\n\s+appendNotificationSettingsHtml\(html, tr\);/);
// The message sound plays at each speaker's own volume (Audio page, user
// 2026-12-12): the page has no volume field; the stored value stays.
assert.doesNotMatch(html, /data-notify="volume"/);
for (const key of ['panel', 'ha', 'rules_on', 'sound', 'chime', 'volume', 'quiet_from', 'quiet_to', 'shake', 'shake_s', 'wake', 'card_s']) {
  if (key !== 'volume') assert.match(html, new RegExp(`data-notify="${key}"`), key);
  assert.match(settings, new RegExp(`"${key}"`), `${key} is read`);
  assert.match(settings, new RegExp(`\\\\"${key}\\\\":`), `${key} is written`);
}
// The sound group only where a sound can play: hidden by the server and the
// page (state.speaker) while neither the panel nor a media player plays.
assert.match(html, /<div class="settings-section" id="notifySoundSection"\)html";\n\s+if \(!audio_out::anyOutput\(\)\) html \+= " hidden";/);
assert.match(read('src/web/admin/settings/notifications.js'), /if \(soundSection\) soundSection\.hidden = !state\.speaker;/);
// The rule's entity uses the shared picker.
// Every entity: the Bridge watches a rule's entity, whatever its kind (user
// 2026-12-09: the field listed only the released sensors, lights and covers).
assert.match(html, /<input type="hidden" id="notifyRuleEntity" data-entity-picker="any">/);
// Icon and color like a tile's head: the shared icon picker for the hidden
// field (no "No icon": a message always has one) and the tile's choice row
// for the color. The typed icon name is gone (user 2026-12-09: a wrong name
// left an empty circle).
assert.match(html, /<input type="hidden" id="notifyRuleIcon" value=""><button type="button" class="tile-icon-picker" id="notifyRuleIcon_button" data-icon-input="notifyRuleIcon" data-icon-entry="1" data-icon-always="1" data-icon-auto="bell"/);
assert.match(html, /<div class="rule-line tile-head-row" data-tab="notifyRule">/);
// One square beside the icon for the color with Fill beside it; the two
// parts by name, and Auto for the text like a tile's title.
assert.match(html, /<div class="rule-swatch" id="notifyRuleSwatch">/);
assert.match(html, /id="notifyRuleFill"> \)html";\n\s+appendHtmlEscaped\(html, tr\.notify_rule_fill\);/);
assert.match(html, /<div class="tile-settings-group">\)html";[\s\S]*?appendHtmlEscaped\(html, tr\.notify_rule_group_when\);/);
assert.match(html, /appendHtmlEscaped\(html, tr\.notify_rule_group_message\);/);
assert.match(html, /class="tile-title-auto" id="notifyRuleTextAuto" aria-pressed="false">\)html";\n\s+appendHtmlEscaped\(html, tr\.tile_title_auto\);/);
assert.doesNotMatch(html, /notifyRuleColorModes/);
assert.doesNotMatch(html, /<input type="text" id="notifyRuleIcon"/);
assert.match(html, /<input type="color" id="notifyRuleColor"/);
assert.match(read('src/web/admin/tiles/tile-head.js'), /open\.button\?\.dataset\.iconAlways \|\|/, 'no "No icon" for a message');
// The rule is stored and read with its color; an older file has none.
assert.match(settings, /const char\* color = text_of\(object\["color"\]\);/);
assert.match(settings, /if \(color\) strcpy\(out->color, color\);/);
assert.match(settings, /out \+= ",\\"color\\":";\n\s+append_json_string\(out, rule\.color\);/);
// No display text in the page's markup or script: labels come from Strings.
const page = html.slice(html.indexOf('static void appendNotificationSettingsHtml'), html.indexOf('// One entry of the Settings list'));
const labels = [...page.matchAll(/appendHtmlEscaped\(html, tr\.(\w+)\);/g)].map((m) => m[1]);
assert.ok(labels.length >= 40, `${labels.length} labels`);
assert.doesNotMatch(page.replace(/R"html\(|\)html"/g, ''), />[A-Za-zÄÖÜäöü][^<>{}]*[a-zäöü]{3,}[^<>{}]*</, 'no literal text between tags');

const script = read('src/web/admin/settings/notifications.js');
assert.match(read('src/web/admin/bundle.json'), /"src\/web\/admin\/settings\/notifications\.js",/);
assert.match(read('src/web/admin/settings/pages.js'), /if \(activeSettingsPage === 'notifications'\) window\.setTimeout\(initNotifications, 0\);/);
assert.match(script, /fetch\('\/api\/notifications', \{\n\s+method: 'POST',\n\s+headers: \{'Content-Type': 'application\/json'\},\n\s+body: JSON\.stringify\(notifyState\.settings\)/);
assert.match(script, /setupEntityPickers\(notifyEl\('notifyRuleEdit'\)\);/);
// Texts reach the list through textContent, never through markup.
assert.doesNotMatch(script, /innerHTML/);
assert.match(script, /first\.textContent = title;/);
// The rule's list row and the editor's button show the rule's icon, else the
// entity's own, in the rule's color; the saved rule carries the color.
// A rule's head shows its own icon, else its entity's, else the bell.
assert.ok(script.includes("'mdi mdi-' + (notifyIconName(rule.icon) || notifyEntityIcon(rule.entity) || 'bell')"));
assert.match(script, /icon: notifyIconName\(notifyEl\('notifyRuleIcon'\)\.value\),\n\s+color: notifyRuleColor\(\),/);
assert.match(script, /notifyEl\('notifyRuleEntity'\)\.addEventListener\('change', updateNotifyIconButton\);/);
const scripts = read('src/web/server/render/web_admin_scripts.cpp');
for (const key of [...new Set([...script.matchAll(/\bt\('(\w+)'\)/g)].map((m) => m[1]))]) {
  assert.match(scripts, new RegExp(`appendJsEntry\\("${key}", tr\\.\\w+\\);`), `${key} is exported`);
}
// The built bundle carries the page's script and style.
assert.match(read('src/web/assets/admin.js'), /function initNotifications\(\)/);
assert.match(read('src/web/assets/admin.css'), /\.msg-row \{/);

// The card's time: 10 s, 20 s, 30 s, 1 min or until a tap, all from Strings;
// a stored time the list does not offer stays what it is.
assert.match(html, /<select id="notifyCardTime" data-notify="card_s"><option value="-1">\)html";\n\s+appendHtmlEscaped\(html, tr\.notify_card_off\);\n\s+html \+= "<\/option>";\n\s+appendNotifyNumberOption\(html, tr\.notify_seconds, 10, 10\);\n\s+appendNotifyNumberOption\(html, tr\.notify_seconds, 20, 20\);\n\s+appendNotifyNumberOption\(html, tr\.notify_seconds, 30, 30\);\n\s+appendNotifyNumberOption\(html, tr\.notify_minutes, 1, 60\);\n\s+html \+= "<option value=\\"0\\">";\n\s+appendHtmlEscaped\(html, tr\.notify_card_until_tap\);/);
assert.match(script, /if \(card && 'card_s' in settings && card\.value !== String\(settings\.card_s\)\) \{/);

// --- Texts in every language ---------------------------------------------------
const header = read('src/core/i18n/i18n.h');
const fields = [...header.slice(header.indexOf('struct Strings {'), header.indexOf('const char* code;'))
  .matchAll(/const char\* (\w+);/g)].map((m) => m[1]);
const first = fields.indexOf('notify_title');
const last = fields.indexOf('notify_remove');
assert.ok(first > 0 && last - first === 65, 'the page\'s 66 texts are one block');
for (const label of labels) assert.ok(header.includes(`const char* ${label};`), `${label} is a Strings field`);
const source = read('src/core/i18n/i18n.cpp');
const starts = [...source.matchAll(/static const Strings kStrings(\w+) = \{\n/g)];
assert.equal(starts.length, 9, 'all nine languages');
const titles = new Set();
for (const start of starts) {
  // The table's literals up to the page's block, in order.
  const body = source.slice(start.index + start[0].length);
  const values = [];
  const literal = /"((?:[^"\\\n]|\\.)*)"/g;
  let match;
  while (values.length <= last && (match = literal.exec(body))) values.push(match[1]);
  const block = values.slice(first, last + 1);
  assert.equal(block.length, 66, start[1]);
  for (const value of block) assert.ok(value.length > 0, `${start[1]}: an empty text`);
  const at = (name) => block[fields.indexOf(name) - first];
  // The numbers keep their place, the settings labels their colon.
  assert.match(at('notify_minutes'), /^%d \S/, start[1]);
  assert.match(at('notify_seconds'), /^%d \S/, start[1]);
  for (const name of ['notify_rule_entity', 'notify_rule_when', 'notify_rule_value', 'notify_rule_text', 'notify_rule_icon', 'notify_rule_color',
                      'notify_rule_delay', 'notify_chime', 'notify_volume', 'notify_quiet_from', 'notify_quiet_to',
                      'notify_shake_every', 'notify_card_time', 'notify_rule_open_what', 'notify_rule_close']) {
    assert.match(at(name), /:$/, `${start[1]} ${name}`);
  }
  // The head names a rule's view in the text.
  assert.equal((at('notify_rule_opens').match(/%s/g) || []).length, 1, start[1]);
  titles.add(at('notify_title'));
}
assert.ok(titles.size >= 7, 'the title is translated');

// --- The requests to the Bridge, on the host -----------------------------------
function findCompiler() {
  for (const candidate of [process.env.CXX, 'clang++', 'g++', 'c++'].filter(Boolean)) {
    const check = spawnSync(candidate, ['--version'], {encoding: 'utf8'});
    if (check.status === 0) return candidate;
  }
  return null;
}
const compiler = findCompiler();
if (!compiler) {
  console.log('SKIP: the rule requests need a host C++ compiler');
  process.exit(0);
}
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'hometiles-message-settings-'));
const cpp = path.join(dir, 'rules.cpp');
const exe = path.join(dir, process.platform === 'win32' ? 'rules.exe' : 'rules');
fs.writeFileSync(cpp, String.raw`
#include <cassert>
#include <cstring>
#include "src/ui/status/panel_message_contract.h"
using namespace panel_message;
static Rule rule(const char* entity, When when, const char* value, const char* text) {
  Rule r;
  memset(&r, 0, sizeof(r));
  copyText(r.entity, sizeof(r.entity), entity);
  copyText(r.value, sizeof(r.value), value);
  copyText(r.text, sizeof(r.text), text);
  r.when = when;
  r.sound = true;
  r.message = true;
  r.chime = kRuleChimeDefault;
  return r;
}
int main() {
  char out[kRuleRequestBytes];
  // What a rule does: at least one of message, sound and view.
  {
    Rule bell = rule("binary_sensor.bell", When::Is, "on", "Bell");
    assert(validRule(bell));
    bell.message = false;
    assert(validRule(bell));
    bell.sound = false;
    assert(!validRule(bell));
    copyText(bell.open, sizeof(bell.open), "full:12");
    assert(validRule(bell));
    copyText(bell.open, sizeof(bell.open), "full:x");
    assert(!validRule(bell));
    assert(validOpenTarget("home") && validOpenTarget("folder:3") && validOpenTarget("tile:65535"));
    assert(!validOpenTarget("") && !validOpenTarget("tile:") && !validOpenTarget("tile:65536") &&
           !validOpenTarget("page:1") && !validOpenTarget("tile:1 "));
    assert(ruleIndex("rule_0") == 0 && ruleIndex("rule_7") == 7 && ruleIndex("rule_") == -1 &&
           ruleIndex("ha_1") == -1 && ruleIndex("rule_x") == -1 && ruleIndex("panel-test") == -1);
  }
  // The sources.
  assert(buildConfigRequest(true, 2, out, sizeof(out)) > 0);
  assert(strcmp(out, "{\"v\":1,\"op\":\"config\",\"ha\":true,\"rules\":2}") == 0);
  assert(buildConfigRequest(false, 0, out, sizeof(out)) > 0);
  assert(strcmp(out, "{\"v\":1,\"op\":\"config\",\"ha\":false,\"rules\":0}") == 0);
  assert(buildConfigRequest(true, kMaxRules + 1, out, sizeof(out)) == 0);
  assert(buildClearRequest(out, sizeof(out)) > 0 && strcmp(out, "{\"v\":1,\"op\":\"clear\"}") == 0);
  // A rule, with its icon and its delay.
  Rule garage = rule("cover.garage", When::Is, "open", "Garage is open");
  copyText(garage.icon, sizeof(garage.icon), "garage-open");
  garage.delay_s = 300;
  assert(buildRuleRequest(0, garage, out, sizeof(out)) > 0);
  assert(strcmp(out, "{\"v\":1,\"op\":\"rule\",\"n\":0,\"when\":\"is\",\"for\":300,\"quiet\":false,"
                     "\"entity\":\"cover.garage\",\"value\":\"open\",\"text\":\"Garage is open\","
                     "\"icon\":\"garage-open\"}") == 0);
  // Without sound it is quiet; quotes and backslashes in the text are escaped.
  Rule battery = rule("sensor.battery", When::Below, "20", "Battery \"low\" \\ now");
  battery.sound = false;
  assert(buildRuleRequest(7, battery, out, sizeof(out)) > 0);
  assert(strstr(out, "\"n\":7,\"when\":\"below\",\"for\":0,\"quiet\":true,") != nullptr);
  assert(strstr(out, "\"text\":\"Battery \\\"low\\\" \\\\ now\"}") != nullptr);
  assert(strstr(out, "\"icon\"") == nullptr);
  // A rule's own color (user 2026-12-09: a rule had neither an icon picker
  // nor a color); without one the request has no "color".
  assert(strstr(out, "\"color\"") == nullptr);
  copyText(garage.color, sizeof(garage.color), "F59E0B");
  assert(buildRuleRequest(0, garage, out, sizeof(out)) > 0);
  assert(strstr(out, "\"icon\":\"garage-open\",\"color\":\"F59E0B\"}") != nullptr);
  // Fill (user 2026-12-09: "ich möchte gerne eine fill option auch haben")
  // is named only when asked for, and never without a color.
  assert(strstr(out, "fill") == nullptr);
  garage.fill = true;
  assert(buildRuleRequest(0, garage, out, sizeof(out)) > 0);
  assert(strstr(out, ",\"color\":\"F59E0B\",\"fill\":true}") != nullptr);
  Rule plain = garage;
  plain.color[0] = '\0';
  assert(buildRuleRequest(0, plain, out, sizeof(out)) > 0);
  assert(strstr(out, "fill") == nullptr);
  garage.fill = false;
  Rule pale = garage;
  copyText(pale.color, sizeof(pale.color), "F59E0");
  assert(buildRuleRequest(0, pale, out, sizeof(out)) == 0);
  copyText(pale.color, sizeof(pale.color), "GGGGGG");
  assert(buildRuleRequest(0, pale, out, sizeof(out)) == 0);
  garage.color[0] = '\0';
  // The longest rule fits the Bridge's 640 bytes.
  Rule longest = rule("sensor.a", When::Not, "x", "t");
  memset(longest.entity, 'a', kMaxEntityChars);
  longest.entity[6] = '.';
  memset(longest.value, '"', kMaxRuleValueChars);
  memset(longest.text, '"', kMaxTextBytes);
  memset(longest.icon, 'a', kMaxIconChars);
  copyText(longest.color, sizeof(longest.color), "FFFFFF");
  longest.delay_s = kMaxRuleDelaySeconds;
  const size_t length = buildRuleRequest(kMaxRules - 1, longest, out, sizeof(out));
  assert(length > 0 && length < 640);
  // What is no rule is not sent.
  assert(buildRuleRequest(kMaxRules, garage, out, sizeof(out)) == 0);
  assert(buildRuleRequest(0, rule("garage", When::Is, "open", "x"), out, sizeof(out)) == 0);
  assert(buildRuleRequest(0, rule("Cover.Garage", When::Is, "open", "x"), out, sizeof(out)) == 0);
  assert(buildRuleRequest(0, rule("cover.garage", When::Is, "", "x"), out, sizeof(out)) == 0);
  assert(buildRuleRequest(0, rule("cover.garage", When::Is, "open", ""), out, sizeof(out)) == 0);
  assert(buildRuleRequest(0, rule("sensor.t", When::Above, "warm", "x"), out, sizeof(out)) == 0);
  assert(buildRuleRequest(0, rule("sensor.t", When::Above, "21,5", "x"), out, sizeof(out)) > 0);
  assert(buildRuleRequest(0, rule("sensor.t", When::Below, "-3.5", "x"), out, sizeof(out)) > 0);
  Rule late = garage;
  late.delay_s = kMaxRuleDelaySeconds + 1;
  assert(buildRuleRequest(0, late, out, sizeof(out)) == 0);
  Rule odd = garage;
  copyText(odd.icon, sizeof(odd.icon), "Garage Open");
  assert(buildRuleRequest(0, odd, out, sizeof(out)) == 0);
  // A buffer that is too small sends nothing.
  char tiny[40];
  assert(buildRuleRequest(0, garage, tiny, sizeof(tiny)) == 0);
  // The condition's names, both ways.
  When when = When::Is;
  assert(parseWhen("below", &when) && when == When::Below && strcmp(whenName(When::Not), "not") == 0);
  assert(!parseWhen("equals", &when) && !parseWhen(nullptr, &when));
  // Where a message comes from.
  assert(parseSource("ha") == Source::HomeAssistant && parseSource("rule") == Source::Rule);
  assert(parseSource(nullptr) == Source::Panel && parseSource("else") == Source::Panel);
  // The quiet time, over midnight too; none without both ends or a clock.
  assert(inQuietTime(22 * 60, 7 * 60, 23 * 60) && inQuietTime(22 * 60, 7 * 60, 6 * 60 + 59));
  assert(!inQuietTime(22 * 60, 7 * 60, 7 * 60) && !inQuietTime(22 * 60, 7 * 60, 12 * 60));
  assert(inQuietTime(60, 120, 60) && !inQuietTime(60, 120, 120) && !inQuietTime(60, 60, 60));
  assert(!inQuietTime(-1, 120, 60) && !inQuietTime(60, -1, 60) && !inQuietTime(60, 120, -1));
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
console.log('message settings: sources, rules, sound, page, API, texts and the requests on the host');
