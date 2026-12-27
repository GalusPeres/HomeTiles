// A page of tiles with one save (user 2026-12-27: Claude built a page tile by
// tile, each cost a save of the whole page and it took minutes), and a page
// brought up for a screenshot (it showed the page before). The firmware's own
// functions, with the storage and the display counted.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

import {repoRoot} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const read = file => fs.readFileSync(path.join(repoRoot, file), 'utf8').replace(/\r\n/g, '\n');
const tiles = read('src/web/server/handlers/web_admin_tiles.cpp');
const remote = read('src/web/server/handlers/web_admin_remote.cpp');
const fn = (text, name) => {
  const found = cppFunctionDefinitions(text).filter(one => one.name === name);
  assert.equal(found.length, 1, name);
  return found[0].source;
};

// --- The handler of one tile, for several --------------------------------------
// It works in the page it is given, says how it went and leaves the rest:
// nothing is stored, drawn or reported for one of several.
const one = fn(tiles, 'WebAdminServer::handleSaveTiles');
const at = text => { const i = one.indexOf(text); assert.ok(i > 0, text); return i; };
const leaves = one.search(/if \(g_together\) \{\s*g_together->routes_changed = [^\n]*tileChangeAffectsDynamicMqttRoutes\(previous_tile, tile\);\s*server\.send\(200, "application\/json", "\{\\"success\\":true\}"\);\s*return;/);
assert.ok(leaves > 0, 'one of several ends here');
for (const later of ['showScreensaverGridBeforeSave(', 'previewActiveFolderGrid(', 'tileConfig.saveFolderGrid(', 'tileConfig.saveFolderGridClassic(',
  'mqttRequestDynamicSlotsReload(', 'scheduleTilesReport(', 'tiles_invalidate_folder_only(', 'tiles_request_reload_if_loaded(']) {
  assert.ok(at(later) > leaves, `${later} is for a tile by itself`);
}
// A page is made, renamed and removed at once: no undoing it when a later tile is refused.
const folder = one.search(/if \(g_together && \(previous_tile\.type == TILE_FOLDER \|\| type == TILE_FOLDER\)\)/);
assert.ok(folder > 0 && folder < at('desc->apply(') && folder < at('tileConfig.deleteFolder('));
assert.match(one, /if \(!g_together && !tile\.layout_hidden && placementOverlaps\(/, 'two tiles may change places');
assert.match(one, /else if \(!g_together\) \{\s*grid_loaded =/, 'the page is loaded once');

const together = fn(tiles, 'WebAdminServer::handleSaveTilesTogether');
const struct = tiles.match(/struct TilesTogether \{[\s\S]*?\};\nstatic TilesTogether\* g_together = nullptr;/)[0];

const said = compileAndRun({label: 'Several tiles with one save', files: {
  'fakes.h': `#pragma once
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <new>
#include <string>
#include <vector>
struct String : std::string {
  using std::string::string;
  String() {}
  String(const std::string& s) : std::string(s) {}
  explicit String(unsigned n) : std::string(std::to_string(n)) {}
  explicit String(int n) : std::string(std::to_string(n)) {}
  explicit String(uint16_t n) : std::string(std::to_string(n)) {}
  int indexOf(char c, int from) const { const size_t i = find(c, from); return i == npos ? -1 : (int)i; }
  String substring(int from, int to) const { return String(substr(from, to - from)); }
  String substring(int from) const { return String(substr(from)); }
  bool startsWith(const char* s) const { return rfind(s, 0) == 0; }
  int toInt() const { return atoi(c_str()); }
};
inline String operator+(const char* a, const String& b) { return String(std::string(a) + std::string(b)); }
inline String operator+(const String& a, const char* b) { return String(std::string(a) + b); }
inline String operator+(const String& a, const String& b) { return String(std::string(a) + std::string(b)); }
struct { template <typename... A> void printf(const char*, A...) {} } Serial;
inline uint32_t now_ms = 1000;
inline uint32_t millis() { return now_ms; }
// A parsed error: only what the handler asks for.
struct JsonDocument { std::string error; struct Value { const std::string& s; const char* operator|(const char* other) const { return s.size() ? s.c_str() : other; } };
  Value operator[](const char*) const { return {error}; } };
inline void deserializeJson(JsonDocument& doc, const char* text, size_t n) { const std::string s(text, n); const size_t a = s.find("\\"error\\":\\""); if (a != std::string::npos) doc.error = s.substr(a + 9, s.find('"', a + 9) - a - 9); }
struct PsramBytes { std::string bytes; const uint8_t* data() const { return bytes.size() ? (const uint8_t*)bytes.data() : nullptr; } size_t size() const { return bytes.size(); } };
struct Server {
  std::map<std::string, String> args; std::string out; PsramBytes* inside = nullptr; int code = 0;
  void arguments(const String& form) { args.clear(); size_t at = 0; while (at < form.size()) { size_t end = form.find('&', at); if (end == std::string::npos) end = form.size();
    const std::string pair = form.substr(at, end - at); const size_t eq = pair.find('='); args[pair.substr(0, eq)] = pair.substr(eq + 1); at = end + 1; } }
  bool hasArg(const char* n) const { return args.count(n); }
  String arg(const char* n) const { auto i = args.find(n); return i == args.end() ? String() : i->second; }
  void send(int status, const char* type, const String& body) { code = status; const std::string all = std::to_string(status) + " " + type + "\\n" + std::string(body); if (inside) inside->bytes += all; else out += all; }
  template <typename H> int part(const String& form, PsramBytes& said, H handler) { inside = &said; arguments(form); handler(); inside = nullptr; return code; }
};
enum GridType { TAB0 };
enum TileType { TILE_EMPTY = 0, TILE_SENSOR = 1, TILE_FOLDER = 4 };
constexpr size_t TILES_PER_GRID = 64;
struct Tile { int type = TILE_EMPTY; float col = 0, row = 0, span_w = 1, span_h = 1; bool layout_hidden = false; };
struct TileGridConfig { Tile tiles[TILES_PER_GRID]; };
struct FolderEntry { uint16_t id, parent_id; };
struct TileConfig { static constexpr uint16_t kScreensaverGridStorageId = 0xFFFF;
  std::map<uint16_t, TileGridConfig> stored; std::map<uint16_t, FolderEntry> folders; std::map<uint16_t, bool> pins; uint16_t active = 0; int loads = 0, saves = 0; bool save_ok = true;
  bool folderExists(uint16_t id) const { return folders.count(id); }
  const FolderEntry* getFolder(uint16_t id) const { auto i = folders.find(id); return i == folders.end() ? nullptr : &i->second; }
  bool isFolderPinEnabled(uint16_t id) const { auto i = pins.find(id); return i != pins.end() && i->second; }
  uint16_t getActiveFolderId() const { return active; }
  bool loadFolderGrid(uint16_t id, TileGridConfig& g) { ++loads; g = stored[id]; return true; }
  bool saveFolderGrid(uint16_t id, TileGridConfig& g) { ++saves; if (save_ok) stored[id] = g; return save_ok; } };
inline TileConfig tileConfig;
`}, harness: `
#include "fakes.h"
struct TileRect { float col, row, span_w, span_h; };
static bool getTileRect(const Tile& t, TileRect& r) { r = {t.col, t.row, t.span_w, t.span_h}; return true; }
static bool placementOverlaps(const TileGridConfig& g, size_t self, const TileRect& r) {
  for (size_t i = 0; i < TILES_PER_GRID; ++i) { const Tile& t = g.tiles[i]; if (i == self || t.type == TILE_EMPTY) continue;
    if (r.col < t.col + t.span_w && t.col < r.col + r.span_w && r.row < t.row + t.span_h && t.row < r.row + r.span_h) return true; }
  return false; }
static bool parseFolderIdArg(Server& s, uint16_t& out) { if (!s.hasArg("folder")) return false; out = (uint16_t)s.arg("folder").toInt(); return true; }
static void sendJsonError(Server& s, int code, const char* e) { s.send(code, "application/json", String("{\\"error\\":\\"") + e + "\\"}"); }
static void appendJsonEscaped(String& out, const char* text) { out += text; }
static void webAdminMarkActivity() {}
static int routes = 0, reports = 0, dropped = 0, reloads = 0; static bool shows_live = false, asleep = false;
static void mqttRequestDynamicSlotsReload(uint32_t) { ++routes; }
namespace entity_search { static void scheduleTilesReport() { ++reports; } }
static void tiles_invalidate_folder_only(uint16_t) { ++dropped; }
static bool tiles_show_active_layout_now() { return shows_live; }
static void tiles_request_reload_if_loaded(GridType) { ++reloads; }
struct { bool isInSleep() const { return asleep; } } powerManager;
namespace web_admin_remote { static String g_forms; const String& tileForms() { return g_forms; } static void noteTimes(const char*) {} }
${struct}
struct WebAdminServer { Server server; void handleSaveTiles(); void handleSaveTilesTogether(); void handleGetTiles() {
  server.send(200, "application/json", "[" + server.arg("folder") + "/" + server.arg("filled") + "]"); } };
// One tile, as the real one ends for several: into the page, nothing else.
void WebAdminServer::handleSaveTiles() {
  assert(g_together && server.hasArg("folder"));
  if (server.arg("bad").size()) { server.send(409, "application/json", "{\\"success\\":false,\\"error\\":\\"" + server.arg("bad") + "\\"}"); return; }
  Tile& t = g_together->grid->tiles[server.arg("index").toInt()];
  t = Tile(); t.type = server.arg("type").toInt(); t.col = atof(server.arg("col").c_str()); t.row = atof(server.arg("row").c_str());
  g_together->routes_changed = g_together->routes_changed || server.arg("route") == "1";
  server.send(200, "application/json", "{\\"success\\":true}");
}
${together}
static WebAdminServer admin;
static std::string run(const char* folder, const char* forms) {
  tileConfig.loads = tileConfig.saves = routes = reports = dropped = reloads = 0;
  web_admin_remote::g_forms = forms; admin.server.out.clear(); admin.server.arguments(String("folder=") + folder);
  admin.handleSaveTilesTogether(); assert(!g_together); return admin.server.out;
}
int main() {
  tileConfig.folders[0] = {0, 0}; tileConfig.folders[7] = {7, 0}; tileConfig.active = 7;
  // Three tiles: one load, one save, one new picture, one report.
  assert(run("7", "folder=7&index=0&type=1&col=0&row=0\\nfolder=7&index=1&type=1&col=1&row=0&route=1\\nfolder=7&index=2&type=1&col=2&row=0") == "200 application/json\\n[7/1]");
  assert(tileConfig.loads == 1 && tileConfig.saves == 1 && routes == 1 && reports == 1 && dropped == 1 && reloads == 1);
  // Two change places: only in the end nothing may overlap.
  assert(run("7", "folder=7&index=0&type=1&col=1&row=0\\nfolder=7&index=1&type=1&col=0&row=0").rfind("200", 0) == 0);
  assert(tileConfig.stored[7].tiles[0].col == 1 && tileConfig.stored[7].tiles[1].col == 0 && routes == 0);
  // A slot emptied and filled again in the same step.
  assert(run("7", "folder=7&index=2&type=0\\nfolder=7&index=2&type=1&col=0&row=1").rfind("200", 0) == 0 && tileConfig.stored[7].tiles[2].row == 1);
  // One is refused: nothing is stored, and it is named.
  const TileGridConfig before = tileConfig.stored[7];
  assert(run("7", "folder=7&index=3&type=1&col=2&row=2\\nfolder=7&index=4&type=1&bad=Unsupported tile size\\nfolder=7&index=5&type=1") ==
         "409 application/json\\n{\\"success\\":false,\\"error\\":\\"Unsupported tile size\\",\\"tile\\":1}");
  assert(tileConfig.saves == 0 && reports == 0 && reloads == 0 && !memcmp(&before, &tileConfig.stored[7], sizeof(before)));
  // Two end up on each other, or on one that was not named.
  assert(run("7", "folder=7&index=3&type=1&col=2&row=2\\nfolder=7&index=4&type=1&col=1&row=0").find("\\"Tile overlaps\\",\\"tile\\":1") != std::string::npos);
  assert(tileConfig.saves == 0 && !memcmp(&before, &tileConfig.stored[7], sizeof(before)));
  // Not the shown page, or shown live already: no reload.
  tileConfig.active = 0; run("7", "folder=7&index=3&type=1&col=2&row=2"); assert(tileConfig.saves == 1 && reloads == 0 && dropped == 1);
  tileConfig.active = 7; shows_live = true; run("7", "folder=7&index=3&type=1&col=2&row=2"); assert(reloads == 0);
  asleep = true; run("7", "folder=7&index=3&type=1&col=2&row=2"); assert(reloads == 1); asleep = shows_live = false;
  // No page, nothing to do, the screensaver, storage that fails.
  assert(run("9", "folder=9&index=0&type=1").rfind("400", 0) == 0 && run("7", "").rfind("400", 0) == 0 && run("65535", "index=0").rfind("400", 0) == 0);
  tileConfig.save_ok = false; assert(run("7", "folder=7&index=6&type=1&col=0&row=2").rfind("500", 0) == 0 && reports == 0);
  printf("ok");
}
`});
if (said !== null) assert.equal(said, 'ok');

// --- A page that shall show --------------------------------------------------------
const constants = [...remote.matchAll(/constexpr uint32_t (?:kShowWithinMs|kShownForMs) = \d+;/g)].map(m => m[0]).join('\n');
const shown = compileAndRun({label: 'A page brought up', files: {'fakes.h': `#pragma once
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
struct String : std::string { using std::string::string; String() {} String(const std::string& s) : std::string(s) {} explicit String(uint16_t n) : std::string(std::to_string(n)) {}
  String substring(int from) const { return String(substr(from)); } bool startsWith(const char* s) const { return rfind(s, 0) == 0; } };
inline String operator+(const String& a, const char* b) { return String(std::string(a) + b); }
inline String operator+(const String& a, const String& b) { return String(std::string(a) + std::string(b)); }
inline uint32_t now_ms = 1000; inline uint32_t millis() { return now_ms; }
struct FolderEntry { uint16_t id, parent_id; };
struct { std::map<uint16_t, FolderEntry> folders{{0, {0, 0}}, {7, {7, 0}}, {8, {8, 7}}}; uint16_t locked = 0xFFFF;
  bool folderExists(uint16_t id) const { return folders.count(id); } const FolderEntry* getFolder(uint16_t id) const { auto i = folders.find(id); return i == folders.end() ? nullptr : &i->second; }
  bool isFolderPinEnabled(uint16_t id) const { return id == locked; } } tileConfig;
struct Server { String form; std::string out; String arg(const char*) const { return form.startsWith("folder=") ? form.substring(7) : String(); } void send(int c, const char*, const String& b) { out = std::to_string(c) + std::string(b); } };
struct WebAdminServer { Server server; };
struct Request { String form; bool begun = false, shown = false; uint32_t begun_ms = 0, shown_ms = 0; };
`}, harness: `
#include "fakes.h"
${constants}
static uint16_t showing = 0; static int asked = 0; static uint32_t comes_ms = 0; static bool never = false;
static bool viewNavigationPageShown(uint16_t folder) { return showing == folder; }
static void viewNavigationBringPage(uint16_t folder) { ++asked; if (!never && now_ms >= comes_ms) showing = folder; }
${fn(remote, 'page_of')}
${fn(remote, 'show_page')}
${fn(remote, 'show_page_done')}
static uint32_t took; static std::string show(const char* form) {
  Request r{form}; const uint32_t from = now_ms; asked = 0;
  while (!show_page_done(r)) { now_ms += 5; assert(now_ms - from < 60000); }
  took = now_ms - from; WebAdminServer admin; admin.server.form = form; show_page(admin); return admin.server.out; }
int main() {
  // The panel is busy with a new list for 2.5 s after a change: it is asked again.
  comes_ms = now_ms + 2500;
  assert(show("folder=7") == "200{\\"success\\":true,\\"folder\\":7}" && took >= 2500 + kShownForMs && took < 2500 + kShownForMs + 50 && asked > 1);
  // It shows already: no wait.
  assert(show("folder=7").rfind("200", 0) == 0 && took == 0 && asked == 0);
  // A page inside another one; the PIN on the way is not asked for.
  comes_ms = 0; assert(show("folder=8").rfind("200", 0) == 0);
  showing = 0; tileConfig.locked = 7;
  assert(show("folder=8").find("PIN") != std::string::npos && asked == 0 && took == 0);
  showing = 8; assert(show("folder=8").rfind("200", 0) == 0);  // It is open: someone knew it.
  tileConfig.locked = 0xFFFF;
  // Someone keeps it from coming up: an end and an answer.
  never = true; showing = 0; assert(show("folder=7").find("did not come up") != std::string::npos && took == kShowWithinMs);
  assert(show("folder=99").rfind("409", 0) == 0 && took == 0 && show("folder=").rfind("409", 0) == 0 && show("7").rfind("409", 0) == 0);
  printf("ok");
}
`});
if (shown !== null) assert.equal(shown, 'ok');
// The Bridge waits 20 s for an answer (dashboard_link.py TIMEOUT_S).
assert.ok(+remote.match(/kShowWithinMs = (\d+)/)[1] + +remote.match(/kShownForMs = (\d+)/)[1] < 15000);
assert.match(remote, /if \(request->route->run == show_page && !show_page_done\(\*request\)\) return;/);
console.log('PASS: several tiles go into a page with one save or not at all, and a page shows before a screenshot is taken');
