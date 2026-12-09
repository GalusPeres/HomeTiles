// Panels that draw straight into the visible picture show every marked area
// as it is drawn. A pressed tile sticking out from under an opening popup
// came up as a box, a piece of the popup in it, ahead of the popup (V2 log
// 2026-12-09). Joining the two cost 14 % more pixels (b722); the smaller
// area is cut to what the larger one leaves (area_join.h).
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const read = (path) => readFileSync(new URL(`../../../${path}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const header = read('src/ui/shared/area_join.h');
const source = read('src/ui/shared/area_join.cpp');
const display = read('src/core/display/display_manager.cpp');

// The rule itself, run as written in the header.
const body = header.match(/inline bool cut_overlap\(const lv_area_t& large, lv_area_t& small\) \{([\s\S]*?)\n\}/);
assert.ok(body, 'cut_overlap');
const cut = new Function('large', 'small', body[1].replace(/const (?:bool|int32_t)/g, 'const'));
const area = (x, y, w, h) => ({ x1: x, y1: y, x2: x + w - 1, y2: y + h - 1 });

// Weather popup 800x800 at x 240 and its pressed tile 404x320 at 858,296:
// the tile keeps only the strip right of the popup.
const popup = area(240, 0, 800, 800);
const tile = area(858, 296, 404, 320);
assert.equal(cut(popup, tile), true);
assert.deepEqual(tile, { x1: 1040, y1: 296, x2: 1261, y2: 615 });
// A tile sticking out on the left.
const left = area(18, 296, 404, 320);
assert.equal(cut(popup, left), true);
assert.deepEqual(left, { x1: 18, y1: 296, x2: 239, y2: 615 });
// Wholly inside, apart, over a corner (L-shaped rest), or across the whole
// width: untouched.
for (const other of [area(300, 100, 50, 50), area(1100, 0, 100, 100), area(1000, 700, 200, 200), area(0, 100, 1280, 50)]) {
  const before = { ...other };
  assert.equal(cut(area(240, 0, 800, 700), other), false);
  assert.deepEqual(other, before);
}

// A dragged brightness bar marked twice in one frame (V2 log 2026-12-09):
// LVGL joins the two, 160x122 instead of 186 rows. Cut, the smaller kept a
// 16-row strip that was drawn alone, ahead of the bar.
const bar = area(560, 369, 160, 106);
const step = area(560, 411, 160, 80);
assert.equal(cut(bar, step), false, 'areas LVGL joins itself are not cut apart');
assert.deepEqual(step, area(560, 411, 160, 80));

// It runs before LVGL's own joining and only ever cuts the smaller area.
assert.match(source, /lv_display_add_event_cb\(display, join, LV_EVENT_REFR_START, nullptr\)/);
assert.match(source, /if \(lv_area_get_size\(&display->inv_areas\[small\]\) > lv_area_get_size\(&display->inv_areas\[large\]\)\) continue;\s*cut_overlap\(display->inv_areas\[large\], display->inv_areas\[small\]\);/);
assert.match(display, /area_join::attach\(disp\);/);
console.log('area join: ok');
