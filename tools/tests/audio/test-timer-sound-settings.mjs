#!/usr/bin/env node
// The timer's sound and volume on the Audio page (user 2026-12-13): the
// panel keeps them instead of Home Assistant's Timer sound and Timer volume.
// The volume is a boost on each speaker's own volume (100..200 %, default
// 150 %), so a timer is never quieter than the other sounds; the Bridge
// lists the user's own sounds for the page and plays the chosen one.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {extractFunction, readRepoFile, repoRoot} from '../../lib/admin-source.mjs';

const read = (file) => readRepoFile(file);

// --- Wiring (no compiler needed) -------------------------------------------
const module = read('src/audio/audio_out.cpp');
assert.match(module, /s->timer_sound = voice_timer::kDefaultSound;\n\s+s->timer_boost = voice_timer::kDefaultBoostPercent;/,
             'defaults: the first chime at 150 %');
assert.match(module, /out \+= ",\\"timer_sound\\":";[\s\S]*?out \+= ",\\"timer_file\\":";[\s\S]*?out \+= ",\\"timer_boost\\":";/,
             'the stored settings carry the timer sound, file and boost');
assert.match(module, /read_int\(object\["timer_boost"\], voice_timer::kMinBoostPercent, voice_timer::kMaxBoostPercent, &boost\)/,
             'a boost outside 100..200 is refused');
assert.match(module, /if \(sound == voice_timer::kSoundBridge && voice_timer::validFileName\(file\)\)/,
             'an own sound needs a valid file name');
