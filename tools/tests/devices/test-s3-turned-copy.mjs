// The Guition S3 is mounted upside down by default, so every band goes to the
// framebuffer turned by 180 degrees. turned_copy.h moves two pixels at a time;
// it has to give exactly the picture of the plain loop for every width,
// height and alignment, and touch nothing beside it.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({
  label: 'S3 turned copy',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <vector>
#include "src/devices/common/turned_copy.h"
int main() {
  constexpr int32_t kW = 48, kH = 24;
  alignas(8) uint16_t source[48 * 24 + 4];
  for (size_t i = 0; i < sizeof(source) / 2; ++i) source[i] = static_cast<uint16_t>(1000 + i);
  long checked = 0;
  for (int32_t w = 1; w <= kW; ++w) for (int32_t h = 1; h <= 5; ++h) for (int32_t x = 0; x + w <= kW; ++x)
    for (int32_t y : {0, 7, kH - h}) for (int32_t shift = 0; shift < 2; ++shift) {
      alignas(8) uint16_t fast[kW * kH], plain[kW * kH];
      for (auto* fb : {fast, plain}) for (int32_t i = 0; i < kW * kH; ++i) fb[i] = 7;
      const uint16_t* from = source + shift;
      for (int32_t row = 0; row < h; ++row) for (int32_t col = 0; col < w; ++col)
        plain[(kH - 1 - y - row) * kW + (kW - 1 - x - col)] = from[row * w + col];
      uint16_t* top = fast + (kH - y - h) * kW;
      turned_copy::copy_180(top + h * kW - 1 - x, kW, from, w, h);
      for (int32_t i = 0; i < kW * kH; ++i) if (fast[i] != plain[i]) {
        std::printf("w=%d h=%d x=%d y=%d shift=%d differs at %d\n", w, h, x, y, shift, i);
        return 1;
      }
      ++checked;
    }
  std::printf("%ld\n", checked);
}
`,
});
if (out === null) process.exit(0);
assert.ok(Number(out) > 30000, out);

const driver = fs.readFileSync(new URL('../../../src/devices/common/rgb_sliding_display.h', import.meta.url), 'utf8');
assert.match(driver, /void push\([^{]*\{\s*rgb_readout::beforeWrite\(_rotation == 2 \? _fb_height - y - h : y, h, w \* h\);[\s\S]*?if \(!pushChanged\(x, y, w, h, data\)\) \{\s*draw16bitRGBBitmap\([\s\S]*?\}\s*rgb_readout::afterWrite\(w \* h, /,
  'the fast copy comes first, the library keeps the other rotations');
// All six boards of that class draw this way (user 2026-12-24: "Betrifft das
// wirklich alle Geraete?"), not only the Guition.
for (const board of ['guition_esp32_4848s040', 'golden_security_gs_t3e_v2', 'golden_security_gs_t3e_v24', 'panlee_zx3d95ce01s', 'waveshare_s3_touch_lcd_4', 'waveshare_s3_touch_lcd_4b']) {
  const code = fs.readFileSync(new URL(`../../../src/devices/${board}/device_${board}.cpp`, import.meta.url), 'utf8');
  assert.match(code, /::displayPushPixels\([^{]*\{[^}]*g_gfx->push\(x, y, w, h, data\);\s*\}/, board);
  assert.doesNotMatch(code, /draw16bitRGBBitmap/, board);
}
assert.match(driver, /bool pushChanged[\s\S]{0,900}?turned_copy::copy_180\([\s\S]{0,200}?changed_copy::rows\([\s\S]{0,120}?Cache_WriteBack_Addr\(/, 'the copied rows leave the cache at once');
console.log(`S3 turned copy: ${out.trim()} areas equal the plain loop`);
