// A card on LVGL's top layer leaves out the screen under it (card_cover.h):
// LVGL looks for a covering object only in the active screen, so the tiles
// under the status card and the pages' overview were drawn and painted over
// at every opening (V2 log 2026-12-09: 77 ms and 65 ms).
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const read = (path) => readFileSync(new URL(`../../../${path}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const cover = read('src/ui/shared/card_cover.cpp');
const status = read('src/ui/status/status_menu.cpp');
const preview = read('src/ui/tabs/tiles/page_preview.cpp');

// The cover answers only for an area wholly inside the card's rows clear of
// the rounded corners, and only while the card is visible and opaque.
assert.match(cover, /out->y1 \+= radius;\s*out->y2 -= radius;/);
assert.match(cover, /bool hides = lv_obj_is_visible\(card\) && inner_area\(card, &inner\);[\s\S]*?\} else if \(hides\) \{\s*hides = inside\(own, inner\);\s*\}\s*if \(!hides \|\|\s*lv_obj_get_style_bg_opa\(card, LV_PART_MAIN\) < LV_OPA_MAX \|\| lv_obj_get_style_opa\(card, LV_PART_MAIN\) < LV_OPA_MAX\) \{\s*return;\s*\}\s*if \(inside\(\*info->area, own\)\) info->res = LV_COVER_RES_COVER;/);
// It draws nothing and takes no touch.
assert.match(cover, /lv_obj_remove_style_all\(cover\);\s*lv_obj_remove_flag\(cover, static_cast<lv_obj_flag_t>\(LV_OBJ_FLAG_CLICKABLE \| LV_OBJ_FLAG_SCROLLABLE\)\);/);
// The inner area is marked apart from the shadow's ring, in pieces that do
// not touch (LVGL joins invalid areas that lie on each other).
assert.match(cover, /\{outer\.x1, outer\.y1, outer\.x2, inner\.y1 - 1\},\s*inner,\s*\{outer\.x1, inner\.y2 \+ 1, outer\.x2, outer\.y2\},\s*\{outer\.x1, inner\.y1, inner\.x1 - 1, inner\.y2\},\s*\{inner\.x2 \+ 1, inner\.y1, outer\.x2, inner\.y2\},/);
// An area marked before that lies wholly under the card is drawn with the
// pieces, not ahead of them as a box of its own (S3 video 2026-12-09: the
// pressed head button).
// The areas under the card leave the list. Flagged as joined they stayed in
// it and LVGL dropped every piece lying inside them (lv_inv_area does not
// look at the flag): the Status card built again for its Timer tab drew
// nothing (b718-b726).
assert.doesNotMatch(cover, /inv_area_joined\[i\] = 1/);
assert.match(cover, /if \(inside\(display->inv_areas\[i\], outer\)\) continue;\s*display->inv_areas\[kept\] = display->inv_areas\[i\];[\s\S]*?display->inv_p = kept;[\s\S]*?const lv_area_t pieces\[\]/);
// A card deleted without a word takes its cover along; no slot, drawn whole.
assert.match(cover, /if \(lv_event_get_code\(event\) != LV_EVENT_DELETE\) return;[\s\S]*?release\(slot\);/);
assert.match(cover, /if \(!slot \|\| !screen \|\| !inner_area\(card, &inner\)\) \{\s*lv_obj_invalidate\(card\);\s*return;\s*\}/);

// Both cards: shown when they come on screen, gone before they hide or go.
assert.match(status, /if \(!hidden\) card_cover::shown\(card\);/);
assert.match(status, /if \(!shown\) \{\s*card_cover::gone\(g_state\.card\);\s*lv_obj_invalidate\(g_state\.card\);\s*\}/);
assert.match(status, /if \(shown\) card_cover::shown\(g_state\.card\);/);
assert.match(status, /void teardown\(\) \{\s*if \(g_state\.catcher\) \{\s*card_cover::gone\(g_state\.card\);/);
assert.match(preview, /lv_obj_update_layout\(g_state\.catcher\);\s*if \(display\) lv_display_enable_invalidation\(display, true\);[\s\S]{0,120}card_cover::shown\(card\);/);
assert.match(preview, /card_cover::gone\(g_state\.card\);\s*if \(g_state\.card\) lv_obj_invalidate\(g_state\.card\);/);

console.log('card cover: ok');
