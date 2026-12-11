// A Camera tile's entries (src/types/camera/camera_entries.h): the record keeps
// only what names something, every kind becomes one entity id, and the panel and
// the Web Admin build the same id, or the tile would lose its shown entry on save.
// Runs the pure core on the host and the delivered browser functions in a VM.
import assert from 'node:assert/strict';
import vm from 'node:vm';

import {extractDeliveredFunction, readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const CASES = [
  ['h', 'camera.terrasse'],
  ['h', 'image.wetterkarte'],
  ['h', 'sensor.nope'],
  ['h', 'camera.Bad Name'],
  ['r', 'zone.home'],
  ['r', 'zone.arbeit'],
  ['r', 'zone.' + 'a'.repeat(50)],
  ['r', 'geo:46.0664,11.1242'],
  ['r', 'geo:-33.8688,151.2093'],
  ['r', 'geo:95,10'],
  ['r', 'zone.Bad'],
  ['c', 'geo:47.58,12.17'],
  ['c', 'geo:-0.004,-0.005'],
  ['c', 'nothing'],
  ['w', 'https://www.bergfex.at/abtenau/webcams/c1679/'],
  ['w', 'https://images.bergfex.at/webcams/?id=62&format=4'],
  ['w', 'https://example.org/ü.jpg'],
  ['w', 'http://example.org/a.jpg'],
  ['w', 'https://exa mple.org/a.jpg'],
  ['w', 'https://' + 'x'.repeat(400)],
  ['q', 'camera.x'],
];

const harness = String.raw`
#include <cassert>
#include <cstdio>
#include <string>
#include "src/types/camera/camera_entries.h"

using namespace camera_entries;

int main() {
  static const struct { char kind; const char* value; } cases[] = {
` + CASES.map(([kind, value]) => `    {'${kind}', ${JSON.stringify(value)}},`).join('\n') + String.raw`
  };
  for (const auto& item : cases) std::printf("id %s\n", entity_of(item.kind, item.value).c_str());

  // What names nothing goes, each entity once, at most kMaxEntries.
  const std::string record =
      "h\tcamera.a\tOwn\tcctv\tName A\tcamera.a\n"
      "q\tcamera.b\n"
      "h\tsensor.c\n"
      "h\tcamera.a\tTwice\n"
      "r\tzone.home\t\t\tZuhause\tHome Assistant\n"
      "w\thttps://example.org/a.jpg\n";
  const std::vector<Entry> entries = parse(record.c_str());
  assert(entries.size() == 3);
  assert(entries[0].title == "Own" && entries[0].icon == "cctv" && entries[0].name == "Name A");
  assert(entries[1].entity == "camera.ht_radar_home");
  assert(entries[2].kind == kWebcam && entries[2].title.empty());
  assert(index_of(entries, "camera.ht_radar_home") == 1);
  assert(index_of(entries, "camera.gone") == 0);
  const std::string normalized = normalize(record.c_str());
  assert(normalized.find("sensor") == std::string::npos && normalized.find("Twice") == std::string::npos);
  assert(normalize(normalized.c_str()) == normalized);
  assert(normalize("").empty() && parse(nullptr).empty());
  std::string many;
  for (int i = 0; i < 12; ++i) many += "h\tcamera.c" + std::to_string(i) + "\n";
  assert(parse(many.c_str()).size() == kMaxEntries);
  // A record never outgrows its file, also with the longest addresses.
  std::string long_lines;
  for (int i = 0; i < 8; ++i) {
    long_lines += "w\thttps://example.org/" + std::string(370, 'a' + i) + "\t" + std::string(64, 't') + "\t" +
                  std::string(48, 'i') + "\t" + std::string(64, 'n') + "\t" + std::string(64, 'l') + "\n";
  }
  assert(normalize(long_lines.c_str()).size() <= kMaxRecord);
  // The entry's popup button (#178): a seventh field, written only when set,
  // so a record without one stays as before; only an entity id of a Button
  // tile's kinds is declared to the Bridge, an alias is released already.
  const std::vector<Entry> acted = parse("h\tcamera.a\t\t\t\t\tscene.tor_auf\nh\tcamera.b\t\t\t\t\t\nh\tcamera.c\tC\t\t\t\tbutton.klingel\textra");
  assert(acted.size() == 3 && acted[0].action == "scene.tor_auf" && acted[1].action.empty() && acted[2].action == "button.klingel");
  assert(normalize("h\tcamera.a\t\t\t\t\tscene.tor_auf\nh\tcamera.b") == "h\tcamera.a\t\t\t\t\tscene.tor_auf\nh\tcamera.b\t\t\t\t");
  assert(normalize(normalized.c_str()) == normalized && normalized.find("\t\t\t\t\t\t") == std::string::npos);
  for (const char* yes : {"scene.a", "script.b_1", "button.c", "input_button.d"}) assert(is_action_entity(yes));
  // Its own title and icon follow it, each only when given; without a button
  // they are not kept.
  const std::vector<Entry> titled = parse("h\tcamera.a\t\t\t\t\tscene.tor\tTor auf\tgate-open\nh\tcamera.b\t\t\t\t\t\tLost\tx");
  assert(titled[0].action_title == "Tor auf" && titled[0].action_icon == "gate-open");
  assert(titled[1].action.empty() && titled[1].action_title.empty() && titled[1].action_icon.empty());
  assert(normalize("h\tcamera.a\t\t\t\t\tscene.tor\tTor auf") == "h\tcamera.a\t\t\t\t\tscene.tor\tTor auf");
  assert(normalize("h\tcamera.a\t\t\t\t\tscene.tor\t\tgate-open") == "h\tcamera.a\t\t\t\t\tscene.tor\t\tgate-open");
  assert(normalize("h\tcamera.a\t\t\t\t\tscene.tor\t\t") == "h\tcamera.a\t\t\t\t\tscene.tor");
  for (const char* no : {"", "Tor auf", "switch.a", "scene.", "scene.A", "lock.door"}) assert(!is_action_entity(no));

  // A title is cut at a whole character.
  const std::vector<Entry> cut = parse(("h\tcamera.a\t" + std::string(63, 'x') + "\xC3\xBC").c_str());
  assert(cut[0].title.size() == 63);

  // The Bridge's declaration items (camera_sources.py clean_source).
  for (const Entry& entry : parse(
           "h\tcamera.a\n"
           "r\tzone.home\n"
           "r\tzone.arbeit\t\t\tArbeit\n"
           "r\tgeo:46.0664,11.1242\tGardasee\t\tTrento\n"
           "c\tgeo:47.58,-12.17\t\t\tOwn \"place\"\n"
           "w\thttps://example.org/a.jpg?x=1&y=2\t\t\texample.org\n")) {
    std::printf("src %s\n", source_json(entry).c_str());
  }
  return 0;
}
`;

const output = compileAndRun({label: 'Camera entries', harness});
const lines = output === null ? null : output.trim().split('\n');
if (lines) {
  const ids = lines.filter(line => line.startsWith('id')).map(line => line.slice(3));
  assert.equal(ids.length, CASES.length);
  assert.deepEqual(ids.slice(0, 14), ['camera.terrasse', 'image.wetterkarte', '', '', 'camera.ht_radar_home',
    'camera.ht_radar_zone_arbeit', ids[6], 'camera.ht_radar_4607_1112', 'camera.ht_radar_m3387_15121', '', '',
    'camera.ht_radar_4758_1217', ids[12], '']);
  assert.match(ids[6], /^camera\.ht_radar_zone_[0-9a-f]{8}$/, 'A long zone fits the Bridge\'s 48 characters');
  assert.match(ids[14], /^camera\.ht_cam_[0-9a-f]{8}$/);
  assert.deepEqual(ids.slice(17), ['', '', '', ''], 'Only https addresses');
  assert.deepEqual(lines.filter(line => line.startsWith('src')).map(line => line.slice(4)), [
    '',
    '{"id":"ht_radar_home"}',
    '{"id":"ht_radar_zone_arbeit","zone":"zone.arbeit","n":"Arbeit"}',
    '{"id":"ht_radar_4607_1112","lat":46.0664,"lon":11.1242,"n":"Gardasee"}',
    '{"id":"ht_radar_4758_m1217","lat":47.5800,"lon":-12.1700,"n":"Own \\"place\\""}',
    '{"id":"ht_cam_' + ids[14].slice(14).replace(/.*/, '') + lines.find(line => line.includes('ht_cam_') && line.startsWith('src')).match(/ht_cam_([0-9a-f]{8})/)[1] +
      '","url":"https://example.org/a.jpg?x=1&y=2","n":"example.org"}',
  ]);
  for (const line of lines.filter(item => item.startsWith('src') && item.length > 4)) JSON.parse(line.slice(4));

  // ---- The Web Admin's copy builds the same ids ----
  const context = {TextEncoder, Number, String, Math, CAMERA_PLACE_KINDS: ['r', 'c'], CAMERA_MAX_ENTRIES: 8};
  vm.runInNewContext(['cameraFnv1a', 'cameraHex', 'cameraCoordinates', 'cameraHundredths', 'cameraHttpsAddress',
    'cameraEntryEntity', 'cameraEntryField', 'cameraParseRecord', 'cameraValidRows', 'cameraRecordOf']
    .map(extractDeliveredFunction).join('\n'), context);
  CASES.forEach(([kind, value], index) => {
    assert.equal(context.cameraEntryEntity(kind, value), ids[index], `${kind} ${value}`);
  });
  const rows = [{kind: 'h', value: 'camera.a', title: 'Own', icon: 'cctv', name: 'Name A', line: 'camera.a'},
    {kind: 'h', value: '', title: '', icon: '', name: '', line: ''},
    {kind: 'w', value: 'https://example.org/a.jpg', title: '', icon: '', name: 'example.org', line: 'example.org'}];
  const record = context.cameraRecordOf(rows);
  assert.equal(record, 'h\tcamera.a\tOwn\tcctv\tName A\tcamera.a\nw\thttps://example.org/a.jpg\t\t\texample.org\texample.org',
    'An empty row is not saved');
  assert.equal(JSON.stringify(context.cameraParseRecord(record).map(row => row.value)),
    JSON.stringify(['camera.a', 'https://example.org/a.jpg']));
  assert.equal(context.cameraEntryField('x'.repeat(63) + 'ü', 64).length, 63, 'Cut at a whole character');
  // The button (#178) as the panel writes and reads it.
  const acted = context.cameraRecordOf([{kind: 'h', value: 'camera.a', title: '', icon: '', name: '', line: '', action: 'scene.tor_auf'},
    {kind: 'h', value: 'camera.b', title: '', icon: '', name: '', line: ''}]);
  assert.equal(acted, 'h\tcamera.a\t\t\t\t\tscene.tor_auf\nh\tcamera.b\t\t\t\t');
  assert.equal(JSON.stringify(context.cameraParseRecord(acted).map(row => row.action)), JSON.stringify(['scene.tor_auf', '']));
  const titled = context.cameraRecordOf([{kind: 'h', value: 'camera.a', title: '', icon: '', name: '', line: '', action: 'scene.tor',
    action_title: 'Tor auf', action_icon: 'gate-open'}, {kind: 'h', value: 'camera.b', title: '', icon: '', name: '', line: '',
    action: 'scene.x', action_title: '', action_icon: ''}]);
  assert.equal(titled, 'h\tcamera.a\t\t\t\t\tscene.tor\tTor auf\tgate-open\nh\tcamera.b\t\t\t\t\tscene.x');
  const back = context.cameraParseRecord(titled);
  assert.equal(JSON.stringify(back.map(row => [row.action_title, row.action_icon])), JSON.stringify([['Tor auf', 'gate-open'], ['', '']]));
}

// ---- Where it goes: persistence, declaration, popup, tile ----
const config = readRepoFile('src/tiles/config/tile_config.h');
assert.match(config, /type == TILE_POWER_FLOW \|\| type == TILE_VACUUM \|\| type == TILE_CAMERA;/, 'Through the existing sidecar');
assert.match(config, /tile\.flow_entities = camera_entries::normalize\(tile\.flow_entities\.c_str\(\)\)\.c_str\(\);/);
assert.match(readRepoFile('src/tiles/config/tile_config.cpp'), /kFlowEntityRecordMax = camera_entries::kMaxRecord;/);
const handler = readRepoFile('src/types/camera/web_handler.cpp');
assert.match(handler, /tile\.flow_entities = server\.arg\("camera_entries"\);\s*normalizeFlowEntities\(tile\);/);
assert.match(handler, /entries\[camera_entries::index_of\(entries, tile\.sensor_entity\.c_str\(\)\)\]\.entity/,
  'The tile always shows one of its entries');
assert.match(handler, /server\.arg\("camera_shows"\) == "last" \? camera_picture::kLastChosen : 0/);
assert.match(readRepoFile('src/web/server/handlers/web_admin_tiles.cpp'), /if \(tile\.type == TILE_CAMERA\) \{\s*out \+= ",\\"camera_entries\\":\\"";/,
  'A fresh GET returns the record');
const search = readRepoFile('src/network/bridge/entity_search.cpp');
assert.match(search, /if \(slots\[i\]\.type == TILE_CAMERA\) addCameraEntries\(declaration, slots\[i\]\.extra_entities\);/);
assert.match(search, /declaration\.addSource\(entry\.entity, camera_entries::source_json\(entry\)\);/);
assert.match(search, /declaration\.setRadarSource\(quoted\);/);
assert.match(search, /if \(camera_entries::is_action_entity\(entry\.action\)\) \{\s*declaration\.add\(listOfTile\(TILE_SCENE, entry\.action\.c_str\(\)\), entry\.action\.c_str\(\)\);/,
  'The button\'s target declared like a Button tile\'s');
// The Web Admin field: the Button tile's picker, empty for none.
const admin = readRepoFile('src/types/camera/admin.js');
assert.match(admin, /data-entity-picker="scenes" data-entity-empty="' \+\s*escapeHtml\(cameraText\('actionNone'\)\)/);
assert.match(admin, /row\.action = target\.value \|\| '';\s*if \(!row\.action\) \{\s*row\.action_title = '';\s*row\.action_icon = '';\s*\}/);
// "Auto" for the button's title: the target's name, stored as that name;
// on, it follows a new target (user 2026-12-11).
assert.match(admin, /function cameraActionAuto\(tab, row\) \{\s*return !!row\.action_title && row\.action_title === cameraActionName\(tab, row\);/);
assert.match(admin, /row\.action_title = cameraActionAuto\(tab, row\) \? '' : cameraActionName\(tab, row\);/);
assert.match(admin, /\} else if \(auto\) \{\s*row\.action_title = cameraActionName\(tab, row\);/);
// Title and icon fields show with a button only.
assert.match(admin, /\(row\.action \? '<div class="tile-head-row camera-entry-action-head">/);
assert.match(admin, /if \(!before !== !row\.action\) renderCameraEntries\(tab\);\s*cameraEntriesChanged\(tab\);/);
assert.match(readRepoFile('src/types/camera/web_scripts.cpp'), /add_text\("action", tr\.camera_action\);\s*add_text\("actionNone", tr\.camera_action_none\);/);
assert.match(readRepoFile('src/network/mqtt/mqtt_handlers.cpp'), /slot\.type == TILE_VACUUM \|\| slot\.type == TILE_CAMERA \? "" : slot\.extra_entities/,
  'A record is no list of states to follow');
assert.match(readRepoFile('src/network/secure/command_channel.cpp'), /strcmp\(header\.name, "sources"\) == 0/);

// "Zuletzt gewaehlt" lives only in RAM, also the image has a popup now.
const renderer = readRepoFile('src/types/camera/renderer.cpp');
assert.match(renderer, /std::vector<LastChoice> g_last_choices;/);
// The popup gets the record to switch between entries, and with a single
// entry that has a button (#178; user 2026-12-11: one camera with a button
// showed none).
assert.match(renderer, /for \(const camera_entries::Entry& entry : entries\) button = button \|\| !entry\.action\.empty\(\);\s*if \(entries\.size\(\) >= 2 \|\| button\) event_data->entries = tile\.flow_entities;/);
// An open popup follows a rebuilt tile's entries (its button at once).
assert.match(renderer, /camera_popup_follow_entries\(tile\.flow_entities\.c_str\(\)\);/);
const popupSource = readRepoFile('src/ui/popups/camera/camera_popup.cpp');
assert.match(popupSource, /void camera_popup_follow_entries\(const char\* record\) \{[\s\S]*?if \(!ctx \|\| !ctx->visible \|\| ctx->full\) return;[\s\S]*?if \(index == entries\.size\(\) \|\| entries_shown\(entries\) == entries_shown\(ctx->entries\)\) return;[\s\S]*?ctx->entries = std::move\(entries\);\s*ctx->entry_index = index;\s*ctx->menu_rows_stale = true;\s*if \(ctx->menu_open\) close_menu\(ctx\);\s*apply_layout\(ctx\);\s*show_bar\(ctx\);/);
assert.doesNotMatch(renderer, /configManager\.save|tileConfig\.save|prefs\./, 'Nothing is written when the popup switches');
assert.doesNotMatch(renderer, /has no popup/);
assert.match(renderer, /camera_picture::attach\(card, icon, title_label, tile, shown_entity\);/);
assert.match(renderer, /g_remembering\.erase\(/, 'A deleted tile leaves the list');
assert.match(readRepoFile('src/types/camera/picture.h'), /constexpr uint8_t kLastChosen = 0x08;/);
assert.match(readRepoFile('src/types/camera/picture.cpp'), /tile->key\[0\] = '\\0';\s*tile->due = true;/,
  'The old picture stays until the new one arrives');

// The field's texts in every language (the last two of the Strings schema).
const i18n = readRepoFile('src/core/i18n/i18n.cpp');
const languages = [...i18n.matchAll(/\{&kStrings(\w+), &kLocale\w+\}/g)].map(match => match[1]);
assert.ok(languages.length >= 9);
for (const lang of languages) {
  const start = i18n.indexOf(`static const Strings kStrings${lang} = {`);
  const table = i18n.slice(start, i18n.indexOf('\n};', start));
  const texts = [...table.matchAll(/^\s*"((?:[^"\\]|\\.)*)",\s*$/gm)].map(match => match[1]).slice(-2);
  assert.ok(texts.length === 2 && texts.every(text => text.length > 0) && texts[0] !== texts[1], `${lang}: button texts`);
}
assert.match(readRepoFile('src/core/i18n/i18n.h'), /const char\* camera_action;\s*const char\* camera_action_none;\s*\};/);

console.log('Camera entries: PASS');
