// The screen-wide backgrounds under the tiles (tab container, tab panel,
// grid) are square. With the default theme's corner radius LVGL's cover
// search (lv_refr_get_top_obj) failed for every band that touches the top or
// bottom edge and drew all of them under the grid (S3 log 2026-12-09, b719:
// "rest objects" d0-d2 with r7, about 8 ms each per full frame).
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const read = (path) => readFileSync(new URL(`../../../${path}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const ui = read('src/ui/ui_manager.cpp');
const tiles = read('src/ui/tabs/tiles/tab_tiles_unified.cpp');

assert.match(ui, /lv_obj_set_style_bg_opa\(tab_content_container, LV_OPA_COVER, 0\);[\s\S]{0,420}lv_obj_set_style_radius\(tab_content_container, 0, 0\);/);
assert.match(ui, /lv_obj_t \*panel = lv_obj_create\(parent\);[\s\S]{0,420}lv_obj_set_style_radius\(panel, 0, 0\);/);
assert.match(tiles, /lv_obj_set_style_bg_opa\(grid, LV_OPA_COVER, 0\);[\s\S]{0,260}lv_obj_set_style_radius\(grid, 0, 0\);/);

console.log('screen backgrounds square: ok');
