// A Power flow tile without solar keeps its nodes (#207, user 2026-12-28).
// Its record holds one entity per line, solar first. The panel's web server
// drops the empty lines a form field starts with, so the grid's sensor was
// stored as the solar one and stood there after a reload. Here the real Web
// Admin code sends the tile (the autosave and the import, which pasting uses
// too), the browser's own form encoding carries it, the web server's code
// reads the field and the firmware's code stores it.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import {fileURLToPath} from 'node:url';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

const sent = [];
const context = vm.createContext({
  console: {error() {}, warn() {}, log() {}}, FormData, Promise, setTimeout: () => 0, clearTimeout() {},
  GRID_COLS: 7, GRID_ROWS: 5, TILES_PER_GRID: 64, MEDIA_TILE_TYPE: 15, MEDIA_TILE_MIN_SPAN: 2, MEDIA_TILE_MIN_SPAN_H: 1.5, MEDIA_TILE_MAX_SPAN: 4,
  SCREENSAVER_FOLDER_ID: 65534, HIDDEN_SETTINGS_TILE_INDEX: 9999, tabByFolder: {0: 'folder0'}, firstAllowedGridRow: () => 0,
  drafts: {}, tilesData: {folder0: []}, currentTileTab: 'folder0', currentTileIndex: 1, saveInFlightByTile: {},
  queuedSaveByTile: {}, latestSaveRequestByTab: {}, saveRequestSeq: 0, confirmedFolderDeletes: new Set(),
  getFolderIdForTab: () => 0, getTilesData: tab => context.tilesData[tab], snapshotBgColorIsDefault: () => true,
  normalizeIconName: value => String(value || ''), ssClamp: (value, min, max) => Math.max(min, Math.min(max, Number(value))),
  normalizeSnapshotLayout: () => ({col: 1, row: 1, span_w: 2, span_h: 2}), getTileSaveKey: (tab, index) => tab + ':' + index,
  getTileSnapshotForSave: (tab, index) => ({...context.drafts[tab][index]}), applySnapshotToTileData() {},
  markLatestSaveRequest() {}, isLatestSaveRequest: () => false, flushQueuedSave() {}, showNotification() {},
  t: key => key, document: {getElementById: () => null, querySelector: () => null, querySelectorAll: () => [], addEventListener() {}},
  window: {addEventListener() {}},
  fetch: async (url, options) => { sent.push([url, options.body]); return {ok: true, status: 200, json: async () => ({success: true})}; }
});
for (const file of ['src/types/calendar/admin.js', 'src/types/camera/admin.js', 'src/types/power_flow/admin.js',
                    'src/web/admin/tiles/layout.js', 'src/web/admin/tiles/import-export.js']) {
  vm.runInContext(read(file), context, {filename: file});
}
const autosave = read('src/web/admin/tiles/autosave.js');
const start = autosave.indexOf('\n  function saveTile(');
assert.ok(start > 0, 'saveTile');
vm.runInContext(autosave.slice(start, autosave.indexOf('\n  }\n', start) + 5), context, {filename: 'autosave.js saveTile'});

// What the browser puts on the line for the field, up to the next boundary.
const onTheLine = async body => {
  const text = await new Response(body).text();
  const boundary = text.slice(2, text.indexOf('\r\n'));
  const head = 'name="flow_entities"\r\n\r\n';
  assert.ok(text.includes(head), 'the record is in the request');
  return {boundary, value: text.slice(text.indexOf(head) + head.length)};
};
const senders = {
  autosave: async record => {
    context.drafts.folder0 = {1: {type: '28', title: 'Flow', icon: '', flow_entities: record, flow_header: '0'}};
    vm.runInContext("saveTile('folder0', true, 1)", context);
  },
  import: record => context.postTile(0, 1, {type: 28, title: 'Flow', icon_name: '', col: 0, row: 0, span_w: 2, span_h: 2,
    flow_entities: record, key_code: 0})
};

