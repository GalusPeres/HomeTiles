// Half of a full frame's time on the ESP32-S3 went into copying the drawn bands
// to the framebuffer (S3 b71 FrameProbe: 33 of 66 ms): every cache line is
// fetched and sent back, also where the new page looks like the old one.
// changed_copy.h and turned_copy.h leave equal pixels alone. The picture has
// to be the plain copy's for every width, place and alignment, and where
// nothing changed nothing may be written: that part runs on memory that cannot
// be written at all.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const pixels = Array.from({length: 48 * 6}, (_, i) => (i * 2654435761 >>> 13) & 0xFFFF);
const out = compileAndRun({
  label: 'S3 changed copy',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "src/devices/common/changed_copy.h"
#include "src/devices/common/turned_copy.h"
constexpr int32_t kW = 48, kH = 24;
// In the program's read-only part.
alignas(32) extern const uint16_t kShown[48 * 6];
alignas(32) const uint16_t kShown[48 * 6] = {${pixels.join(',')}};
int main() {
  alignas(8) uint16_t source[48 * 24 + 4];
  for (size_t i = 0; i < sizeof(source) / 2; ++i) source[i] = static_cast<uint16_t>(1000 + i);
  long checked = 0;
  uint32_t dice = 1;
  for (int32_t w = 1; w <= kW; ++w) for (int32_t h = 1; h <= 3; ++h) for (int32_t x = 0; x + w <= kW; ++x)
    for (int32_t shift = 0; shift < 2; ++shift) for (int32_t same = 0; same < 3; ++same) {
      const int32_t y = (x + w + h) % (kH - h + 1);
      alignas(32) uint16_t fast[kW * kH], plain[kW * kH];
      const uint16_t* from = source + shift;
      for (int32_t i = 0; i < kW * kH; ++i) fast[i] = plain[i] = 7;
      // Some of it is already there.
      for (int32_t row = 0; row < h; ++row) for (int32_t col = 0; col < w; ++col) {
        dice = dice * 1664525u + 1013904223u;
        if (same && (dice >> 24) % (same == 1 ? 2 : 9)) fast[(y + row) * kW + x + col] = from[row * w + col];
        plain[(y + row) * kW + x + col] = from[row * w + col];
      }
      changed_copy::rows(fast + y * kW + x, kW, from, w, h);
      if (std::memcmp(fast, plain, sizeof(fast))) { std::printf("w=%d h=%d x=%d shift=%d differs\n", w, h, x, shift); return 1; }
      ++checked;
    }
  // Nothing changed: not one write, or this ends here.
  // The compiler is not to know that this is a constant.
  uint16_t* volatile hidden = const_cast<uint16_t*>(kShown);
  uint16_t* const shown = hidden;
  alignas(32) uint16_t band[48 * 6], turned[48 * 6];
  for (int32_t w : {48, 47, 33, 5, 1}) for (int32_t x : {0, 1}) {
    if (x + w > kW) continue;
    // Source and place in the same half of a word, as every full band is.
    alignas(32) uint16_t room[48 * 6 + 2];
    for (int32_t row = 0; row < 6; ++row) {
      uint16_t* const from = room + (x & 1);
      std::memcpy(from, shown + row * kW + x, static_cast<size_t>(w) * 2);
      changed_copy::row(shown + row * kW + x, from, w);
    }
  }
  std::memcpy(band, shown, sizeof(band));
  changed_copy::rows(shown, kW, band, kW, 6);
  for (int32_t i = 0; i < 48 * 6; ++i) turned[i] = band[48 * 6 - 1 - i];
  turned_copy::copy_180(shown + 48 * 6 - 1, kW, turned, kW, 6);
  std::printf("%ld\n", checked);
}
`,
});
if (out === null) process.exit(0);
assert.ok(Number(out) > 20000, out);

// Every ESP32-S3 board writes its framebuffer this way.
const read = file => readRepoFile(file).replace(/\r\n?/g, '\n');
for (const board of ['waveshare_s3_touch_lcd_7', 'waveshare_s3_touch_lcd_5b', 'waveshare_s3_touch_lcd_7b']) {
  const code = read(`src/devices/${board}/device_${board}.cpp`);
  const write = code.slice(code.indexOf('void writeRect(int32_t x0'), code.indexOf('void writeTurned(int32_t x0'));
  assert.match(write, /changed_copy::rows\([\s\S]*Cache_WriteBack_Addr\(/, board);
  assert.doesNotMatch(write, /memcpy/, board);
}
assert.match(read('src/devices/btt_panda_touch/device_btt_panda_touch.cpp'), /changed_copy::rows\(g_framebuffer[\s\S]{0,160}?syncRegion\(g_framebuffer, x, y, w, h\);/);
console.log(`S3 changed copy: ${out.trim()} areas equal the plain copy, an unchanged one is not written`);
