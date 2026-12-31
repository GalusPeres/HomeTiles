// A page that came back had every value copied, formatted and measured again,
// also those it still showed ("switch steps" states and sensor, 4 to 10 ms on
// V2 and S3). A tile is asked first now. The renderer's own answer runs here:
// yes only for the very state it shows, made with the same units, decimals and
// language, and with nothing waiting for it. A lamp switched on the panel runs
// ahead of Home Assistant: refused there, it has to get its state again, so its
// tile says no as soon as the state is not the one the payload gave. Every
// other type with controls never says yes.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n?/g, '\n');
const renderer = read('src/tiles/runtime/tile_renderer.cpp');
const fn = (source, name) => cppFunctionDefinitions(source).find(f => f.name === name)?.source ?? assert.fail(name);

const out = compileAndRun({
  label: 'unchanged state',
  files: {'lvgl.h': '#pragma once\nstruct lv_obj_t; struct lv_font_t;\n'},
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include "src/types/tile_type_policy.h"
#include "src/types/switch/state.h"
constexpr int TILES_PER_GRID = 32;
enum class GridType : uint8_t { TAB0, TAB1, TAB2, SCREENSAVER };
struct Tile { TileType type = TILE_EMPTY; uint8_t sensor_decimals = 1; };
struct SensorTileWidgets { uint32_t shown_hash = 0, shown_with = 0; } g_sensors[TILES_PER_GRID];
struct WeatherTileWidgets { uint32_t last_payload_hash = 0; } g_weather[TILES_PER_GRID];
struct MediaTileWidgets { uint32_t last_payload_hash = 0; } g_media[TILES_PER_GRID];
SensorTileWidgets* tile_renderer_get_sensor_widgets(GridType) { return g_sensors; }
WeatherTileWidgets* tile_renderer_get_weather_widgets(GridType) { return g_weather; }
MediaTileWidgets* tile_renderer_get_media_widgets(GridType) { return g_media; }
SwitchTileWidgets g_switches[TILES_PER_GRID];
SwitchState g_switch_states[TILES_PER_GRID];
SwitchTileWidgets* tile_renderer_get_switch_widgets(GridType) { return g_switches; }
SwitchState* tile_renderer_get_switch_states(GridType) { return g_switch_states; }
struct SwitchUpdate { GridType grid_type; uint64_t grid_indices; bool valid; };
constexpr uint8_t SWITCH_QUEUE_SIZE = 32;
SwitchUpdate g_switch_queue[SWITCH_QUEUE_SIZE];
volatile uint8_t g_switch_head = 0, g_switch_tail = 0;
struct Waiting { GridType grid_type; uint8_t grid_index; bool valid; };
constexpr uint8_t QUEUE_SIZE = 40, WEATHER_QUEUE_SIZE = 8, MEDIA_QUEUE_SIZE = 24;
Waiting g_update_queue[QUEUE_SIZE], g_weather_queue[WEATHER_QUEUE_SIZE], g_media_queue[MEDIA_QUEUE_SIZE];
volatile uint8_t g_queue_head = 0, g_queue_tail = 0, g_weather_head = 0, g_weather_tail = 0, g_media_head = 0, g_media_tail = 0;
struct { uint32_t generation = 1; uint32_t unitsGeneration() const { return generation; } } haBridgeConfig;
struct Config { char language[8] = "de"; };
struct { Config config; const Config& getConfig() const { return config; } } configManager;
uint8_t g_decimals = 1;
uint8_t get_sensor_decimals(GridType, uint8_t) { return g_decimals; }
struct WeatherMoment { uint32_t night; };
uint32_t g_night = 0;
WeatherMoment weather_moment(const Tile&, const char*) { return {g_night}; }
uint32_t weather_state_hash(const Tile&, const WeatherMoment& moment, uint32_t hash) { return hash ^ moment.night; }
${fn(renderer, 'sensor_text_basis')}
${fn(renderer, 'waits_for_slot')}
${fn(renderer, 'tile_renderer_shows_payload')}
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main() {
  Tile tile;
  tile.type = TILE_SENSOR;
  const auto shows = [&](uint32_t hash) { return tile_renderer_shows_payload(GridType::TAB0, 4, tile, "x", hash); };
  CHECK(!shows(0) && !shows(7));  // nothing known yet
  g_sensors[4] = {7, sensor_text_basis(1)};
  CHECK(shows(7) && !shows(8));
  ++haBridgeConfig.generation; CHECK(!shows(7)); --haBridgeConfig.generation; CHECK(shows(7));
  g_decimals = 2; CHECK(!shows(7)); g_decimals = 1;
  std::strcpy(configManager.config.language, "en"); CHECK(!shows(7)); std::strcpy(configManager.config.language, "de"); CHECK(shows(7));
  // An older value still waits, around the end of the ring.
  g_queue_tail = QUEUE_SIZE - 1; g_queue_head = 1;
  g_update_queue[QUEUE_SIZE - 1] = {GridType::TAB0, 9, true};
  g_update_queue[0] = {GridType::TAB0, 4, true};
  CHECK(!shows(7));
  g_update_queue[0].valid = false; CHECK(shows(7));
  g_update_queue[0] = {GridType::TAB1, 4, true}; CHECK(shows(7));
  tile.type = TILE_WEATHER;
  CHECK(!shows(0));
  g_weather[4].last_payload_hash = 7;
  CHECK(shows(7) && !shows(9));
  g_night = 3; CHECK(!shows(7)); g_night = 0;
  g_weather_head = 1; g_weather_queue[0] = {GridType::TAB0, 4, true}; CHECK(!shows(7)); g_weather_tail = 1; CHECK(shows(7));
  tile.type = TILE_MEDIA;
  g_media[4].last_payload_hash = 7;
  CHECK(shows(7) && !shows(9));
  g_media_head = 1; g_media_queue[0] = {GridType::TAB0, 4, true}; CHECK(!shows(7));
  g_media_tail = 1;
  tile.type = TILE_SWITCH;
  CHECK(!shows(0) && !shows(7));
  g_switch_states[4].is_on = g_switch_states[4].has_state = true;
  g_switches[4].applied_hash = 7;
  g_switches[4].applied = g_switch_states[4];
  CHECK(shows(7) && !shows(9));
  g_switch_states[4].is_on = false; CHECK(!shows(7)); g_switch_states[4].is_on = true;  // switched on the panel
  g_switch_head = 1; g_switch_queue[0] = {GridType::TAB0, uint64_t{1} << 4, true}; CHECK(!shows(7));
  g_switch_queue[0].grid_indices = uint64_t{1} << 5; CHECK(shows(7));
  g_switch_queue[0] = {GridType::TAB1, uint64_t{1} << 4, true}; CHECK(shows(7));
  g_switch_tail = 1;
  for (int type = 0; type < 256; ++type) {
    tile.type = static_cast<TileType>(type);
    if (type == TILE_SENSOR || type == TILE_WEATHER || type == TILE_MEDIA || type == TILE_SWITCH) continue;
    CHECK(!shows(7));
  }
  CHECK(!tile_renderer_shows_payload(GridType::TAB0, TILES_PER_GRID, tile, "x", 7));
  std::puts("ok");
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), 'ok');

// A sensor remembers its state only once it was applied; whatever else writes
// the label forgets it first.
const update = fn(renderer, 'update_sensor_tile_value');
assert.ok(update.indexOf('shown_with = 0;') > 0 && update.indexOf('shown_with = 0;') < update.indexOf('value_unit::show('));
const drain = fn(renderer, 'process_sensor_update_queue');
assert.ok(drain.indexOf('update_sensor_tile_value(') < drain.indexOf('widgets.shown_with = upd.made_with;'));
const switches = fn(renderer, 'process_switch_update_queue');
assert.ok(switches.indexOf('apply_switch_tile_state(') < switches.indexOf('widgets.applied_hash = upd.payload_hash;') &&
  switches.indexOf('widgets.applied_hash = upd.payload_hash;') < switches.indexOf('widgets.applied = tile_renderer_get_switch_states(upd.grid_type)[grid_index];'));
assert.match(switches, /upd\.payload_hash = fnv1a_hash\(upd\.payload\.c_str\(\)\);/);
assert.match(drain, /widgets\.shown_hash = fnv1a_hash\(upd\.value\.c_str\(\)\);/);
// The hash is the entity cache's.
const tiles = read('src/ui/tabs/tiles/tab_tiles_unified.cpp');
for (const source of [fn(renderer, 'fnv1a_hash'), fn(tiles, 'hash_entity_payload')]) {
  assert.match(source, /2166136261u/);
  assert.match(source, /\^= static_cast<uint(?:8|32)_t>\([\s\S]*\*= 16777619u/);
}
// A page drawn before the Bridge sent another unit gets it.
const bridge = read('src/network/bridge/ha_bridge_config.cpp');
assert.match(fn(bridge, 'HaBridgeConfig::indexUnit'), /== 0\) return;\s*indexPut\(units_index_, entity_id, unit\);\s*\+\+units_generation_;/);
assert.match(fn(bridge, 'HaBridgeConfig::rebuildEntityIndexes'), /rebuildIndexFromBlob\(data\.sensor_units_map, units_index_\);\s*\+\+units_generation_;/);
assert.equal((bridge.match(/indexPut\(units_index_/g) ?? []).length, 1, 'no unit changes past the counter');
console.log('PASS: a tile keeps what it shows, and only that');
