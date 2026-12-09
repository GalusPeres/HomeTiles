// A folder behind a neighbouring page was built at its tap (V2 log
// 2026-12-09, folder 18 behind page 1 while Home's plan held the pages only).
// Once the direct targets stand, the plan takes the folders behind them.
import assert from 'node:assert/strict';
import fs from 'node:fs';

const read = path => fs.readFileSync(new URL('../../../' + path, import.meta.url), 'utf8');
const tiles = read('src/ui/tabs/tiles/tab_tiles_unified.cpp').replace(/\r\n/g, '\n');

const start = tiles.indexOf('static bool add_further_navigation_target() {');
assert.ok(start > 0, 'the plan can take a further target');
const further = tiles.slice(start, tiles.indexOf('\n}\n', start));
assert.match(further, /from->grid_config\.tiles\[t\]/, 'it reads the Folder tiles of a prepared target');
assert.match(further, /tile\.type != TILE_FOLDER\) continue;/);
assert.match(further, /folder_id == source/, 'never the visible folder');
assert.match(further, /folder_cache_requires_eviction_before_build\(\)\) return false;/, 'only into a free slot');
assert.ok(further.indexOf('resident_folder_cache_count() >= g_folder_cache_slot_count') <
          further.indexOf('for (size_t i = 0;'), 'a full cache ends the search before any tile is read');

const process = tiles.slice(tiles.indexOf('static void process_navigation_preload() {'));
const idle = process.indexOf('displayManager.getLastActivityTime()');
const add = process.indexOf('add_further_navigation_target()');
const loop = process.indexOf('while (g_navigation_preload_cursor');
assert.ok(idle > 0 && idle < add && add < loop, 'a further target is taken only while the panel rests, before the build loop');
assert.match(process.slice(add, loop), /g_navigation_further_closed = true;/, 'a search that found nothing is not repeated every loop');
assert.match(tiles, /g_navigation_preload_targets\[kNavigationPlanSlots\]/, 'the plan has room beyond the direct targets');
console.log('nav preload further targets: ok');
