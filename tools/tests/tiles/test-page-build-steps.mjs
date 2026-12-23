// Preparing a hidden page held the loop for 52-186 ms on the V2 and 200-450 ms
// on the S3 (user logs), page after page while the panel rests: a tap in that
// time waited for it. The build runs in steps now, one per loop pass, and a
// touch pauses it. Between the steps the TAB0 tables hold the shown page
// again, so every step has to swap them in and out completely; a page that
// changed meanwhile begins anew; whoever waits for the page gets the rest at
// once.
import assert from 'node:assert/strict';
import {readRepoFile} from '../../lib/admin-source.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const tiles = readRepoFile('src/ui/tabs/tiles/tab_tiles_unified.cpp').replace(/\r\n?/g, '\n');
const functions = cppFunctionDefinitions(tiles);
const fn = name => functions.find(f => f.name === name)?.source ?? assert.fail(name);
const step = fn('advance_page_build');

// The tables: saved and given back in every step, on every way out after that.
const saved = step.indexOf('tile_renderer_snapshot_tab0(g_cache_build_saved_widgets);');
assert.ok(saved > 0 && step.indexOf('process_waiting_tile_updates();') < saved,
  'updates of the shown page are applied before its tables are put away');
const after = step.slice(saved);
const returns = [...after.matchAll(/return (true|false);/g)].map(m => m.index);
const givenBack = [...after.matchAll(/tile_renderer_restore_tab0\(g_cache_build_saved_widgets\);/g)].map(m => m.index);
assert.equal(givenBack.length, 2, 'the failed grid and the end of a step');
for (const at of returns) assert.ok(givenBack.some(g => g < at), 'no way out keeps the hidden page in the tables');
assert.ok(after.indexOf('tile_renderer_snapshot_tab0(&entry.widgets);') < givenBack[1], 'and the hidden page keeps its own');
assert.ok(after.lastIndexOf('tile_renderer_set_build_grid(nullptr);') < givenBack[1]);
assert.match(after, /if \(go_on\) \{\n\s+tile_renderer_restore_tab0\(&entry\.widgets\);\n\s+tile_renderer_set_build_grid\(&config\);/,
  'a later step goes on with them');

// What goes on and what begins anew.
assert.match(step, /const bool go_on = build\.folder_id == entry\.folder_id && entry\.grid && entry\.grid_loaded && !entry\.loaded &&\s+!entry\.dirty;/);
assert.match(step, /if \(!go_on\) \{\n\s+build = PageBuild\(\);\n\s+build\.icon_generation = g_tiles_icon_generation;\n\s+clear_cache_entry\(entry\);/);
assert.match(step, /entry\.icon_generation = build\.icon_generation;/, 'icons that came during the build are fetched when the page is shown');

// However slow the panel is, a step without a tile completes the page.
assert.match(step, /const bool done = build\.next >= TILES_PER_GRID && \(!tile_built \|\| micros\(\) - t_start < budget_us\);/);

// Marking for drawing is off only around the hidden page's own tiles and bar.
assert.equal((step.match(/lv_display_enable_invalidation\(display, false\)/g) ?? []).length, 2);
assert.equal((step.match(/lv_display_enable_invalidation\(display, true\)/g) ?? []).length, 2);
assert.match(step, /enable_invalidation\(display, false\);\n\s+const bool shown = render_grid_tile\([^;]*;\n\s+if \(display\) lv_display_enable_invalidation\(display, true\);/);

// A page is only complete at the very end.
assert.ok(step.indexOf('entry.loaded = true;') > step.indexOf('if (!done) return false;'));
assert.ok(step.indexOf('entry.widgets_valid = true;') > step.indexOf('if (!done) return false;'));

// While the panel rests: one step per pass, behind the idle check. On a tap: all of it.
const preload = fn('process_navigation_preload');
assert.match(preload, /if \(!advance_page_build\(\*target, GridType::TAB0, kPageBuildStepUs\)\) return;/);
assert.ok(preload.indexOf('getLastActivityTime() < kNavigationPreloadIdleMs') < preload.indexOf('advance_page_build('), 'a touch pauses the build');
assert.match(fn('build_folder_cache_entry'), /while \(!advance_page_build\(entry, grid_type, UINT32_MAX\)\) \{\n\s+\}/);
const [p4, other] = tiles.match(/static constexpr uint32_t kPageBuildStepUs = (\d+);/g).map(l => Number(l.match(/(\d+);/)[1]));
assert.ok(p4 <= 10000 && other <= 15000, 'about one frame');
console.log('PASS: a hidden page is built in steps, each one gives the shown page its tables back');
