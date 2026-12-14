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
  const height = source.match(/constexpr int32_t kPpaMinRotateHeight = (\d+);/);
  assert.ok(height, `${name} has no minimum strip height for the PPA`);
  assert.equal(Number(height[1]), 8, `${name} must use the proven limit of 8 rows`);
  assert.match(source, /w >= kPpaMinRotateWidth\s*&&\s*h >= kPpaMinRotateHeight|w < kPpaMinRotateWidth\s*\|\|\s*h < kPpaMinRotateHeight/,
    `${name} must check width and height before submitting LVGL work to the PPA`);
  checked++;
}
// The shared client, the Tab5, the Waveshare 8 inch and the ten drivers of
// issue #190.
assert.ok(checked >= 13, `only ${checked} PPA rotation paths were found`);

console.log(`P4 thin PPA guard: ${checked} rotation paths keep strips under 8 rows on the CPU`);
