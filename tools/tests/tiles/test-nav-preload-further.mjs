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

// Pages are reached by swiping, not through a Folder tile: the folders behind
// the targets never found them (S3 b729/b730 logs: pages 20 and 23 of five
// were built at their first showing, 256 and 162 ms of waiting).
const pageStart = tiles.indexOf('static uint16_t further_page_candidate(uint16_t source) {');
assert.ok(pageStart > 0 && pageStart < start, 'the remaining pages are candidates too');
const pagePart = tiles.slice(pageStart, tiles.indexOf('\n}\n', pageStart));
assert.match(pagePart, /grid_layout::head_bar\(\) \? tile_layouts::page_number\(source\) : -1/, 'only from a page of the head bar layout');
assert.match(pagePart, /for \(int distance = 1; distance <= count; \+\+distance\)/, 'nearest page first');
assert.match(pagePart, /\{page \+ distance, page - distance\}/);
assert.match(pagePart, /folder_id == source/, 'never the visible page');
assert.match(pagePart, /navigation_preload_priority\(folder_id\) < g_navigation_preload_target_count/, 'not one already planned');
assert.match(pagePart, /have->loaded && have->widgets_valid && !have->dirty\) continue;/, 'not one already built');
const pageUse = further.indexOf('further_page_candidate(source)');
assert.ok(pageUse > 0 && pageUse < further.indexOf('for (size_t i = 0;'), 'pages come before the folders behind the targets');
assert.ok(further.indexOf('resident_folder_cache_count() >= g_folder_cache_slot_count') < pageUse, 'a full cache ends the search before the pages too');
assert.match(further.slice(pageUse, further.indexOf('for (size_t i = 0;')), /folder_cache_requires_eviction_before_build\(\)\) return false;/, 'a page only into a free slot');
console.log('nav preload further targets: ok');

// A grid built ahead reads its icons from the icon file ahead too (S3 b731
// log: four icons of page 1 cost 7-8 ms each in the page's first frame).
const warm = tiles.indexOf('static uint32_t warm_icon_glyphs(lv_obj_t* obj) {');
assert.ok(warm > 0, 'the icons of a prepared grid are warmed');
assert.match(tiles.slice(warm, warm + 700), /mdi_icon_cache::warm_text\(lv_obj_get_style_text_font\(obj, LV_PART_MAIN\), lv_label_get_text\(obj\)\)/);
const built = process.indexOf('advance_page_build(*target, GridType::TAB0, kPageBuildStepUs)');
const warmed = process.indexOf('warm_icon_glyphs(target->grid)');
assert.ok(built > 0 && warmed > built && warmed < process.indexOf('nav-preload built folder'), 'right after the build');
