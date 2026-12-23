// LVGL keeps its drawing routines for every target format in internal RAM;
// the ones for I1, RGB888 and, but for the Tab5, RGB565 with swapped bytes are
// replaced by a log line (15 KB, 2026-12-23). So nothing in the firmware may
// draw into a picture of such a format, and both build paths must link the
// replacements.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

const root = path.resolve(import.meta.dirname, '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n?/g, '\n');
const names = ['color', 'image'].flatMap(kind => ['i1', 'rgb888', 'rgb565_swapped'].map(format => `lv_draw_sw_blend_${kind}_to_${format}`));
const source = read('src/core/display/lvgl_unused_formats.cpp');
for (const name of names) {
  assert.ok(source.includes(`__wrap_${name}(`), name);
  for (const file of ['.github/workflows/firmware.yml', 'tools/build-firmware-local.ps1']) {
    assert.ok(new RegExp(`\\b${name}\\b`).test(read(file)), `${name} in ${file}`);
  }
}
// The Tab5 keeps the routine its display needs.
const tab5 = source.slice(source.indexOf('#if defined(DEVICE_M5STACKS_TAB5)'), source.indexOf('#else'));
assert.equal((tab5.match(/ {2}__real_lv_draw_sw_blend_(color|image)_to_rgb565_swapped\(dsc\);/g) ?? []).length, 2);

const walk = dir => fs.readdirSync(path.join(root, dir), {withFileTypes: true}).flatMap(e =>
  e.isDirectory() ? walk(`${dir}/${e.name}`) : [`${dir}/${e.name}`]);
const files = [...walk('src'), 'HomeTiles.ino'].filter(f => /\.(cpp|h|c|ino)$/.test(f) && !f.endsWith('lvgl_unused_formats.cpp'));
const targets = [];
for (const file of files) {
  const text = read(file);
  // What LVGL draws into: a display, a snapshot, a canvas, a layer. Other
  // pictures (header.cf = ...) are only drawn from.
  for (const m of text.matchAll(/lv_(?:display_set_color_format|snapshot_\w+|canvas_set_\w+|draw_layer_create\w*|draw_buf_(?:create|init|reshape))\([^;]*;/g)) {
    if (/LV_COLOR_FORMAT_(I1|RGB888|XRGB8888|RGB565_SWAPPED)\b/.test(m[0])) targets.push([file, m[0], text.slice(0, m.index)]);
  }
}
assert.equal(targets.length, 1, `one display with swapped bytes, nothing else: ${targets.map(t => t.slice(0, 2).join(' '))}`);
assert.equal(targets[0][0], 'src/core/display/display_manager.cpp');
assert.match(targets[0][2], /#if defined\(DEVICE_M5STACKS_TAB5\)\n\s*$/, 'only on the Tab5');
console.log('PASS: no unused drawing format is a target, the replacements are linked');
