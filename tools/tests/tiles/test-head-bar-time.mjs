// The head bar's time (home_bar.cpp): a size larger than the head title, and
// on Home without the gear moved right until its digits are as far from the
// screen's right edge as from its top (user 2026-10-08). The Web Admin
// preview follows with the same sizes and places.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8');

const bar = read('src/ui/tabs/tiles/home_bar.cpp');
const layout = read('src/ui/popups/popup_layout.h');
const styles = read('src/web/server/render/web_admin_styles.cpp');
const css = read('src/web/assets/admin.css');

// The name's font and the time's a size larger, both a size of popup_layout.h
// and so in the scale of the layout. 1024x600 had 20 for both, smaller than
// its scale (user 2026-12-18); 480x480 has 20 for both by its two thirds.
const place = read('src/ui/shared/place_head.h');
const sizes = name => {
  const body = new RegExp(`inline const lv_font_t\\* ${name}\\(\\) \\{\\s*#if defined\\(DEVICE_LAYOUT_1024X600\\)([\\s\\S]*?)#endif`).exec(layout)[1];
  return [...body.matchAll(/&ui_font_(\d+);/g)].map(m => Number(m[1]));  // 1024x600, 480x480, the others
};
assert.match(place, /inline const lv_font_t\* name_font\(\) \{ return popup_layout::headerValueFont\(\); \}/);
assert.match(layout, /inline const lv_font_t\* headerValueFont\(\) \{ return font28\(\); \}/);
assert.match(place, /inline const lv_font_t\* back_font\(\) \{ return popup_layout::headerCompactTitleFont\(\); \}/);
assert.match(layout, /inline const lv_font_t\* headerCompactTitleFont\(\) \{ return font20\(\); \}/);
// Fixed-width digits (tabular_digits) of that font.
assert.match(bar, /const lv_font_t\* time_font\(\) \{ return tabular_digits::font\(popup_layout::font32\(\)\); \}/);
assert.deepEqual([sizes('font28'), sizes('font32')], [[24, 20, 28], [28, 20, 32]], 'the time never smaller than the name');
// The preview names the same sizes per profile.
const emitted = name => [...styles.matchAll(new RegExp(`emit_scaled\\("${name}", (\\d+)\\);`, 'g'))].map(m => Number(m[1]));
assert.match(styles, /#if defined\(DEVICE_LAYOUT_1024X600\)\s*emit_scaled\("head-font", \d+\);[\s\S]*?#elif defined\(DEVICE_LAYOUT_480X480\)\s*emit_scaled\("head-font", \d+\);/);
assert.deepEqual([emitted('head-font'), emitted('head-time-font'), emitted('head-back-font')],
                 [sizes('font28'), sizes('font32'), sizes('font20')]);
assert.match(styles, /emit_scaled\("head-time-line", head\.time_line\);/);
// A name too long for its font steps down through every size, on the head
// bar and in Settings.
const settings = read('src/ui/tabs/settings/settings_screen.cpp');
for (const [file, source] of [['home_bar.cpp', bar], ['settings_screen.cpp', settings]]) {
  assert.match(source, /const lv_font_t\* const fonts\[\] = \{place_head::name_font\(\), popup_layout::font24\(\),\s*settings_style::small_font\(\),/, file);
}
assert.deepEqual(sizes('font24'), [20, 16, 24]);

// Its width and line from the time font; without the gear the digits' gap
// to the right edge equals the one to the top, the title wider by as much.
assert.match(bar, /const lv_font_t\* font = time_font\(\);/);
assert.match(bar, /const int ink_top = g\.time_line - font->base_line - digit\.box_h - digit\.ofs_y;/);
assert.match(bar, /const int top_gap = g\.center_y - g\.time_line \/ 2 \+ ink_top;/);
assert.match(bar, /g\.time_x_alone = grid_layout::screen_w\(\) - top_gap \+ right_bearing - g\.time_w;/);
assert.match(styles, /emit_scaled\("head-time-x-alone", head\.time_x_alone\);/);
assert.match(bar, /g\.title_w_alone = g\.title_w \+ g\.time_x_alone - g\.time_x;/);
// No level has a button: the time at the screen's right everywhere (the
// gear is in the status card, user 2026-12-07; a folder has no X, user
// 2026-12-08).
assert.match(bar, /int time_x\(\) \{ return geometry\(\)\.time_x_alone; \}/);
assert.match(bar, /const int time_left = time_x\(\);\s*if \(config\.head_clock\) create_time\(bar, time_left, g\.center_y\);/);
// The title ends before the time, or before the narrowest pile of what goes
// on (head_stack.h; the page dots sit under it since 2026-12-07).
assert.match(bar, /int title_end = g\.title_x \+ g\.title_w_alone;/);
assert.match(bar, /if \(pile_min && pile_right - pile_min - g\.disc \/ 5 < title_end\) title_end = pile_right - pile_min - g\.disc \/ 5;/);
assert.doesNotMatch(bar, /row_x/);

// The preview: the same font and place (the gear's is-off follows the
// Settings tile option live).
assert.match(css, /font-size:var\(--head-time-font, var\(--head-font\)\);/);
assert.match(css, /\.head-bar-preview:has\(\.head-gear\.is-off\) \.head-time \{\s*left:var\(--head-time-x-alone, var\(--head-time-x\)\);/);
assert.match(css, /\.head-bar-preview:has\(\.head-gear\.is-off\) \.head-title \{\s*width:calc\(var\(--head-title-w\) \+ var\(--head-time-x-alone, var\(--head-time-x\)\) - var\(--head-time-x\)\);/);
assert.match(read('src/web/admin/tiles/layout-window.js'), /'--head-time-x-alone': layoutPx\(layoutHead\.timeAlone \+ shift\)/);

console.log('Head bar: the time a size larger, in the gear\'s place without the gear');
