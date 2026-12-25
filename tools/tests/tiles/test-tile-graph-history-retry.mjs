// A Sensor graph tile built before the connection is up (at boot) asked for
// its day while offline; mqttPublishHistoryRequest drops such a request and
// nothing asked again, so the tile stayed empty until its popup fetched the
// history (user log 2026-10-26, "Usage" tile). Two answers within one loop
// pass also lost the first: the queue had one slot. Compiles the renderer's
// real queue and service (tile_renderer.cpp) on the host: the shown grid's
// graph tiles ask once the connection is up and every five minutes, never
// while offline, and every queued answer is applied, oldest first.
import assert from 'node:assert/strict';

import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const renderer = readRepoFile('src/tiles/runtime/tile_renderer.cpp');
const fn = (name) => {
  const found = cppFunctionDefinitions(renderer).find((f) => f.name === name);
  assert.ok(found, name);
  return found.source;
};
const tabs = readRepoFile('src/ui/tabs/tiles/tab_tiles_unified.cpp');
const fn2 = (name) => cppFunctionDefinitions(tabs).find((f) => f.name === name).source;
const slice = (from, to) => {
  const start = renderer.indexOf(from);
  const end = renderer.indexOf(to, start);
  assert.ok(start >= 0 && end > start, from);
  return renderer.slice(start, end + to.length);
};

