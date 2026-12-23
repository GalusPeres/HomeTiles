// Issue #190: a Waveshare 10.1 restarted with "LVGL PPA rotation" timeouts on
// 676x3, 731x7 and 996x7 strips. The ESP32-P4 accepts an SRM transaction for
// a strip only a few rows tall without ever reporting it done; the Waveshare
// 8 inch and the shared client kept such strips on the CPU already, ten
// board drivers with their own copy of the rotation did not. Every driver
// that hands LVGL areas to the PPA must check width and height.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const devices = path.join(repoRoot, 'src/devices');
const sources = [];
const walk = (dir) => {
  for (const entry of fs.readdirSync(dir, { withFileTypes: true })) {
    const full = path.join(dir, entry.name);
    if (entry.isDirectory()) walk(full);
    else if (entry.name.endsWith('.cpp')) sources.push(full);
  }
};
walk(devices);

let checked = 0;
for (const file of sources) {
  const source = fs.readFileSync(file, 'utf8');
  if (!source.includes('ppa_do_scale_rotate_mirror(')) continue;
  const name = path.relative(repoRoot, file).replace(/\\/g, '/');
  // The camera presenter only turns whole camera frames, never LVGL areas.
  if (name.endsWith('common/p4_dsi_camera_presenter.cpp')) continue;
  // The scaler of an opening card only gets large pieces.
  if (name.endsWith('common/p4_card_zoom.cpp')) {
    assert.match(source, /constexpr int32_t kSmallest = 64;/);
    assert.ok(source.indexOf('job.at.w < kSmallest || job.at.h < kSmallest ||') > 0 &&
      source.indexOf('job.at.h < kSmallest') < source.indexOf('ppa_do_scale_rotate_mirror('), `${name} must refuse small pieces first`);
    continue;
  }
  const height = source.match(/constexpr int32_t kPpaMinRotateHeight = (\d+);/);
  assert.ok(height, `${name} has no minimum strip height for the PPA`);
  assert.equal(Number(height[1]), 8, `${name} must use the proven limit of 8 rows`);
  assert.match(source, /w >= kPpaMinRotateWidth\s*&&\s*h >= kPpaMinRotateHeight|w < kPpaMinRotateWidth\s*\|\|\s*h < kPpaMinRotateHeight/,
    `${name} must check width and height before submitting LVGL work to the PPA`);
  checked++;
}
// The shared client and the Tab5 (M5GFX framebuffer); the layout test profiles
// keep a copy. The Waveshare 8 inch and the ten drivers of issue #190 gave
// their own copies up for the shared client (2026-12-15), so the guard cannot
// go missing in one of them again.
assert.ok(checked >= 2, `only ${checked} PPA rotation paths were found`);
const shared = ['waveshare_touch_lcd_8', 'waveshare_touch_lcd_10_1', 'waveshare_touch_lcd_7', 'waveshare_touch_lcd_4_3',
  'waveshare_touch_lcd_7b', 'elecrow_crowpanel_10_1', 'elecrow_crowpanel_10_1_v10', 'guition_jc1060p470c', 'guition_jc1060p470c_v2',
  'guition_jc1060p470c_v3', 'guition_jc4880p443_portrait', 'guition_jc8012p4a1', 'guition_jc8012p4a1_v2'];
for (const key of shared) {
  const source = fs.readFileSync(path.join(devices, key, `device_${key}.cpp`), 'utf8');
  assert.ok(!source.includes('ppa_do_scale_rotate_mirror(') && !source.includes('ppa_register_client('),
    `${key} must not own a PPA client`);
  assert.ok(source.includes('p4_dsi_ui_ppa::Client g_ui_ppa(') && source.includes('g_ui_ppa.init();'),
    `${key} uses the shared PPA client`);
  assert.equal((source.match(/p4_dsi_ui_ppa::Client /g) || []).length, 1, `${key}: one client for every layout`);
  assert.ok(source.includes('p4_dsi_ui_ppa::registerBandCopy({&g_ui_ppa, &g_camera_presenter,'),
    `${key} copies its bands in the background`);
}

console.log(`P4 thin PPA guard: ${checked} rotation paths keep strips under 8 rows on the CPU`);
