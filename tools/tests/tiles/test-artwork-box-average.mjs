// The Media popup's cover and the Vacuum map's copies are averaged down
// without a division per pixel (V2 b684: 122 ms for a 538 px copy of the
// 544 px map, 72 ms for a 158 px one, the UI loop standing). The pixels
// must stay exactly the ones the divided formula gave.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

const scale = read('src/types/media/artwork_scale.cpp');
const smaller = scale.slice(scale.indexOf('} else if (crop > side) {'), scale.indexOf('// Larger (a cover that came smaller)'));
assert.ok(smaller.length > 0, 'the cover scaler has its branch for a smaller copy');
assert.match(smaller, /artwork_box_average::shrink\(origin, stride, pixels, crop, side, swapped\);/,
  'a smaller copy is averaged by the shared helper');
assert.doesNotMatch(smaller.replace(/\/\/.*$/gm, ''), /[/%]/, 'a smaller copy divides nothing per pixel');

const header = read('src/types/media/artwork_box_average.h').replace(/\/\/.*$/gm, '');
const loop = header.slice(header.indexOf('inline void shrink_as('), header.indexOf('inline void shrink('));
// The only divisions left: the two per picture row in Steps' constructor
// (outside the loop body counted here), half a count (a shift) and the
// guarded fallback for boxes too large for the reciprocal.
assert.equal((loop.match(/[/%]/g) || []).length, 4, 'shrink_as: total / 2 and the three guarded fallback divisions');
assert.match(loop, /if \(total < kExactBelow\) \{[\s\S]*?divide\(r \+ half, recip\)[\s\S]*?\} else \{\s*mean = \(\(\(r \+ half\) \/ total\) << 11\)/,
  'the plain division only serves boxes the reciprocal is not exact for');
assert.match(loop, /if \(total == 1\) \{\s*out\[0\] = box\[0\];\s*out\[1\] = box\[1\];/, 'a box of one pixel is copied');

const out = compileAndRun({
  label: 'Artwork box average',
  harness: `
#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <vector>
#include "src/types/media/artwork_box_average.h"

// The formula the scaler used before, kept as the reference.
static uint16_t read_pixel(const uint8_t* at, bool swapped) {
  return swapped ? static_cast<uint16_t>((at[0] << 8) | at[1]) : static_cast<uint16_t>(at[0] | (at[1] << 8));
}
static void reference(const uint8_t* origin, size_t stride, uint8_t* pixels, uint32_t crop, uint32_t side, bool swapped) {
  for (uint32_t y = 0; y < side; ++y) {
    const uint32_t y0 = y * crop / side;
    const uint32_t y1 = std::max(y0 + 1, (y + 1) * crop / side);
    for (uint32_t x = 0; x < side; ++x) {
      const uint32_t x0 = x * crop / side;
      const uint32_t x1 = std::max(x0 + 1, (x + 1) * crop / side);
      uint32_t r = 0, g = 0, b = 0;
      for (uint32_t sy = y0; sy < y1; ++sy) {
        const uint8_t* row = origin + sy * stride;
        for (uint32_t sx = x0; sx < x1; ++sx) {
          const uint16_t v = read_pixel(row + sx * 2U, swapped);
          r += (v >> 11) & 0x1F;
          g += (v >> 5) & 0x3F;
          b += v & 0x1F;
        }
      }
      const uint32_t total = (y1 - y0) * (x1 - x0), half = total / 2;
      const uint16_t value = static_cast<uint16_t>((((r + half) / total) << 11) | (((g + half) / total) << 5) | ((b + half) / total));
      uint8_t* at = pixels + (y * side + x) * 2U;
      if (swapped) { at[0] = static_cast<uint8_t>(value >> 8); at[1] = static_cast<uint8_t>(value); }
      else { at[0] = static_cast<uint8_t>(value); at[1] = static_cast<uint8_t>(value >> 8); }
    }
  }
}

// content: 0 noise, 1 every channel full (the largest sums), 2 black.
static int differing(uint32_t crop, uint32_t side, size_t pad, bool swapped, int content) {
  const size_t stride = crop * 2U + pad;
  std::vector<uint8_t> source(stride * crop, 0x5A);
  uint32_t seed = crop * 2654435761u + side;
  for (uint32_t y = 0; y < crop; ++y)
    for (uint32_t x = 0; x < crop * 2U; ++x) {
      seed = seed * 1664525u + 1013904223u;
      source[y * stride + x] = content == 1 ? 0xFF : content == 2 ? 0x00 : static_cast<uint8_t>(seed >> 24);
    }
  const size_t bytes = static_cast<size_t>(side) * side * 2U;
  std::vector<uint8_t> want(bytes + 8, 0xA5), got(bytes + 8, 0xA5);
  reference(source.data(), stride, want.data(), crop, side, swapped);
  artwork_box_average::shrink(source.data(), stride, got.data(), crop, side, swapped);
  int wrong = 0;
  for (size_t i = 0; i < bytes + 8; ++i) wrong += want[i] != got[i];
  return wrong;
}

int main() {
  // The box edges: stepped, they are the divided ones.
  long edges = 0, edge_errors = 0;
  for (uint32_t crop = 2; crop <= 320; ++crop)
    for (uint32_t side = 1; side < crop; ++side) {
      artwork_box_average::Steps steps(crop, side);
      uint32_t at = 0;
      for (uint32_t i = 0; i < side; ++i) {
        at += steps.next();
        ++edges;
        edge_errors += at != (i + 1) * crop / side;
      }
    }
  for (uint32_t crop : {544u, 1280u, 4096u, 65535u})
    for (uint32_t side : {1u, 2u, 158u, 538u, 543u, 799u}) {
      if (side >= crop) continue;
      artwork_box_average::Steps steps(crop, side);
      uint32_t at = 0;
      for (uint32_t i = 0; i < side; ++i) {
        at += steps.next();
        ++edges;
        edge_errors += at != static_cast<uint32_t>((static_cast<uint64_t>(i) + 1) * crop / side);
      }
    }
  std::printf("edges checked %d wrong %ld\\n", edges > 1000000, edge_errors);

  // The reciprocal: exact for every sum a box below kExactBelow pixels can
  // hold, checked where a rounded-up reciprocal goes wrong first (just
  // below a multiple) and at the largest sum.
  long recip_errors = 0;
  for (uint32_t d = 2; d < artwork_box_average::kExactBelow; ++d) {
    const uint32_t recip = artwork_box_average::reciprocal(d);
    const uint32_t most = 63u * d + d / 2;
    for (uint32_t k = 0; k <= 64; ++k)
      for (int near = -1; near <= 1; ++near) {
        if (k == 0 && near < 0) continue;
        const uint32_t n = k * d + near;
        if (n > most) continue;
        recip_errors += artwork_box_average::divide(n, recip) != n / d;
      }
    recip_errors += artwork_box_average::divide(most, recip) != most / d;
  }
  std::printf("reciprocal wrong %ld\\n", recip_errors);

  // The pictures: the same bytes as divided, nothing written past the end.
  struct Case { uint32_t crop, side; };
  const Case cases[] = {{544, 538}, {544, 158}, {544, 543}, {544, 272}, {544, 1}, {240, 239}, {240, 80}, {7, 3},
                        {2, 1}, {1000, 333}, {301, 300}, {640, 2}, {200, 2}, {181, 2}, {182, 2}, {1280, 7}};
  int pictures = 0, wrong = 0;
  for (const Case& c : cases)
    for (size_t pad : {size_t{0}, size_t{6}})
      for (bool swapped : {true, false})
        for (int content = 0; content < 3; ++content) {
          ++pictures;
          wrong += differing(c.crop, c.side, pad, swapped, content) != 0;
        }
  std::printf("pictures %d differing %d\\n", pictures, wrong);
  return 0;
}
`
});
if (out !== null) {
  assert.equal(out, 'edges checked 1 wrong 0\nreciprocal wrong 0\npictures 192 differing 0\n');
  console.log('Artwork box average: stepped edges, exact reciprocal means and 192 pictures match the divided formula');
}