assert.match(module, /static Settings fallback = \[\] \{\n\s+Settings s;\n\s+defaults\(&s\);/,
             'the fallback settings take every default, the new fields too');
assert.match(module, /bool testTimer\(\) \{[\s\S]*?return playChime\(sound, 1, 1\.0f, voice_timers::boostPercent\(\)\);/);

const timers = read('src/ui/timers/voice_timers.cpp');
assert.match(timers, /case voice_timer::Op::Sound:\n\s+\/\/ A Bridge before 0\.9\.11b13: the Audio page keeps the sound now\./,
             'Home Assistant\'s old Timer sound is ignored');
assert.doesNotMatch(timers, /g_volume_percent|parseSoundVolume/, 'no Timer volume from Home Assistant any more');
assert.match(timers, /uint8_t sound\(\) \{\n\s+const audio_out::Settings& settings = audio_out::get\(\);[\s\S]*?return voice_timer::kDefaultSound;\n\}/,
             'an own sound the Bridge does not list rings with the default chime');
assert.match(timers, /voice_timer::buildPlaySound\(id, soundFile\(\), boostPercent\(\), payload, sizeof\(payload\)\)/);

const ui = read('src/ui/timers/timer_ui.cpp');
assert.match(ui, /const bool silent = sound == voice_timer::kSoundOff;/, 'only Off is silent');
assert.match(ui, /voice_timers::requestPlaySound\(g_ring\.timers\[0\]\.id\);/);

assert.match(read('src/network/bridge/ha_bridge_config.cpp'), /json \+= ",\\"timer_settings\\":true";/,
             'the Bridge learns that the panel keeps the timer settings');

const handler = read('src/web/server/handlers/web_admin_audio.cpp');
assert.match(handler, /\} else \{\n(?:\s*\/\/[^\n]*\n)+\s+voice_timers::requestFiles\(\);\n\s+\}/,
             'opening the page asks the Bridge for the own sounds');
assert.match(handler, /if \(target == "timer_sound"\) \{\n\s+if \(!audio_out::testTimer\(\)\)/);

// The page (build/design-mockups/audio-page-5): Timer and Timer volume rows
// in the Tones section, labels from the central translations.
const html = read('src/web/server/render/web_admin_html.cpp');
assert.match(html, /for="audioTimerSound"><i class="mdi mdi-timer-outline audio-label-icon"><\/i>\)html";\n\s+appendHtmlEscaped\(html, tr\.audio_timer\);/);
assert.match(html, /<select id="audioTimerSound"><option value="off">\)html";\n\s+appendHtmlEscaped\(html, tr\.audio_sound_off\);/);
for (const [id, field] of [['rising_three', 'notify_chime_rising'], ['kitchen_beep', 'notify_chime_kitchen'],
                           ['soft_bell', 'notify_chime_bell'], ['marimba', 'notify_chime_marimba'],
                           ['westminster', 'notify_chime_westminster']]) {
  assert.match(html, new RegExp(`<option value="${id}">\\)html";\\n\\s+appendHtmlEscaped\\(html, tr\\.${field}\\);`),
               `the built-in sound ${id} with its translated name`);
}
assert.match(html, /for="audioTimerBoost"><i class="mdi mdi-volume-high audio-label-icon"><\/i>\)html";\n\s+appendHtmlEscaped\(html, tr\.audio_timer_volume\);/);
assert.match(html, /<input type="range" id="audioTimerBoost" min="100" max="200" step="10" value="150">/);
assert.match(html, /class="btn btn-secondary audio-field-btn audio-field-gap" type="button" tabindex="-1" aria-hidden="true">/,
             'the value stays in the column of the other values');

const page = read('src/web/admin/settings/audio.js');
assert.match(page, /timer_sound: String\(s\.timer_sound \|\| 'rising_three'\),\n\s+timer_file: String\(s\.timer_file \|\| ''\),\n\s+timer_boost: /,
             'every save carries the timer settings');
assert.match(page, /if \(value\.startsWith\(AUDIO_TIMER_FILE\)\) \{\n\s+audioState\.settings\.timer_sound = 'bridge';/);
assert.match(page, /audioEl\('audioTimerListen'\)\?\.addEventListener\('click', \(\) => \{\n\s+if \(audioEl\('audioTimerSound'\)\?\.value !== 'off'\) testAudio\('timer_sound', 0\);/);
assert.match(page, /setTimeout\(loadAudio, 1500\);/, 'the page reads the Bridge\'s list once it arrived');

// Every language has both labels, each a settings label with its colon
// (French with a no-break space before it).
const header = read('src/core/i18n/i18n.h');
const fields = [...header.matchAll(/^\s+const char\* (\w+);/gm)].map((match) => match[1]);
const timerIndex = fields.indexOf('audio_timer');
assert.ok(timerIndex > 0 && fields[timerIndex + 1] === 'audio_timer_volume', 'both fields in the schema');
const i18n = read('src/core/i18n/i18n.cpp');
const tables = [...i18n.matchAll(/static const Strings (kStrings\w+) = \{\n([\s\S]*?)\n\};/g)];
assert.equal(tables.length, 9, 'nine languages');
for (const [, name, body] of tables) {
  const values = [...body.matchAll(/^\s+"((?:[^"\\]|\\.)*)",?\s*(?:\/\/.*)?$/gm)].map((match) => match[1]);
  // Counted from the table's end: the Display page's Advanced texts follow
  // them (2026-12-16), then its Night mode's (#75).
  const later = fields.indexOf('settings_night_after') - timerIndex - 1;
  const timer = values[values.length - 2 - later];
  const volume = values[values.length - 1 - later];
  for (const text of [timer, volume]) {
    assert.ok(text && text.length > 2, `${name}: a timer label`);
    if (name === 'kStringsFr') assert.ok(text.endsWith(' :'), `${name}: "${text}" keeps the French colon`);
    else assert.ok(text.endsWith(':') && !text.endsWith(' :'), `${name}: "${text}" ends with its colon`);
  }
}
const de = tables.find(([, name]) => name === 'kStringsDe')[2];
assert.match(de, /"Timer:",\n\s+"Timer-Lautstärke:",\n\s+"Erweitert",\n\s+"Popup schließen",\n/);

// --- The page's own code: the Timer list with the Bridge's sounds ----------
{
  const renderAudioTimer = extractFunction('renderAudioTimer');
  class Option {
    constructor() { this.value = ''; this.textContent = ''; this.dataset = {}; this.parent = null; }
    remove() { this.parent.options = this.parent.options.filter((option) => option !== this); }
  }
  class Select {
    constructor(values) {
      this.options = values.map((value) => Object.assign(new Option(), {value, textContent: value, parent: this}));
      this.selectedIndex = 0;
    }
    querySelectorAll(selector) {
      assert.equal(selector, 'option[data-audio-file]');
      return this.options.filter((option) => option.dataset.audioFile);
    }
    appendChild(option) { option.parent = this; this.options.push(option); }
    get value() { return this.options[this.selectedIndex]?.value ?? ''; }
    set value(next) { this.selectedIndex = this.options.findIndex((option) => option.value === next); }
  }
  const run = (settings, files) => {
    const select = new Select(['off', 'rising_three', 'kitchen_beep', 'soft_bell', 'marimba', 'westminster']);
    const boost = {value: ''};
    const label = {textContent: ''};
    const elements = {audioTimerSound: select, audioTimerBoost: boost, audioTimerBoostValue: label};
    const state = {settings, timer_files: files};
    const render = new Function('audioEl', 'audioState', 'document', 'AUDIO_TIMER_FILE', 'AUDIO_TIMER_BOOST_DEFAULT',
                                `${renderAudioTimer}; return renderAudioTimer;`)(
      (id) => elements[id], state, {createElement: () => new Option()}, 'file:', 150);
    render();
    return {select, boost, label};
  };
  // Built-in sound, the Bridge's two own sounds listed after them.
  let view = run({timer_sound: 'marimba', timer_file: '', timer_boost: 170}, ['gong.mp3', 'Glocke.wav']);
  assert.deepEqual(view.select.options.map((option) => option.value),
                   ['off', 'rising_three', 'kitchen_beep', 'soft_bell', 'marimba', 'westminster',
                    'file:gong.mp3', 'file:Glocke.wav']);
  assert.equal(view.select.value, 'marimba');
  assert.equal(view.boost.value, '170');
  assert.equal(view.label.textContent, '170 %');
  // An own sound is selected; a chosen one the Bridge does not list stays shown.
  view = run({timer_sound: 'bridge', timer_file: 'gong.mp3'}, ['gong.mp3']);
  assert.equal(view.select.value, 'file:gong.mp3');
  assert.equal(view.boost.value, '150', 'the default boost');
  view = run({timer_sound: 'bridge', timer_file: 'alt.mp3'}, []);
  assert.equal(view.select.value, 'file:alt.mp3');
  // An unknown id shows the default chime.
  view = run({timer_sound: 'loud'}, []);
  assert.equal(view.select.value, 'rising_three');
}

// --- Contract program ---------------------------------------------------------
function findCompiler() {
  for (const candidate of [process.env.CXX, 'clang++', 'g++', 'c++'].filter(Boolean)) {
    const probe = spawnSync(candidate, ['--version'], {encoding: 'utf8'});
    if (probe.status === 0) return candidate;
  }
  return null;
}
const compiler = findCompiler();
if (!compiler) {
  console.log('SKIP: timer sound contract program needs a host C++ compiler');
  process.exit(0);
}
const work = path.join(repoRoot, 'build', 'tests', 'timer-sound-settings');
fs.mkdirSync(work, {recursive: true});
const cpp = path.join(work, 'contract.cpp');
const exe = path.join(work, process.platform === 'win32' ? 'contract.exe' : 'contract');
fs.writeFileSync(cpp, String.raw`
#include "src/audio/voice_timer_contract.h"
#include <cassert>
#include <cstring>
#include <string>
using namespace voice_timer;
int main() {
  assert(opOf("{\"v\":1,\"op\":\"timer_files\",\"files\":[]}", 37) == Op::Files);

  // File names as the Bridge accepts them.
  assert(validFileName("gong.mp3") && validFileName("Glocke.WAV") && validFileName("a b.flac"));
  assert(validFileName("Gl\xC3\xB6" "ckchen.m4a"));
  assert(!validFileName("") && !validFileName(".hidden.mp3") && !validFileName("sounds/gong.mp3"));
  assert(!validFileName("..\\gong.mp3") && !validFileName("gong.txt") && !validFileName(".mp3"));
  assert(!validFileName("tab\there.mp3") && !validFileName(nullptr));
  {
    std::string longest(kFileBytes - 5, 'a');
    assert(validFileName((longest + ".mp3").c_str()));
    assert(!validFileName((longest + "a.mp3").c_str()));
  }

  // The Bridge's list: valid names only, escapes undone, at most kMaxFiles.
  char files[kMaxFiles][kFileBytes];
  uint8_t count = 0;
  const char* list = "{\"v\":1,\"op\":\"timer_files\",\"files\":[\"gong.mp3\", \"Say \\\"hi\\\".wav\",\"x/y.mp3\",\"notes.txt\"]}";
  assert(parseFiles(list, strlen(list), files, &count));
  assert(count == 2 && std::string(files[0]) == "gong.mp3" && std::string(files[1]) == "Say \"hi\".wav");
  assert(!parseFiles("{\"op\":\"timer_files\"}", 20, files, &count) && count == 0);
  {
    std::string many = "{\"files\":[";
    for (int i = 0; i < 20; ++i) many += std::string(i ? "," : "") + "\"s" + std::to_string(i) + ".mp3\"";
    many += "]}";
    assert(parseFiles(many.c_str(), many.size(), files, &count) && count == kMaxFiles);
    assert(std::string(files[kMaxFiles - 1]) == "s15.mp3");
  }

  // The panel's requests.
  char out[256];
  assert(buildPlaySound("A1", "gong.mp3", 150, out, sizeof(out)) &&
         std::string(out) == "{\"v\":1,\"op\":\"play_sound\",\"id\":\"A1\",\"file\":\"gong.mp3\",\"boost\":150}");
  assert(buildPlaySound(kListenId, "Say \"hi\".wav", 200, out, sizeof(out)) &&
         std::string(out) == "{\"v\":1,\"op\":\"play_sound\",\"id\":\"listen\",\"file\":\"Say \\\"hi\\\".wav\",\"boost\":200}");
  assert(buildPlaySound("A1", "gong.mp3", 99, out, sizeof(out)) == 0);
  assert(buildPlaySound("A1", "gong.mp3", 201, out, sizeof(out)) == 0);
  assert(buildPlaySound("A1", "../gong.mp3", 150, out, sizeof(out)) == 0);
  assert(buildPlaySound("A-1", "gong.mp3", 150, out, sizeof(out)) == 0);
  {
    // The longest request fits the Bridge's 256 bytes.
    // A name of quotes doubles when escaped.
    std::string id(kMaxIdChars, 'A');
    std::string quotes(kFileBytes - 5, '"');
    const size_t length = buildPlaySound(id.c_str(), (quotes + ".mp3").c_str(), 200, out, sizeof(out));
    assert(length > 0 && length < 256);
  }
  assert(buildFilesRequest(out, sizeof(out)) && std::string(out) == "{\"v\":1,\"op\":\"files\"}");
  assert(kDefaultBoostPercent == 150 && kMinBoostPercent == 100 && kMaxBoostPercent == 200);
  return 0;
}
`);
const build = spawnSync(compiler, ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-I', repoRoot, cpp, '-o', exe],
                        {encoding: 'utf8'});
assert.equal(build.status, 0, `contract did not compile:\n${build.stdout}${build.stderr}`);
const run = spawnSync(exe, [], {encoding: 'utf8'});
assert.equal(run.status, 0, `contract failed:\n${run.stdout}${run.stderr}`);

console.log('Timer sound settings: Audio page, boost, own sounds, requests');