const harness = String.raw`
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "src/tiles/runtime/tile_graph_days.h"

// The few Arduino String members the queue uses.
struct String {
  std::string text;
  String() = default;
  String(const char* value) : text(value ? value : "") {}
  String substring(size_t from, size_t to) const { return String(text.substr(from, to - from).c_str()); }
  const char* c_str() const { return text.c_str(); }
  size_t length() const { return text.size(); }
};
constexpr int TILE_SENSOR = 1;
constexpr int TILES_PER_GRID = 4;
struct Tile {
  int type = 0;
  uint8_t sensor_display_mode = 0;
  String sensor_entity;
};
struct TileGridConfig { Tile tiles[TILES_PER_GRID]; };
struct { TileGridConfig grid; const TileGridConfig& getActiveGrid() const { return grid; } } tileConfig;
struct SensorTileWidgets { void* chart = nullptr; bool day = false; };
struct FolderCacheEntry { uint32_t last_used_ms = 0, days_ms = 0; };
SensorTileWidgets sensors[TILES_PER_GRID];
SensorTileWidgets* g_tab0_sensors = sensors;
// An open screensaver's tiles (image_screensaver_tile_grid).
TileGridConfig saver;
bool saver_open = false;
SensorTileWidgets saver_sensors[TILES_PER_GRID];
SensorTileWidgets* g_screensaver_sensors = saver_sensors;
const TileGridConfig* image_screensaver_tile_grid() { return saver_open ? &saver : nullptr; }
bool online = false;
struct { bool isMqttConnected() const { return online; } } networkManager;
uint32_t now_ms = 1000;
uint32_t millis() { return now_ms; }
std::vector<std::string> requests, applied;
void request_tile_graph_history(const char* entity) { requests.push_back(entity); }
static void apply_tile_graph_history(const char*, const char* payload) { applied.push_back(payload); }
// The answer that makes room in a full queue (keep_tile_graph_day).
std::vector<std::string> made_room;
static bool keep_tile_graph_day(const char* payload, String&) { made_room.push_back(payload); return true; }
void tile_graph_request_soon();
static bool tile_graph_has_day(const SensorTileWidgets& widgets) { return widgets.day; }

${slice('struct TileGraphHistoryUpdate {', 'static size_t g_tile_graph_next = 0;')}
${fn('queue_tile_graph_history')}
${fn('process_tile_graph_queue')}
${slice('constexpr uint32_t kTileGraphRefreshMs', 'static bool g_tile_graph_page_shown = false;')}
${fn('tile_graph_slot')}
${fn('tile_graph_request_soon')}
${fn('tile_graph_show_kept_days')}
static void fill_tile_graphs(const TileGridConfig&, SensorTileWidgets*, const String& entity, const String& json) {
  applied.push_back(entity.text + " " + json.text);
}
${fn('tile_graph_fill_hidden')}
${fn2('graphs_waited_ms')}
${fn('tile_graph_service_periodic')}

int main() {
  int chart = 0;
  // A graph tile, a Sensor without a graph, a graph without a widget.
  tileConfig.grid.tiles[0] = {TILE_SENSOR, 2, "sensor.hauslast"};
  sensors[0].chart = &chart;
  tileConfig.grid.tiles[1] = {TILE_SENSOR, 0, "sensor.other"};
  sensors[1].chart = &chart;
  tileConfig.grid.tiles[2] = {TILE_SENSOR, 2, "sensor.hidden"};
  // Offline: nothing asks.
  tile_graph_service_periodic();
  std::printf("offline %zu\n", requests.size());
  // The connection comes up: the graph tile asks at once. Its answer is
  // lost (a timeout, another page): it asks again after 15 s and at once
  // when its page is shown, never before.
  online = true;
  tile_graph_service_periodic();
  now_ms += 10000;
  tile_graph_service_periodic();
  std::printf("early %zu\n", requests.size());
  now_ms += 5000;
  tile_graph_service_periodic();
  std::printf("retry %zu\n", requests.size());
  now_ms += 1000;
  tile_graph_request_soon();
  tile_graph_service_periodic();
  std::printf("shown %zu\n", requests.size());
  // With its day it does not ask again within five minutes.
  sensors[0].day = true;
  now_ms += 60000;
  tile_graph_service_periodic();
  tile_graph_request_soon();
  tile_graph_service_periodic();
  std::printf("online %zu %s\n", requests.size(), requests.empty() ? "" : requests[0].c_str());
  // Five minutes after: again.
  now_ms += 4 * 60000;
  tile_graph_service_periodic();
  std::printf("refresh %zu\n", requests.size());
  // A reconnect asks at once.
  online = false;
  tile_graph_service_periodic();
  online = true;
  tile_graph_service_periodic();
  std::printf("reconnect %zu\n", requests.size());
  // A page of three graphs with their day: a round asks one tile at a time,
  // spread over the five minutes, never all at once (user 2026-10-31).
  tileConfig.grid.tiles[1] = {TILE_SENSOR, 2, "sensor.b"};
  sensors[1].day = true;
  tileConfig.grid.tiles[3] = {TILE_SENSOR, 2, "sensor.c"};
  sensors[3].chart = &chart;
  sensors[3].day = true;
  requests.clear();
  now_ms += 306000;
  tile_graph_service_periodic();
  tile_graph_service_periodic();
  std::printf("round %zu\n", requests.size());
  now_ms += 60000;
  tile_graph_service_periodic();
  std::printf("between %zu\n", requests.size());
  now_ms += 45000;
  tile_graph_service_periodic();
  std::printf("turn %zu\n", requests.size());
  now_ms += 105000;
  tile_graph_service_periodic();
  std::printf("last %zu %s %s %s\n", requests.size(), requests.size() > 0 ? requests[0].c_str() : "",
              requests.size() > 1 ? requests[1].c_str() : "", requests.size() > 2 ? requests[2].c_str() : "");
  // Three graphs without their day (built, page shown): one every 0.3 s.
  for (int i : {0, 1, 3}) sensors[i].day = false;
  requests.clear();
  now_ms += 1000;
  tile_graph_request_soon();
  tile_graph_service_periodic();
  tile_graph_service_periodic();
  std::printf("missing %zu\n", requests.size());
  now_ms += 300;
  tile_graph_service_periodic();
  now_ms += 300;
  tile_graph_service_periodic();
  std::printf("caught %zu\n", requests.size());
  // A round far too late (after a night of display sleep): every graph
  // catches up 0.3 s apart instead of over five minutes.
  for (int i : {0, 1, 3}) sensors[i].day = true;
  requests.clear();
  now_ms += 700000;
  tile_graph_service_periodic();
  tile_graph_service_periodic();
  const size_t late_first = requests.size();
  now_ms += 300;
  tile_graph_service_periodic();
  now_ms += 300;
  tile_graph_service_periodic();
  std::printf("late %zu %zu\n", late_first, requests.size());
  // A graph tile on the open screensaver asks for its day like the page's,
  // and none once the screensaver is closed.
  for (int i : {0, 1, 3}) sensors[i].day = true;
  saver.tiles[2] = {TILE_SENSOR, 2, "sensor.saver"};
  saver_sensors[2].chart = &chart;
  requests.clear();
  saver_open = true;
  now_ms += 1000;
  tile_graph_request_soon();
  tile_graph_service_periodic();
  std::printf("saver %zu %s\n", requests.size(), requests.empty() ? "" : requests.back().c_str());
  saver_open = false;
  saver_sensors[2].day = false;
  now_ms += 20000;
  tile_graph_service_periodic();
  std::printf("closed %zu\n", requests.size());
  // A graph without its day takes the kept one at once (a page shown for
  // the first time or built again, user 2026-12-09) and does not ask while
  // that day is fresh.
  const char* day = R"({"entity_id":"sensor.hauslast","hours":24,"values":[1,2]})";
  tile_graph_days::keep("sensor.hauslast", day, now_ms);
  sensors[0].day = false;
  applied.clear();
  requests.clear();
  tile_graph_show_kept_days(0);
  std::printf("filled %zu %d\n", applied.size(), !applied.empty() && applied[0] == day ? 1 : 0);
  sensors[0].day = true;
  tile_graph_show_kept_days(0);
  now_ms += 1000;
  tile_graph_request_soon();
  tile_graph_service_periodic();
  std::printf("fresh %zu %zu\n", applied.size(), requests.size());
  // The graph of a page that is built but not shown: its day is asked for
  // ahead, once, and not again once it is kept.
  tile_graph_days::want("sensor.ahead", now_ms);
  now_ms += 1000;
  tile_graph_service_periodic();
  now_ms += 2000;
  tile_graph_service_periodic();
  std::printf("ahead %zu %s\n", requests.size(), requests.empty() ? "" : requests.back().c_str());
  tile_graph_days::keep("sensor.ahead", R"({"entity_id":"sensor.ahead","hours":24,"values":[3]})", now_ms);
  now_ms += 61000;
  tile_graph_service_periodic();
  size_t ahead = 0;
  for (const std::string& asked : requests) ahead += asked == "sensor.ahead";
  std::printf("had %zu\n", ahead);
  // Without its day it is asked for again a minute later.
  tile_graph_days::want("sensor.late", now_ms);
  now_ms += 1000;
  tile_graph_service_periodic();
  now_ms += 30000;
  tile_graph_service_periodic();
  size_t late_asked = 0;
  for (const std::string& asked : requests) late_asked += asked == "sensor.late";
  now_ms += 31000;
  tile_graph_service_periodic();
  size_t late_again = 0;
  for (const std::string& asked : requests) late_again += asked == "sensor.late";
  std::printf("again %zu %zu\n", late_asked, late_again);
  // A kept day gets old while its page is not shown (user 2026-12-16: the PV
  // page drew every graph again after the switch): it is asked for again
  // ahead once it is older than a round, not before, and not twice.
  tile_graph_days::keep("sensor.old", R"({"entity_id":"sensor.old","hours":24,"values":[4]})", now_ms);
  const auto asked_old = [&] {
    size_t count = 0;
    for (const std::string& asked : requests) count += asked == "sensor.old";
    return count;
  };
  for (int i = 0; i < 33; ++i) {
    now_ms += 10000;
    tile_graph_service_periodic();
  }
  const size_t old_early = asked_old();
  for (int i = 0; i < 20; ++i) {
    now_ms += 1100;
    tile_graph_service_periodic();
  }
  std::printf("old %zu %zu\n", old_early, asked_old());
  // A page graph that still has its day takes a kept one that came while its
  // page was hidden, and none that is older than that.
  sensors[0].day = true;
  tile_graph_days::keep("sensor.hauslast", day, now_ms);
  now_ms += 2000;
  applied.clear();
  tile_graph_show_kept_days(0);
  const size_t shown_plain = applied.size();
  tile_graph_show_kept_days(1000);
  const size_t shown_older = applied.size();
  tile_graph_show_kept_days(5000);
  std::printf("hidden %zu %zu %zu\n", shown_plain, shown_older, applied.size());
  applied.clear();
  // A page that is prepared but not shown (tab_tiles_unified.cpp
  // fill_hidden_graphs): looked after at any moment, every newer day reaches
  // its graph, once, also one that comes in the same millisecond.
  {
    TileGridConfig page;
    SensorTileWidgets page_sensors[TILES_PER_GRID];
    page.tiles[0] = {TILE_SENSOR, 2, "sensor.pv"};
    page.tiles[1] = {TILE_SENSOR, 0, "sensor.pv"};  // its value, no graph
    int chart = 0;
    page_sensors[0] = {&chart, true};
    page_sensors[1] = {nullptr, false};
    FolderCacheEntry entry;
    entry.last_used_ms = now_ms;
    unsigned seed = 5, came = 0;
    bool twice = false, lost = false;
    applied.clear();
    for (int step = 0; step < 4000; ++step) {
      seed = seed * 1103515245u + 12345u;
      const unsigned pick = (seed >> 16) % 8;
      if (pick < 2) {
        char text[96];
        std::snprintf(text, sizeof(text), "{\"values\":[%u]}", ++came);
        // The one before it was taken, or replaced before anybody looked.
        tile_graph_days::keep("sensor.pv", text, now_ms);
      } else if (pick < 5) {
        now_ms += 1 + (seed >> 20) % 50;
      } else {
        const size_t before = applied.size();
        tile_graph_fill_hidden(page, page_sensors, graphs_waited_ms(entry, now_ms));
        entry.days_ms = now_ms - 1;
        twice = twice || applied.size() > before + 1;
        char newest[32];
        std::snprintf(newest, sizeof(newest), "[%u]", came);
        lost = lost || (came && (applied.empty() || applied.back().find(newest) == std::string::npos));
      }
    }
    // Far fewer fills than looks: an unchanged day is not filled again.
    std::printf("ahead_fill %d %d %d\n", lost ? 1 : 0, twice ? 1 : 0, applied.size() <= came * 2 ? 1 : 0);
  }
  applied.clear();
  // Two answers in one loop pass: both applied, oldest first; then empty.
  queue_tile_graph_history("sensor.a", "first", 5);
  queue_tile_graph_history("sensor.b", "second", 6);
  process_tile_graph_queue();
  process_tile_graph_queue();
  std::printf("applied %zu %s %s\n", applied.size(), applied.size() > 0 ? applied[0].c_str() : "",
              applied.size() > 1 ? applied[1].c_str() : "");
  // More answers than slots: the newest four stay, oldest first.
  applied.clear();
  const char* answers[] = {"1", "2", "3", "4", "5"};
  for (const char* answer : answers) queue_tile_graph_history(nullptr, answer, 1);
  process_tile_graph_queue();
  std::printf("bounded %zu %s %s\n", applied.size(), applied.size() > 0 ? applied.front().c_str() : "",
              applied.size() > 0 ? applied.back().c_str() : "");
  // The one that made room is kept as its entity's day, and the shown page
  // is told to take kept days on its next round.
  std::printf("room %zu %s %d\n", made_room.size(), made_room.empty() ? "" : made_room[0].c_str(),
              g_tile_graph_page_shown ? 1 : 0);
  return 0;
}
`;
const output = compileAndRun({label: 'Tile graph history retry', harness});
if (output !== null) {
  const rows = Object.fromEntries(output.trim().split('\n').map((line) => {
    const [key, ...rest] = line.trim().split(' ');
    return [key, rest];
  }));
  assert.deepEqual(rows.offline, ['0'], 'offline: no request');
  assert.deepEqual(rows.early, ['1'], 'online: the graph tile asks at once, not again within 15 s');
  assert.deepEqual(rows.retry, ['2'], 'still without its day: again after 15 s');
  assert.deepEqual(rows.shown, ['3'], 'its page shown: at once');
  assert.deepEqual(rows.online, ['3', 'sensor.hauslast'], 'with its day: no retry, also not on showing');
  assert.deepEqual(rows.refresh, ['4'], 'five minutes after: again');
  assert.deepEqual(rows.reconnect, ['5'], 'a reconnect asks at once');
  assert.deepEqual(rows.round, ['1'], 'a round: the first tile at once, not the others with it');
  assert.deepEqual(rows.between, ['1'], 'the next turn not before a third of the round');
  assert.deepEqual(rows.turn, ['2'], 'the second tile one turn later');
  assert.deepEqual(rows.last, ['3', 'sensor.hauslast', 'sensor.b', 'sensor.c'], 'every tile once per round, in turn');
  assert.deepEqual(rows.missing, ['1'], 'tiles without their day: one at a time');
  assert.deepEqual(rows.caught, ['3'], 'the others 0.3 s apart');
  assert.deepEqual(rows.late, ['1', '3'], 'a round far too late: every graph catches up 0.3 s apart');
  assert.deepEqual(rows.saver, ['1', 'sensor.saver'], 'a graph tile on the open screensaver asks for its day');
  assert.deepEqual(rows.closed, ['1'], 'a closed screensaver asks nothing');
  assert.ok(renderer.includes('if (late || !tile_graph_has_day(*widgets)) g_tile_graph_due[i] = kTileGraphMissing;'),
    'only tiles without their day (or a late round) catch up');
  assert.ok(readRepoFile('src/ui/tabs/tiles/tab_tiles_unified.cpp').includes('tile_graph_request_soon();'),
    'a shown cached page asks for missing days');
  assert.deepEqual(rows.filled, ['1', '1'], 'a graph without its day takes the kept one');
  assert.deepEqual(rows.fresh, ['1', '0'], 'a graph with its day is left alone, a fresh kept day is not asked for');
  assert.deepEqual(rows.ahead, ['1', 'sensor.ahead'], 'a graph on a page not shown is asked for ahead, once');
  assert.deepEqual(rows.had, ['1'], 'not again once its day is kept');
  assert.deepEqual(rows.again, ['1', '2'], 'without its day again a minute later, not before');
  assert.ok(renderer.includes('if (age_ms >= 2 * kTileGraphRefreshMs) g_tile_graph_due[i] = kTileGraphMissing;'),
    'only a kept day that missed two rounds is asked for again at once');
  assert.deepEqual(rows.old, ['0', '1'], 'a kept day is asked for again ahead once it is older than a round');
  assert.deepEqual(rows.ahead_fill, ['0', '0', '1'], 'a prepared page takes every newer day once, while it is not shown');
  assert.deepEqual(rows.hidden, ['0', '0', '1'], 'a graph with its day takes a kept day that came while hidden');
  const switched = readRepoFile('src/ui/tabs/tiles/tab_tiles_unified.cpp');
  assert.ok(switched.indexOf('tile_graph_show_kept_days(hidden_ms);') > 0 &&
    switched.indexOf('tile_graph_show_kept_days(hidden_ms);') < switched.indexOf('tile_graph_request_soon();'),
    'a shown cached page takes its kept days before its first frame');
  assert.ok(readRepoFile('src/types/sensor/renderer.cpp').includes(
    'if (graph_enabled && tile.sensor_entity.length()) tile_graph_days::want(tile.sensor_entity.c_str(), millis());'),
    'every built graph tile notes its entity, shown or prepared');
  assert.deepEqual(rows.applied, ['2', 'first', 'second'], 'two answers in one pass: both, oldest first');
  assert.deepEqual(rows.bounded, ['4', '2', '5'], 'bounded queue: the newest four, oldest first');
  // V2 b845: seven answers in one pass, the three oldest were dropped and the PV page came up with empty graphs.
  assert.deepEqual(rows.room, ['1', '1', '1'], 'the answer that makes room in a full queue is kept as its day');
  assert.match(fn('keep_tile_graph_day'), /tile_graph_days::keep\(entity_id\.c_str\(\), payload, millis\(\)\);/);
  assert.match(fn('apply_tile_graph_history'), /if \(!keep_tile_graph_day\(payload, entity_id\)\) return;/);
}
console.log('tile graph history: asks after connecting, every 15 s and on showing until it has its day, every five minutes after, every queued answer applied');