const records = [
  '\nsensor.grid',                                  // the reported tile
  '\n\nsensor.battery\nsensor.charge',              // no solar, no grid
  '\n\n\n\nsensor.home',                            // the home alone
  '\nsensor.import\n\n\n\nsensor.export',           // two grid sensors
  'sensor.pv\nsensor.grid',                         // with solar, as before
  'sensor.pv\n\nsensor.battery',                    // a gap in the middle
  '\nsensor.grid\n\n\n\n\n\nsensor.wp\theat-pump\nsensor.ww',  // consumers, one with an icon
  ''                                                // no node at all
];
const cases = [];
for (const [name, send] of Object.entries(senders)) {
  for (const record of records) {
    sent.length = 0;
    await send(record);
    assert.equal(sent.length, 1, name);
    assert.equal(sent[0][0], '/api/tiles');
    cases.push({name, record, ...await onTheLine(sent[0][1])});
  }
}

// The web server's own loop over a field's lines (arduino-esp32 4.0.0, the
// same file the PC version is built from).
const parsing = read('pc/third_party/arduino-esp32/WebServer/Parsing.cpp');
const from = parsing.indexOf('while (1) {', parsing.indexOf('if (!argIsFile) {'));
const to = parsing.indexOf('log_v("PostArg Value:', from);
assert.ok(from > 0 && to > from && parsing.slice(from, to).includes('argValue += line;'), "the web server's field loop");
const header = read('src/tiles/config/tile_config.h');
const fn = name => {
  const found = cppFunctionDefinitions(header).find(candidate => candidate.name === name);
  assert.ok(found, name);
  return found.source;
};
const literal = text => JSON.stringify(text).replace(/\?/g, '\\?');
const output = compileAndRun({
  label: 'the Power flow record over the web server',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <string>
class String : public std::string {
 public:
  using std::string::string;
  using std::string::operator=;
  String() = default;
  String(const std::string& s) : std::string(s) {}
  bool startsWith(const String& s) const { return rfind(s, 0) == 0; }
};
inline String operator+(const char* a, const String& b) { return String(std::string(a) + static_cast<const std::string&>(b)); }
#define log_e(...) do {} while (0)
enum class LineStatus { Ok, Failed };
constexpr size_t WEBSERVER_MAX_POST_ARG_LEN = 65536;
struct Client {
  std::string text;
  size_t at = 0;
  bool connected() const { return true; }
  size_t available() const { return text.size() - at; }
};
LineStatus readLineWithLimit(Client& client, String& line, size_t) {
  const size_t end = client.text.find("\r\n", client.at);
  if (end == std::string::npos) return LineStatus::Failed;
  line = client.text.substr(client.at, end - client.at);
  client.at = end + 2;
  return LineStatus::Ok;
}
String g_value;
bool _parseFormUploadAborted() { return false; }
bool receive(Client& client, const String& boundary) {
  String line, argValue;
  ${parsing.slice(from, to)}
  g_value = argValue;
  return true;
}
#include "${path.join(root, 'src/types/camera/camera_entries.h').replaceAll('\\', '/')}"
enum TileType { TILE_CAMERA = 18, TILE_POWER_FLOW = 28, TILE_VACUUM = 29 };
struct Tile { TileType type = TILE_POWER_FLOW; String flow_entities; };
static constexpr size_t kWeatherSensorEntityMax = 128;
static constexpr size_t kFlowEntityLinesMax = 12, kFlowUseFirstLine = 7, kFlowIconMax = 48;
${['normalizeWeatherSensorEntity', 'tileKeepsFlowEntities', 'normalizeFlowUse', 'normalizeFlowEntities'].map(fn).join('\n')}
int main() {
  const char* const cases[][2] = {
${cases.map(c => `    {${literal(c.boundary)}, ${literal(c.value)}},`).join('\n')}
  };
  for (const auto& c : cases) {
    Client client;
    client.text = c[1];
    if (!receive(client, c[0])) return 1;
    Tile tile;
    tile.flow_entities = g_value;
    normalizeFlowEntities(tile);
    for (const char ch : tile.flow_entities) std::fputs(ch == '\n' ? "|" : std::string(1, ch).c_str(), stdout);
    std::fputs("\n", stdout);
  }
}
`
});
if (output !== null) {
  const stored = output.split('\n').slice(0, cases.length);
  cases.forEach((c, i) => assert.equal(stored[i], c.record.replaceAll('\n', '|'), `${c.name}: every node stays where it was chosen`));
  console.log(`ok - ${cases.length} Power flow records reach the panel with their empty nodes`);
}
