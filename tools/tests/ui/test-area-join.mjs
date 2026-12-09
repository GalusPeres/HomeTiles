// Panels that draw straight into the visible picture show every marked area
// as it is drawn. A pressed tile sticking out from under an opening popup
// came up as a box ahead of the popup (V2 log 2026-12-09), because LVGL
// joins overlapping areas only when that saves pixels (area_join.h).
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const read = (path) => readFileSync(new URL(`../../../${path}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const header = read('src/ui/shared/area_join.h');
const source = read('src/ui/shared/area_join.cpp');
const display = read('src/core/display/display_manager.cpp');

// The rule, taken from the header and run on the numbers of the log.
const rule = header.match(/const uint32_t both = first_size \+ second_size;\s*return joined_size <= both \+ both \/ (\d+);/);
assert.ok(rule, 'joining rule');
const worth = (a, b, joined) => joined <= a + b + Math.floor((a + b) / Number(rule[1]));
// Weather popup 800x800 at x 240 and its pressed tile 404x320 at x 858: one
// area 1022x800, 6 % more pixels. LVGL alone keeps them apart.
assert.ok(1022 * 800 >= 800 * 800 + 404 * 320);
assert.ok(worth(800 * 800, 404 * 320, 1022 * 800));
// Two small areas in opposite corners of a popup stay apart.
assert.ok(!worth(100 * 100, 100 * 100, 800 * 800));

// It runs before LVGL's own joining, on overlapping open areas only, and
// again until nothing changes.
assert.match(source, /lv_display_add_event_cb\(display, join, LV_EVENT_REFR_START, nullptr\)/);
assert.match(source, /if \(from == into \|\| display->inv_area_joined\[from\]\) continue;[\s\S]*?if \(!lv_area_is_on\(&first, &second\)\) continue;[\s\S]*?first = joined;\s*display->inv_area_joined\[from\] = 1;\s*changed = true;/);
assert.match(display, /area_join::attach\(disp\);/);
console.log('area join: ok');
