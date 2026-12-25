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
assert.match(card, /if \(capturing && !g_was_capturing\) \{[\s\S]{0,400}show\(Phase::Listening\);/);
assert.match(card, /case assist_view::State::End:\n\s+hide\(\);/);
// Without the Bridge's run (an older Bridge, no Home Assistant run) the card
// goes with the recording instead of showing the dots for 20 s; a run the
// Bridge starts itself may be announced just before the microphone opens.
assert.match(card, /case assist_view::State::Run:\n\s+g_run_seen = true;\n\s+g_run_ms = millis\(\);/);
assert.match(card, /if \(now - g_run_ms > kRunLeadMs\) g_run_seen = false;\n(?:\s*Serial\.printf\([^\n]*\n)?\s+show\(Phase::Listening\);/);
assert.match(card, /g_phase == Phase::Listening\) \{\n\s+if \(g_run_seen\) \{\n(?:\s*Serial\.printf\([^\n]*\n)?\s+show\(Phase::Thinking\);\n\s+\} else \{[\s\S]{0,120}hide\(\);/);

// The quiet time reads the clock after show() stamped g_changed_ms (b823 log:
// now - g_changed_ms wrapped to 4294967 s and the card closed the moment it
// turned to thinking, so what was heard and the answer never showed).
assert.match(card, /const uint32_t quiet = millis\(\) - g_changed_ms;/);
assert.doesNotMatch(card, /now - g_changed_ms/);

// Wiring: the views come first on the Assist topic; the loops serve the card.
assert.match(speaker, /if \(assist_card::handleCommandPayload\(payload, length\)\) return;\n(?:\s*\/\/[^\n]*\n)*\s+if \(voice_timers::handleCommandPayload\(payload, length\)\) return;/);
const ino = read('HomeTiles.ino');
assert.match(ino, /assist_card::service\(\);/);
assert.match(ino, /if \(assist_card::serviceSleep\(\)\) \{/);

// The wake word's sound plays before the recording: the codec does one at a
// time. A start for a wake word the card cancelled is ignored.
assert.match(speaker, /if \(timer_chime::spec\(wake_chime\) && g_codec_ready\.load\(\)\) \{\n\s+closeInput\(\);[\s\S]{0,200}renderChime\([\s\S]{0,120}\n\s+if \(openInput\(\) != assist::ErrorCode::None\) \{/);
assert.match(speaker, /if \(static_cast<int32_t>\(g_refuse_start_until_ms\.load\(\) - millis\(\)\) > 0\) \{/);
assert.match(speaker, /activeWakeWords\(\) != mask \|\| g_assist_cancel\.load\(\) != cancel\) \{/);
// Every board compiles the card's accessors (S3 without a speaker too).
const globalsEnd = speaker.indexOf('#if defined(HOMETILES_SPEAKER)', speaker.indexOf('g_assist_state{'));
assert.ok(speaker.indexOf('std::atomic<uint8_t> g_mic_level_pct{0};') < globalsEnd, 'outside the speaker-only block');

// The Audio page (user 2026-12-12, one list, build/design-mockups/audio-page-3):
// the Tones section with the wake word's sound (boards with a microphone),
// the lowering as its own section with Test, the speakers' Assist switch.
const html = read('src/web/server/render/web_admin_html.cpp');
// The Tones section on every board (the timer's rows, user 2026-12-13); the
// wake word's row only with a microphone.
assert.match(html, /<div class="settings-section" id="audioTones">/);
assert.match(html, /<div class="sound-row audio-field" id="audioWakeRow" hidden><label class="audio-field-label" for="audioWakeChime">/);
assert.match(html, /<select id="audioWakeChime"><option value="-1">\)html";\n\s+appendHtmlEscaped\(html, tr\.audio_sound_off\);\n\s+(?:\s*\/\/[^\n]*\n)*\s+html \+= R"html\(<\/option><option value="5">\)html";\n\s+appendHtmlEscaped\(html, tr\.audio_wake_two\);/,
             'Off, then the three short wake sounds (user 2026-12-13)');
assert.match(html, /<option value="7">\)html";\n\s+appendHtmlEscaped\(html, tr\.audio_wake_three\);\n\s+html \+= R"html\(<\/option><\/select>/);
assert.match(html, /<div class="settings-section" id="audioDuckSection">/);
assert.match(html, /<input type="range" id="audioDuck" min="0" max="100" step="5" value="70">/);
assert.match(html, /id="audioDuckTest">\)html";\n\s+appendHtmlEscaped\(html, tr\.audio_test\);/);
const page = read('src/web/admin/settings/audio.js');
assert.match(page, /if \(wakeRow\) wakeRow\.hidden = !audioState\.assist;/);
// Four switches (user 2026-12-13): the wake word's sound and the answer only
// with a microphone.
assert.match(page, /\['wake', 'mdi-microphone', 'audioRoleWake'\],\n\s+\['assist', 'mdi-account-voice', 'audioRoleAssist'\]/);
assert.match(page, /const AUDIO_MIC_ROLES = \['wake', 'assist'\];/);
assert.match(page, /if \(AUDIO_MIC_ROLES\.includes\(role\) && !audioState\.assist\) return '';/);
assert.match(html, /<span id="audioLegendWake" hidden><i class="mdi mdi-microphone"><\/i>\)html";\n\s+appendHtmlEscaped\(html, tr\.audio_role_wake\);/);
assert.match(html, /<span id="audioLegendAssist" hidden><i class="mdi mdi-account-voice"><\/i>/);
assert.match(html, /for="audioWakeChime"><i class="mdi mdi-microphone audio-label-icon"><\/i>/);
assert.match(page, /if \(chime >= 0\) testAudio\('wake', 0, chime\);/);
assert.match(page, /audioState\.settings\.duck_percent = 100 - lower;/, 'the page shows how much lower');
assert.match(page, /testAudio\('lower', 0\)/);
const out = read('src/audio/audio_out.cpp');
assert.match(out, /if \(!read_int\(object\["wake_chime"\], -1, 0xFF, &chime\) \|\| !valid_wake_chime\(chime\)\) chime = -1;/,
             'a sound that is gone is off; the list stays');
assert.doesNotMatch(read('src/audio/timer_chime.h'), /kShortBeep/, 'no short beep (user 2026-12-12)');
assert.match(out, /buildSpeakersRequest\(panelAvailable\(\) && s\.panel, s\.panel_roles, s\.speakers, s\.count, s\.duck,/);
// The wake word's sound on the Assist speakers (user 2026-12-12: where the
// list says, never secretly on the panel): the panel's own right after the
// word with the microphone closed, at the panel's volume; the media players
// through the Bridge for every wake word. Listen plays it the same way.
assert.match(out, /const uint8_t chime = panelWake\(\) && timer_chime::spec\(wake\) \? wake : speaker::kNoWakeChime;/);
// Lists from before the wake switch: it follows Assist.
assert.match(out, /if \(object\[String\(prefix\) \+ "wake"\]\.isNull\(\) && !\(out & kRoleAssist\)\) out &= static_cast<uint8_t>\(~kRoleWake\);/);
assert.match(out, /const uint8_t volume = percentOf\(speaker::volume\(\)\);/);
assert.match(out, /speaker::setWakeChime\(chime, volume \/ 100\.0f\);/);
assert.match(out, /if \(wake < timer_chime::kChimeCount && any_media_with\(kRoleWake\)\) \{\n\s+const bool sent = send_chime\(wake, 1, 1\.0f, kRoleWake\);/);
// The short wake sounds (user 2026-12-13): the default, and a timer chime
// chosen before becomes it; Listen takes only them.
assert.match(out, /s->wake_chime = timer_chime::kDefaultWakeChime;/);
assert.match(out, /if \(chime >= 0 && !timer_chime::isWakeChime\(static_cast<uint8_t>\(chime\)\)\) chime = timer_chime::kDefaultWakeChime;/);
assert.match(out, /bool testWakeChime\(uint8_t chime\) \{\n\s+if \(!timer_chime::isWakeChime\(chime\)\) return false;/);
assert.match(page, /if \(chime\.selectedIndex < 0\) chime\.value = '-1';/);
// Diagnostics for the card (user 2026-12-13: heard and answer never showed).
assert.match(card, /Serial\.printf\("%s View %s from the Bridge/);
assert.match(speaker, /Wake chime %u played at/);
assert.match(out, /bool testWakeChime\(uint8_t chime\) \{[\s\S]{0,200}if \(panelWake\(\)\) \{[\s\S]{0,120}send_chime\(chime, 1, 1\.0f, kRoleWake\)/);
assert.match(speaker, /setAssistPublic\(assist::PublicState::Wake, assist::ErrorCode::None\);\n(?:\s*\/\/[^\n]*\n)*\s+g_wake_words_heard\.fetch_add\(1\);/);
assert.ok(speaker.indexOf('std::atomic<uint32_t> g_wake_words_heard{0};') < globalsEnd, 'the counter on every board');
// The Bridge's Assist start no longer cuts the wake chime off (it bumps
// g_stop_generation right after the word); only the card's tap stops it.
assert.match(speaker, /renderChime\(static_cast<uint16_t>\(wake_chime \| \(1u << 8\)\), g_wake_chime_stop\.load\(\), &g_wake_chime_stop\);/);
assert.match(speaker, /g_capture_generation\.fetch_add\(1\);\n\s+g_wake_chime_stop\.fetch_add\(1\);\n\s+notifyWorker\(kNotifyAssist\);/);
// A finished chime plays out of the DMA buffers before the amplifier goes off.
assert.match(speaker, /if \(finished\) writeSilence\(queuedOutputMs\(\)\);\n\s+closeOutput\(\);/);
assert.match(speaker, /g_wake_chime\.store\(timer_chime::spec\(chime\) \? chime : kNoWakeChime\);/);
const audioTest = read('src/web/server/handlers/web_admin_audio.cpp');
assert.match(audioTest, /if \(target == "lower"\) \{\n\s+if \(!audio_out::testDuck\(\)\) \{/);
const i18n = read('src/core/i18n/i18n.cpp');
for (const [table, words] of [['kStringsDe', ['"Assist-Antwort",', '"Aktivierungswort:",', '"Aus",', '"Absenken",', '"Töne",', '"Stärke:",', '"Testen",', '"Zweiklang",', '"Ping",', '"Dreiklang",', '"Aktivierungswort",']],
  ['kStringsEn', ['"Assist answer",', '"Wake word:",', '"Off",', '"Lower music",', '"Sounds",', '"Amount:",', '"Test",', '"Two tones",', '"Ping",', '"Three tones",', '"Wake word",']]]) {
  const start = i18n.indexOf(`static const Strings ${table} = {`);
  // The timer's two rows (user 2026-12-13) and the Display page's Advanced
  // group (2026-12-16) follow them, then its Night mode (#75).
  const tail = i18n.slice(start, i18n.indexOf('\n};', start)).trimEnd().split('\n').slice(-23, -12).map((l) => l.trim());
  assert.deepEqual(tail, words, table);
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
