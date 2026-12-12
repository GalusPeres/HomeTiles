// The Assist card (user 2026-12-12, mockup build/design-mockups/assist-listen):
// in the middle while Assist runs, as large as the timer alert card, its head
// the alert card's with "Assist" and the pipeline's name, a line inset like
// the status card's, ten bars like the Media popup's that follow the voice,
// what was heard and the answer; a tap anywhere closes it and ends the
// recording. Plus the wake word's sound and the music lowered while Assist
// listens (Audio page).
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

const card = read('src/ui/assist/assist_card.cpp');
const header = read('src/ui/assist/assist_card.h');
const speaker = read('src/audio/speaker.cpp');

// Assist's blue: the card and the head's microphone dot.
assert.match(header, /constexpr uint32_t kAssistBlue = 0x4DA3FF;/);
assert.match(read('src/ui/tabs/tiles/home_bar.h'), /constexpr uint32_t kMicDot = 0x4DA3FF;/);

// The timer alert card's size and head; the status card's inset line.
assert.match(card, /int card_w = screen_w > screen_h \? popup_layout::scale\(624\) : screen_w \* 5 \/ 6;/);
assert.match(card, /const int card_h = band \+ popup_layout::scale\(146\);/);
assert.match(card, /lv_obj_set_pos\(disc, frame, frame\);/);
assert.match(card, /lv_obj_set_style_radius\(card, head\.disc \/ 2 \+ frame, 0\);/);
assert.match(card, /const int line_inset = popup_layout::scale\(8\);\n\s+lv_obj_t\* line = plain\(card\);\n\s+lv_obj_set_pos\(line, line_inset, band\);/);
assert.match(card, /text_label\(card, title_font, ui_theme::text\(\), tr\(\)\.assist_title\)/);
assert.match(card, /text_label\(card, small, ui_theme::text_secondary\(\), g_pipeline\)/, 'the pipeline under the title');
// Ten bars the Media popup's size, bottom-aligned, swinging with the voice.
assert.match(card, /constexpr int kBarCount = 10;/);
assert.match(card, /const int width = popup_layout::scale\(10\);\n\s+const int gap = popup_layout::scale\(7\);/);
assert.match(card, /const int bars_h = popup_layout::scale\(48\);/);
assert.match(card, /const float swing = 0\.25f \+ \(bar_level\(now, i\) - 0\.25f\) \* g_voice;/);
assert.match(card, /a\.y2 = area\.y2;\n\s+a\.y1 = area\.y2 - bar \+ 1;/, 'the bars grow upwards only');
assert.match(card, /const float target = speaker::micLevelPercent\(\) \/ 100\.0f;/);
// No X: a tap anywhere closes and ends the recording; the card itself passes
// its taps on to the backdrop.
assert.doesNotMatch(card, /mdi-close|"close"/);
assert.match(card, /void on_tap\(lv_event_t\*\) \{\n\s+if \(speaker::assistCapturing\(\)\) speaker::cancelAssist\(\);/);
assert.match(card, /lv_obj_add_event_cb\(g_card\.backdrop, on_tap, LV_EVENT_CLICKED, nullptr\);/);
assert.match(card, /g_card\.card = plain\(g_card\.backdrop\);/);
// It follows the recording and the Bridge's views.
assert.match(card, /if \(capturing && !g_was_capturing\) \{[\s\S]{0,200}show\(Phase::Listening\);/);
assert.match(card, /case assist_view::State::End:\n\s+hide\(\);/);
// Without the Bridge's run (an older Bridge, no Home Assistant run) the card
// goes with the recording instead of showing the dots for 20 s; a run the
// Bridge starts itself may be announced just before the microphone opens.
assert.match(card, /case assist_view::State::Run:\n\s+g_run_seen = true;\n\s+g_run_ms = millis\(\);/);
assert.match(card, /if \(now - g_run_ms > kRunLeadMs\) g_run_seen = false;\n\s+show\(Phase::Listening\);/);
assert.match(card, /g_phase == Phase::Listening\) \{\n\s+if \(g_run_seen\) \{\n\s+show\(Phase::Thinking\);\n\s+\} else \{[\s\S]{0,120}hide\(\);/);

// Wiring: the views come first on the Assist topic; the loops serve the card.
assert.match(speaker, /if \(assist_card::handleCommandPayload\(payload, length\)\) return;\n(?:\s*\/\/[^\n]*\n)*\s+if \(voice_timers::handleCommandPayload\(payload, length\)\) return;/);
const ino = read('HomeTiles.ino');
assert.match(ino, /assist_card::service\(\);/);
assert.match(ino, /if \(assist_card::serviceSleep\(\)\) \{/);

// The wake word's sound plays before the recording: the codec does one at a
// time. A start for a wake word the card cancelled is ignored.
assert.match(speaker, /if \(timer_chime::spec\(wake_chime\) && g_codec_ready\.load\(\)\) \{\n\s+closeInput\(\);[\s\S]{0,200}renderChime\([\s\S]{0,80}\n\s+if \(openInput\(\) != assist::ErrorCode::None\) \{/);
assert.match(speaker, /if \(static_cast<int32_t>\(g_refuse_start_until_ms\.load\(\) - millis\(\)\) > 0\) \{/);
assert.match(speaker, /activeWakeWords\(\) != mask \|\| g_assist_cancel\.load\(\) != cancel\) \{/);
// Every board compiles the card's accessors (S3 without a speaker too).
const globalsEnd = speaker.indexOf('#if defined(HOMETILES_SPEAKER)', speaker.indexOf('g_assist_state{'));
assert.ok(speaker.indexOf('std::atomic<uint8_t> g_mic_level_pct{0};') < globalsEnd, 'outside the speaker-only block');

// The Audio page: the voice assistant's section (hidden without a mic), its
// values in the stored settings and the Bridge's speaker list.
const html = read('src/web/server/render/web_admin_html.cpp');
assert.match(html, /<div class="settings-section" id="audioAssist" hidden>/);
assert.match(html, /<select id="audioWakeChime"><option value="-1">\)html";\n\s+appendHtmlEscaped\(html, tr\.audio_sound_off\);/);
assert.match(html, /<input type="range" id="audioDuck" min="0" max="100"/);
const page = read('src/web/admin/settings/audio.js');
assert.match(page, /if \(assist\) assist\.hidden = !audioState\.assist;/);
assert.match(page, /if \(chime >= 0\) testAudio\('wake', 0, chime\);/);
const out = read('src/audio/audio_out.cpp');
assert.match(out, /read_int\(object\["wake_chime"\], -1, 0xFF, &chime\) \|\| !valid_wake_chime\(chime\)/);
assert.match(out, /return chime == -1 \|\| \(chime >= 0 && chime <= 0xFF && timer_chime::spec\(static_cast<uint8_t>\(chime\)\)\);/);
assert.match(out, /buildSpeakersRequest\(panelPlays\(\), s\.speakers, s\.count, s\.duck, request, sizeof\(request\)\)/);
// The wake word's sound always plays on the panel itself, whatever the list
// says (user 2026-12-12: on a media player it came late and the microphone
// recorded it); the microphone starts after it. The section's Listen plays it
// there too, and the row shows only with a speaker of the panel's own.
assert.match(out, /const uint8_t chime = panelAvailable\(\) \? get\(\)\.wake_chime : speaker::kNoWakeChime;/);
assert.match(out, /speaker::setWakeChime\(chime, volume \/ 100\.0f\);/, 'at the message volume');
assert.doesNotMatch(out, /panelPlays\(\) \? chime|wakeWordsHeard|send_speaker_chime/);
assert.doesNotMatch(speaker, /g_wake_words_heard/);
assert.match(out, /bool testWakeChime\(uint8_t chime\) \{\n\s+if \(!panelAvailable\(\) \|\| !timer_chime::spec\(chime\)\) return false;\n\s+speaker::stopChime\(\);\n\s+return speaker::playChime\(chime, 1, message_settings::get\(\)\.volume \/ 100\.0f\);/);
assert.match(speaker, /if \(timer_chime::spec\(wake_chime\) && g_codec_ready\.load\(\)\) \{/);
assert.match(speaker, /g_wake_chime\.store\(timer_chime::spec\(chime\) \? chime : kNoWakeChime\);/);
assert.match(html, /<option value="64">\)html";\n\s+appendHtmlEscaped\(html, tr\.audio_short_beep\);/, 'the short beep right after Off');
assert.match(html, /<div id="audioWakeRow"><label for="audioWakeChime">/);
assert.match(page, /if \(wakeRow\) wakeRow\.hidden = !audioState\.panel_available;/);
const audioTest = read('src/web/server/handlers/web_admin_audio.cpp');
assert.match(audioTest, /const long chime = digits && chime_text\.toInt\(\) <= 0xFF \? chime_text\.toInt\(\) : -1;/);
// The short beep: one short note, off the wire's sound ids.
const chimes = read('src/audio/timer_chime.h');
assert.match(chimes, /constexpr uint8_t kShortBeep = 0x40;/);
assert.match(chimes, /constexpr ChimeSpec kShortBeepSpec = \{"short_beep", &kBeep, \{\{1318\.5f, 0, 120, 0\.55f\}\}, 1, 0\.97f\};/);
assert.match(chimes, /if \(chime == kShortBeep\) return &kShortBeepSpec;/);
const i18n = read('src/core/i18n/i18n.cpp');
for (const [table, wake, beep] of [['kStringsDe', 'Ton am Panel nach dem Aktivierungswort:', 'Kurzer Ton'],
  ['kStringsEn', 'Panel sound after the wake word:', 'Short beep']]) {
  const start = i18n.indexOf(`static const Strings ${table} = {`);
  const tail = i18n.slice(start, i18n.indexOf('\n};', start)).trimEnd().split('\n').slice(-4).map((l) => l.trim());
  assert.deepEqual([tail[0], tail[3]], [`"${wake}",`, `"${beep}",`], table);
}

// --- Host program: the view contract ---------------------------------------
function findCompiler() {
  for (const candidate of [process.env.CXX, 'clang++', 'g++', 'c++'].filter(Boolean)) {
    const check = spawnSync(candidate, ['--version'], {encoding: 'utf8'});
    if (!check.error && check.status === 0) return candidate;
  }
  return null;
}
const compiler = findCompiler();
if (!compiler) {
  console.log('SKIP: Assist view contract program needs a host C++ compiler');
  process.exit(0);
}
const dir = path.join(root, 'build/tests/assist-card');
fs.mkdirSync(dir, {recursive: true});
const cpp = path.join(dir, 'view.cpp');
const exe = path.join(dir, process.platform === 'win32' ? 'view.exe' : 'view');
fs.writeFileSync(cpp, String.raw`
#include "src/ui/assist/assist_view_contract.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace assist_view;
static bool take(const char* json, View* view) { return parse(json, strlen(json), view); }
int main() {
  View v;
  assert(take("{\"v\":1,\"op\":\"view\",\"state\":\"run\",\"pipeline\":\"Home Assistant\"}", &v));
  assert(v.state == State::Run && strcmp(v.pipeline, "Home Assistant") == 0 && v.text[0] == 0);
  assert(take("{\"v\":1,\"op\":\"view\",\"state\":\"heard\",\"text\":\"Licht in der Küche \\\"an\\\"\"}", &v));
  assert(v.state == State::Heard);
  std::printf("%s\n", v.text);
  assert(take("{\"v\":1,\"op\":\"view\",\"state\":\"answer\",\"text\":\"Timer auf 5 Minuten gestellt.\"}", &v));
  assert(v.state == State::Answer && strcmp(v.text, "Timer auf 5 Minuten gestellt.") == 0);
  assert(take("{\"v\":1,\"op\":\"view\",\"state\":\"end\"}", &v) && v.state == State::End);
  assert(!take("{\"v\":1,\"op\":\"view\",\"state\":\"open\"}", &v));
  assert(!take("{\"v\":1,\"op\":\"start\",\"id\":\"0123456789abcdef\"}", &v));
  assert(!isView("{\"v\":1,\"op\":\"timers\",\"timers\":[]}", 30));
  // A long text is cut at a whole character.
  char json[900];
  int n = std::snprintf(json, sizeof(json), "{\"v\":1,\"op\":\"view\",\"state\":\"answer\",\"text\":\"");
  for (int i = 0; i < 300; ++i) n += std::snprintf(json + n, sizeof(json) - n, "\xC3\xBC");
  std::snprintf(json + n, sizeof(json) - n, "\"}");
  assert(take(json, &v) && strlen(v.text) == kMaxTextBytes - 1 - (kMaxTextBytes - 1) % 2);
  return 0;
}
`);
const build = spawnSync(compiler, ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-I', root, cpp, '-o', exe],
                        {encoding: 'utf8'});
assert.equal(build.status, 0, `view contract did not compile:\n${build.stdout}${build.stderr}`);
const run = spawnSync(exe, [], {encoding: 'utf8'});
assert.equal(run.status, 0, `view contract failed:\n${run.stdout}${run.stderr}`);
assert.equal(run.stdout.trim(), 'Licht in der Küche "an"');

console.log('Assist card: the timer card\'s size, Media bars, tap to close, wake sound, music lowered');
