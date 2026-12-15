import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(repoRoot, file), 'utf8');
// The Waveshare 8-inch hands its bands to the shared PPA client
// (p4_dsi_ui_ppa), which carries the guard the driver once had itself.
const driver = read('src/devices/waveshare_touch_lcd_8/device_waveshare_touch_lcd_8.cpp');
const source = read('src/devices/common/p4_dsi_ui_ppa.cpp');

const widthMatch = source.match(/constexpr int32_t kPpaMinRotateWidth = (\d+);/);
const heightMatch = source.match(/constexpr int32_t kPpaMinRotateHeight = (\d+);/);
assert.ok(widthMatch, 'the shared PPA minimum width is missing');
assert.ok(heightMatch, 'the shared PPA minimum height is missing');

const minWidth = Number(widthMatch[1]);
const minHeight = Number(heightMatch[1]);
assert.equal(minHeight, 8, 'thin-strip guard must match the proven Tab5 limit');

const drawStart = driver.indexOf('bool draw_landscape_area(');
const drawEnd = driver.indexOf('\nvoid hold_panel_reset_low()', drawStart);
assert.ok(drawStart >= 0 && drawEnd > drawStart, 'draw_landscape_area body is missing');
const drawBody = driver.slice(drawStart, drawEnd);
assert.match(drawBody, /g_ui_ppa\.rotate\(/, 'Waveshare 8 must hand LVGL work to the shared PPA client');
assert.ok(!driver.includes('ppa_do_scale_rotate_mirror('), 'Waveshare 8 keeps no PPA submit of its own');
const beginStart = source.indexOf('Result Client::rotateBegin(');
const beginBody = source.slice(beginStart, source.indexOf('ppa_do_scale_rotate_mirror(', beginStart));
assert.match(
  beginBody,
  /w >= kPpaMinRotateWidth\s*&&\s*h >= kPpaMinRotateHeight/,
  'the shared client must check width and height before submitting LVGL work to PPA',
);

const ppaEligible = (width, height) =>
  width >= minWidth && height >= minHeight;
assert.equal(
  ppaEligible(752, 3),
  false,
  'the reproduced 752x3 activity scroll strip must use CPU rotation',
);
assert.equal(
  ppaEligible(752, 8),
  true,
  'normal wide redraw bands must remain PPA accelerated',
);

console.log('Waveshare 8 thin PPA guard: PASS');
