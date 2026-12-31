// Every page switch copied the shown page's widget tables into its cache and
// the next one's out of it, 28 to 44 KB each way in PSRAM; preparing a page did
// it four times per step (S3 "cache build": swaps=106 ms a page). A page keeps
// its tables now and the renderer only uses another page's. The renderer's own
// function runs here with two pages: what one page gets never shows up in the
// other, a new tile type's table cannot be forgotten, and a page that goes
// takes the renderer off its memory.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n?/g, '\n');
const renderer = read('src/tiles/runtime/tile_renderer.cpp');
const header = read('src/tiles/runtime/tile_renderer.h');
const binary = read('src/types/binary_sensor/renderer.cpp');
const tiles = read('src/ui/tabs/tiles/tab_tiles_unified.cpp');
const fn = (source, name) => cppFunctionDefinitions(source).find(f => f.name === name)?.source ?? assert.fail(name);

const table = header.slice(header.indexOf('struct TileWidgetCache {'), header.indexOf('};', header.indexOf('struct TileWidgetCache {')));
const members = [...table.matchAll(/^\s+(\w+) (\w+)\[TILES_PER_GRID\];$/gm)].map(([, type, name]) => ({type, name}));
assert.ok(members.length >= 11);
const use = fn(renderer, 'tile_renderer_use_tables');
for (const {name} of members) assert.ok(use.includes(`tables->${name}`), `the renderer uses the page's ${name}`);

const plain = members.filter(m => !m.name.startsWith('binary_sensor'));
const pointer = {switch_states: 'g_tab0_switch_states', climate_states: 'g_tab0_climate_states', cover_states: 'g_tab0_cover_states'};
const live = m => pointer[m.name] ?? `g_tab0_${m.name}`;
const out = compileAndRun({
  label: 'page tables',
  harness: String.raw`
#include <cstdio>
#include <cstring>
#include <cstdint>
constexpr int TILES_PER_GRID = 32;
enum class GridType : uint8_t { TAB0, TAB1, TAB2, SCREENSAVER };
${members.map(m => `struct ${m.type} { int owner; };`).join('\n')}
${table}};
struct TileRendererStorage { ${plain.map(m => `${m.type} ${m.name}[4][TILES_PER_GRID];`).join(' ')} };
TileRendererStorage g_own;
TileRendererStorage* g_renderer_storage = &g_own;
${plain.map(m => `${m.type}* ${live(m)} = nullptr;`).join('\n')}
int g_generation = 0, g_binary_generation = 0;
void advance_switch_layout_generation(GridType) { ++g_generation; }
constexpr int kGridCount = 4;
struct BinarySensorStorage { BinarySensorTileWidgets widgets[kGridCount][TILES_PER_GRID]; BinarySensorState states[kGridCount][TILES_PER_GRID]; } g_binary;
BinarySensorStorage* g_storage = &g_binary;
BinarySensorTileWidgets* g_page_widgets = nullptr;
BinarySensorState* g_page_states = nullptr;
uint8_t grid_index(GridType t) { return static_cast<uint8_t>(t); }
void advance_layout_generation(GridType) { ++g_binary_generation; }
${fn(binary, 'binary_sensor_use_tables')}
${fn(binary, 'tile_renderer_get_binary_sensor_widgets')}
${fn(binary, 'tile_renderer_get_binary_sensor_states')}
${use}
void write(int owner) {
  for (int i = 0; i < TILES_PER_GRID; ++i) {
${plain.map(m => `    if (${live(m)}) ${live(m)}[i].owner = owner;`).join('\n')}
    tile_renderer_get_binary_sensor_widgets(GridType::TAB0)[i].owner = owner;
    tile_renderer_get_binary_sensor_states(GridType::TAB0)[i].owner = owner;
  }
}
bool whole(const TileWidgetCache& page, int owner) {
  const int* all = reinterpret_cast<const int*>(&page);
  for (size_t i = 0; i < sizeof(page) / sizeof(int); ++i) if (all[i] != owner) return false;
  return true;
}
int main() {
  static TileWidgetCache home{}, second{};
  if (tile_renderer_use_tables(&home) != nullptr) return 1;
  write(1);
  // A step of a page that is prepared.
  TileWidgetCache* const shown = tile_renderer_use_tables(&second);
  write(2);
  if (tile_renderer_use_tables(shown) != &second) return 2;
  if (!whole(home, 1) || !whole(second, 2)) return 3;
  const int before = g_generation;
  if (tile_renderer_use_tables(&home) != &home || g_generation != before) return 4;  // nothing to drop
  // The page switch, and an update after it.
  tile_renderer_use_tables(&second);
  if (g_generation != before + 1 || g_binary_generation != g_generation) return 5;
  write(3);
  if (!whole(home, 1) || !whole(second, 3)) return 6;
  // The page goes: nothing is written into its memory any more.
  std::memset(&second, 0, sizeof(second));
  tile_renderer_use_tables(nullptr);
  write(4);
  if (!whole(second, 0) || !whole(home, 1) || g_own.sensors[0][5].owner != 4 || g_binary.widgets[0][5].owner != 4) return 7;
  tile_renderer_get_binary_sensor_widgets(GridType::TAB1)[0].owner = 9;
  if (g_binary.widgets[1][0].owner != 9) return 8;
  std::puts("ok");
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), 'ok');

// Nobody copies them any more, and no way leaves the renderer on a page that is gone.
assert.doesNotMatch(tiles + renderer, /tile_renderer_(?:snapshot|restore)_tab0/);
assert.match(fn(tiles, 'restore_active_cache'), /g_active_cache = &entry;[\s\S]*tile_renderer_use_tables\(&entry\.widgets\);/);
assert.match(fn(tiles, 'leave_active_cache'), /g_active_cache = nullptr;\s*tile_renderer_use_tables\(nullptr\);/);
assert.equal((tiles.match(/\bg_active_cache = nullptr;/g) ?? []).length, 2, 'its declaration and leave_active_cache()');
assert.match(fn(tiles, 'tiles_release_all'), /reset_cache_entry\(g_folder_cache\[i\]\);\s*\}\s*leave_active_cache\(\);/);
assert.match(fn(tiles, 'tiles_release_layout'), /clear_cache_entry\(\*g_active_cache\);\s*leave_active_cache\(\);/);
console.log(`PASS: ${members.length} tables belong to their page, a switch copies none of them`);
