// Popups, Settings and the head's cards stand there at once. A movement when
// they open or close was tried in three ways (v0.9.12b20 to b23) and always
// took time the user felt ("zu langsam, das Oeffnen", 2026-12-23): the card
// had to be complete before the panel could move it, 80 instead of 25 ms for
// the menus. What a tap changes is drawn right away instead, not at LVGL's
// next turn up to 10 ms later.
import assert from 'node:assert/strict';
import fs from 'node:fs';

const read = (file) => fs.readFileSync(new URL(`../../../${file}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
for (const file of ['src/ui/popups/popup_shell.cpp', 'src/ui/status/status_menu.cpp', 'src/ui/tabs/tiles/page_preview.cpp', 'src/ui/ui_manager.cpp']) {
  assert.doesNotMatch(read(file), /card_effect|displayCard/, `${file} opens without a movement`);
}
const display = read('src/core/display/display_manager.cpp');
assert.match(display, /page_slide::holds_touch\(\) \? LV_INDEV_STATE_RELEASED : LV_INDEV_STATE_PRESSED;\s*g_draw_at_release = true;/);
assert.match(display, /page_slide::touch\(false, 0, 0\);\s*data->state = LV_INDEV_STATE_RELEASED;[\s\S]{0,260}if \(g_draw_at_release\) \{\s*g_draw_at_release = false;[\s\S]{0,220}lv_timer_ready\(refresh\);/, 'once for a tap, never while nobody touches');

// A page turn: LVGL no longer draws the old page's tile under the finger first
// (S3 b26: 19 ms for 76708 pixels before the new page was begun).
const tiles = read('src/ui/tabs/tiles/tab_tiles_unified.cpp');
assert.match(tiles, /g_folder_switch_pending = true;[\s\S]{0,420}if \(tiles_folder_ready\(folder_id\)\) \{[\s\S]{0,160}lv_display_get_refr_timer\(display\)[\s\S]{0,40}lv_timer_reset\(refresh\);/);
console.log('a tap draws at once, nothing opens with a movement');
