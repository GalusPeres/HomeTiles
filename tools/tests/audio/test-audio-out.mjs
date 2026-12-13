// Settings page "Audio" (audio_out.h, user 2026-12-12): the speakers the
// panel's sounds play on. The panel's own speaker and Home Assistant media
// players; every sound goes there (the message sound, the timer alarm, the
// Listen button), and the Bridge gets the list on {base}/stat/sound.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

// --- Wiring (no compiler needed) -------------------------------------------
const ino = read('HomeTiles.ino');
assert.match(ino, /speaker::begin\(\);[\s\S]{0,200}audio_out::begin\(\);/, 'the list loads after the speaker');
assert.equal((ino.match(/audio_out::service\(\);/g) || []).length, 2, 'awake and sleep loop send the list');

const topics = read('src/network/mqtt/mqtt_topics.cpp');
assert.match(topics, /\{TopicKey::SOUND_STAT, TopicDomain::State, "sound"\}/);

// Every sound plays on the page's speakers, also without a speaker of the
// panel's own (the ESP32-S3 boards).
const messages = read('src/ui/status/message_settings.cpp');
assert.match(messages, /void chime\(const Settings& s, int8_t own\) \{\n\s+if \(!s\.sound \|\| !audio_out::anyOutput\(\)/);
// Every speaker plays the message sound at its own volume (user 2026-12-12:
// the Notifications page has no volume of its own any more).
assert.match(messages, /audio_out::playChime\(id, 1, 1\.0f\);/);
assert.match(messages, /bool preview\([^)]*\) \{\n\s+if \(!audio_out::anyOutput\(\)[\s\S]*?return audio_out::playChime\(chime, 1, 1\.0f\);/);
assert.doesNotMatch(read('src/web/server/render/web_admin_html.cpp'), /id="notifyVolume"/);
assert.doesNotMatch(messages, /speaker::playChime/, 'no message sound bypasses the speaker list');
const timers = read('src/ui/timers/timer_ui.cpp');
// A timer plays at each speaker's volume times its boost (user 2026-12-13).
assert.match(timers, /audio_out::playChime\(sound, 2, 1\.0f, voice_timers::boostPercent\(\)\)/);
assert.doesNotMatch(timers, /speaker::playChime/, 'the timer alarm plays on the speaker list');
const notifyHandler = read('src/web/server/handlers/web_admin_notifications.cpp');
assert.match(notifyHandler, /"speaker\\":";\n\s+json \+= audio_out::anyOutput\(\)/,
             'the Notifications page offers its sound once any speaker plays');

// The module: the panel's part plays here, the media players through the
// Bridge; the list goes on connect and after each change.
const module = read('src/audio/audio_out.cpp');
// One list with three switches (user 2026-12-12): message sounds on the
// message speakers, each at its own volume; the Bridge hears of every chime
// so it can lower the lowering speakers; a stored list without switches
// keeps every switch on.
assert.match(module, /bool playChime\([^)]*\) \{\n(?:[^\n]*\n){2}\s+bool played = false;\n\s+if \(panelPlays\(\)\) played = play_on_panel\(chime, repeats, factor \* boost \/ 100\.0f\);\n\s+if \(send_chime\(chime, repeats, factor, kRoleNotify, boost\)/);
assert.match(module, /buildChimeRequest\(chime, repeats, percentOf\(factor\), timer_chime::kChimeCount, role, boost,\n\s+request, sizeof\(request\)\)/);
// A boost may take the panel's volume above 1: it is capped at full volume.
assert.match(module, /const float volume = speaker::volume\(\) \* \(factor < 0\.0f \? 0\.0f : factor\);\n\s+return speaker::playChime\(chime, repeats, volume > 1\.0f \? 1\.0f : volume\);/);
assert.match(module, /uint8_t out = kAllRoles;/);
assert.match(module, /bool panelPlays\(\) \{ return panelAvailable\(\) && get\(\)\.panel && \(get\(\)\.panel_roles & kRoleNotify\); \}/);
assert.match(module, /bool panelAssist\(\) \{ return panelAvailable\(\) && get\(\)\.panel && \(get\(\)\.panel_roles & kRoleAssist\); \}/);
assert.match(module, /bool panelAvailable\(\) \{ return speaker::supported\(\); \}/);
assert.match(module, /if \(connected && !g_connected\) \{\n\s+g_sync_pending = true;/);
assert.match(module, /\/\/ The Bridge gets the new list at once\.\n\s+g_sync_pending = true;/);
assert.match(module, /if \(stored && panel_volume >= 0 && panelAvailable\(\)\) speaker::setVolume\(panel_volume \/ 100\.0f\);/,
             "This panel's volume is the panel's own");
assert.match(module, /constexpr const char\* kFile = "\/_audio\.json";/);

// Web Admin: the settings list's entry, the page, its picker and its routes.
const html = read('src/web/server/render/web_admin_html.cpp');
assert.match(html, /appendSettingsNavItem\(html, "audio", "#5C6BC0", "volume-high", tr\.audio_title, audio_out::summary\(tr\)\);/);
assert.match(html, /<section class="settings-page" data-settings-page="audio">/);
assert.match(html, /<input type="hidden" id="audioAddSpeaker" data-entity-picker="media" data-entity-empty="/,
             'media players come from the shared entity picker');
const server = read('src/web/server/web_admin.cpp');
assert.match(server, /server\.on\("\/api\/audio", HTTP_GET,/);
assert.match(server, /server\.on\("\/api\/audio", HTTP_POST,\n\s+guarded\(withStorageHold\(/);
assert.match(server, /server\.on\("\/api\/audio\/test", HTTP_POST,/);
const bundle = JSON.parse(read('src/web/admin/bundle.json')).sources;
assert.equal(bundle.indexOf('src/web/admin/settings/audio.js'),
             bundle.indexOf('src/web/admin/settings/notifications.js') + 1);
assert.match(read('src/web/admin/settings/pages.js'),
             /if \(activeSettingsPage === 'audio'\) window\.setTimeout\(initAudio, 0\);/);
const page = read('src/web/admin/settings/audio.js');
for (const key of ['audioThisPanel', 'audioPanelShort', 'audioNone', 'audioListen', 'audioVolume',
                   'notifyRemove']) {
  assert.match(page, new RegExp(`t\\('${key}'\\)`), `${key} comes from the central translations`);
}
const scripts = read('src/web/server/render/web_admin_scripts.cpp');
for (const key of ['audioThisPanel', 'audioPanelShort', 'audioNone', 'audioListen', 'audioVolume', 'audioRoleNotify',
                   'audioRoleAssist', 'audioRoleDuck']) {
  assert.match(scripts, new RegExp(`appendJsEntry\\("${key}", tr\\.`), `${key} is exported to the page`);
}
assert.match(page, /if \(audioState\.panel_available\) \{\n\s+body\.panel_volume = audioState\.panel_volume;/);
assert.match(page, /const AUDIO_ENTITY = \/\^media_player\\\.\[a-z0-9_\]\+\$\/;/);

// The panel's highest volume (#182): the board's own limit until the Audio
// page sets one, stored, and every sound follows it.
const speakerSource = read('src/audio/speaker.cpp');
assert.match(speakerSource, /limitedVolumeRegister\(override \? g_volume_override : g_volume\.load\(\),\n\s+limit_pct \? limit_pct \/ 100\.0f : speaker_board::kVolumeLimit\);/);
assert.match(speakerSource, /prefs\.putUChar\(kPrefsVolumeLimitKey, g_volume_limit_pct\.load\(\)\);/);
assert.match(speakerSource, /g_volume_limit_pct\.store\(limit >= kMinVolumeLimitPercent && limit <= 100 \? limit : 0\);/);
assert.match(speakerSource, /if \(g_volume_limit_pct\.exchange\(percent\) == percent\) return;[\s\S]{0,200}notifyWorker\(kNotifyVolume\);/);
assert.match(module, /if \(stored && panel_limit >= 0 && panelAvailable\(\)\) speaker::setVolumeLimitPercent/);
assert.match(module, /read_int\(object\["panel_limit"\], speaker::kMinVolumeLimitPercent, 100, &limit\)/);
assert.match(html, /if \(audio_out::panelAvailable\(\)\) \{\n\s+html \+= R"html\(\n<div class="settings-section" id="audioPanelSpeaker">/);
assert.match(html, /<input type="range" id="audioLimit" min="20" max="100"/);
assert.match(page, /audioEl\('audioLimitListen'\)\?\.addEventListener\('click', \(\) => testAudio\('panel', 100\)\);/,
             'Listen plays the loudest the panel plays now');

// --- Host program: the request builders -------------------------------------
function findCompiler() {
  for (const candidate of [process.env.CXX, 'clang++', 'g++', 'c++'].filter(Boolean)) {
    const check = spawnSync(candidate, ['--version'], {encoding: 'utf8'});
    if (!check.error && check.status === 0) return candidate;
  }
  return null;
}
const compiler = findCompiler();
if (!compiler) {
  console.log('SKIP: audio_out contract program needs a host C++ compiler');
  process.exit(0);
}
const out = path.join(root, 'build/tests/audio-out');
fs.mkdirSync(out, {recursive: true});
const cpp = path.join(out, 'contract.cpp');
const exe = path.join(out, process.platform === 'win32' ? 'contract.exe' : 'contract');
fs.writeFileSync(cpp, String.raw`
#include "src/audio/audio_out_contract.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace audio_out;
int main() {
  assert(validEntity("media_player.living_room"));
  assert(validEntity("media_player.sonos_2"));
  assert(!validEntity("media_player."));
  assert(!validEntity("light.kitchen"));
  assert(!validEntity("media_player.Living"));
  assert(!validEntity("media_player.a\"b"));
  assert(!validEntity(nullptr));
  char longId[120];
  memset(longId, 'a', sizeof(longId));
  memcpy(longId, "media_player.", 13);
  longId[kEntityBytes] = '\0';
  assert(!validEntity(longId));

  char name[kNameBytes];
  assert(copyName("Wohnzimmer", name) && strcmp(name, "Wohnzimmer") == 0);
  assert(!copyName("", name));
  // 70 two-byte characters are cut at a whole character.
  char umlauts[150] = {};
  for (int i = 0; i < 70; ++i) { umlauts[2 * i] = '\xC3'; umlauts[2 * i + 1] = '\xBC'; }
  assert(copyName(umlauts, name));
  assert(strlen(name) == 62);

  Speaker speakers[2] = {};
  memcpy(speakers[0].entity, "media_player.living_room", sizeof("media_player.living_room"));
  speakers[0].volume = 40;
  speakers[0].roles = kAllRoles;
  memcpy(speakers[1].entity, "media_player.kitchen", sizeof("media_player.kitchen"));
  speakers[1].volume = 100;
  speakers[1].roles = kRoleAssist;
  char request[kRequestBytes];
  size_t length = buildSpeakersRequest(true, kRoleNotify | kRoleDuck, speakers, 2, kDefaultDuck, request,
                                       sizeof(request));
  assert(length == strlen(request));
  std::printf("%s\n", request);
  length = buildSpeakersRequest(false, kAllRoles, speakers, 0, 100, request, sizeof(request));
  std::printf("%s\n", request);
  speakers[1].volume = 101;
  assert(buildSpeakersRequest(true, kAllRoles, speakers, 2, 30, request, sizeof(request)) == 0);
  speakers[1].volume = 100;
  assert(buildSpeakersRequest(true, kAllRoles, speakers, 2, 101, request, sizeof(request)) == 0);
  assert(buildSpeakersRequest(true, kAllRoles, speakers, kMaxSpeakers + 1, 30, request, sizeof(request)) == 0);
  assert(buildSpeakersRequest(true, kAllRoles, speakers, 1, 30, request, 20) == 0);

  length = buildChimeRequest(3, 2, 75, 5, kRoleNotify, kNoBoost, request, sizeof(request));
  assert(length);
  std::printf("%s\n", request);
  // The wake word's sound: its own switch, "assist" on the wire (user 2026-12-13).
  length = buildChimeRequest(0, 1, 100, 5, kRoleWake, kNoBoost, request, sizeof(request));
  assert(length);
  std::printf("%s\n", request);
  // A timer: louder by its boost (user 2026-12-13), an extra key older
  // Bridges ignore.
  length = buildChimeRequest(1, 2, 100, 5, kRoleNotify, 150, request, sizeof(request));
  assert(length);
  std::printf("%s\n", request);
  assert(buildChimeRequest(1, 2, 100, 5, kRoleNotify, kMaxBoost, request, sizeof(request)));
  assert(buildChimeRequest(1, 2, 100, 5, kRoleNotify, kNoBoost - 1, request, sizeof(request)) == 0);
  assert(buildChimeRequest(1, 2, 100, 5, kRoleNotify, kMaxBoost + 1, request, sizeof(request)) == 0);
  assert(buildChimeRequest(5, 1, 50, 5, kRoleNotify, kNoBoost, request, sizeof(request)) == 0);
  assert(buildChimeRequest(1, 0, 50, 5, kRoleNotify, kNoBoost, request, sizeof(request)) == 0);
  assert(buildChimeRequest(1, kMaxRepeats + 1, 50, 5, kRoleNotify, kNoBoost, request, sizeof(request)) == 0);
  assert(buildChimeRequest(1, 1, 101, 5, kRoleNotify, kNoBoost, request, sizeof(request)) == 0);
  assert(buildChimeRequest(1, 1, 50, 5, kRoleDuck, kNoBoost, request, sizeof(request)) == 0);
  assert(buildChimeRequest(1, 1, 50, 5, kRoleAssist, kNoBoost, request, sizeof(request)) == 0);
  // The longest list fits the request and the Bridge's 1024 bytes.
  {
    Speaker longest[kMaxSpeakers] = {};
    for (size_t i = 0; i < kMaxSpeakers; ++i) {
      memset(longest[i].entity, 'a', kEntityBytes - 1);
      memcpy(longest[i].entity, "media_player.", 13);
      longest[i].entity[kEntityBytes - 2] = static_cast<char>('0' + i);
      longest[i].volume = 100;
      longest[i].roles = 0;
    }
    const size_t full = buildSpeakersRequest(true, 0, longest, kMaxSpeakers, 100, request, sizeof(request));
    assert(full > 0 && full <= 1024);
  }

  length = buildDuckTestRequest(request, sizeof(request));
  assert(length);
  std::printf("%s\n", request);

  length = buildTestRequest("media_player.living_room", 40, request, sizeof(request));
  assert(length);
  std::printf("%s\n", request);
  assert(buildTestRequest("panel", 40, request, sizeof(request)) == 0);

  assert(percentOf(-1.0f) == 0 && percentOf(0.0f) == 0 && percentOf(0.6f) == 60 && percentOf(0.755f) == 76 &&
         percentOf(2.0f) == 100);
  return 0;
}
`);
const build = spawnSync(compiler, ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-I', root, cpp, '-o', exe],
                        {encoding: 'utf8'});
assert.equal(build.status, 0, `contract did not compile:\n${build.stdout}${build.stderr}`);
const run = spawnSync(exe, [], {encoding: 'utf8'});
assert.equal(run.status, 0, `contract failed:\n${run.stdout}${run.stderr}`);
assert.deepEqual(run.stdout.trim().split(/\r?\n/), [
  '{"v":1,"op":"speakers","panel":true,"panel_notify":true,"panel_assist":false,"panel_lower":true,' +
    '"panel_wake":false,"duck":30,"speakers":[{"entity":"media_player.living_room","volume":40,"notify":true,' +
    '"assist":true,"lower":true,"wake":true},{"entity":"media_player.kitchen","volume":100,"notify":false,' +
    '"assist":true,"lower":false,"wake":false}]}',
  '{"v":1,"op":"speakers","panel":false,"panel_notify":false,"panel_assist":false,"panel_lower":false,' +
    '"panel_wake":false,"duck":100,' +
    '"speakers":[]}',
  '{"v":1,"op":"chime","chime":3,"repeats":2,"volume":75,"role":"notify"}',
  '{"v":1,"op":"chime","chime":0,"repeats":1,"volume":100,"role":"assist"}',
  '{"v":1,"op":"chime","chime":1,"repeats":2,"volume":100,"role":"notify","boost":150}',
  '{"v":1,"op":"duck_test"}',
  '{"v":1,"op":"test","entity":"media_player.living_room","volume":40}',
]);

console.log('Audio page: speakers, routed sounds, Bridge requests');
