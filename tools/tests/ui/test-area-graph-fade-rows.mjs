// The Sensor popup's area picture asked every pixel whether it lies below the
// line (1.1 of the 11.7 million instructions of opening the popup, callgrind
// on the Linux build, 2026-12-23). Rows above the whole line and rows below
// all of it are filled at once now. The old drawing, kept here as it was, and
// the new one must give the same picture for flat, jumpy and gapped lines,
// widths that are no multiple of the eight dithered columns and a stride
// wider than the picture.
import assert from 'node:assert/strict';
import {readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const header = readRepoFile('src/ui/shared/area_graph.h').replace(/\r\n?/g, '\n');
const part = (begin) => {
  const start = header.indexOf(begin);
  const end = header.indexOf('\n}\n', start) + 3;
  assert.ok(start >= 0 && end > start, begin);
  return header.slice(start, end);
};
const fade = part('inline void render_fade(');
const perPixel = '    for (int32_t x = 0; x < width; ++x) row[x] = tops[x] >= 0 && y >= tops[x] ? fade[x & 7] : plain;';
assert.ok(fade.includes(perPixel) && fade.includes('if (y < highest) {') && fade.includes('if (y >= lowest) {'),
  'only the rows the line runs through look at every column');
// The old one: the same colors, every row by its columns.
const before = fade.replace('render_fade(', 'render_fade_before(').replace('if (y < highest) {', 'if (false) {')
  .replace('if (y >= lowest) {', 'if (false) {');

const harness = String.raw`
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
${part('inline uint16_t rgb565(')}
${fade}
${before}
static uint32_t g_seed = 7;
static int32_t rnd(int32_t n) { g_seed = g_seed * 1103515245u + 12345u; return static_cast<int32_t>((g_seed >> 8) % static_cast<uint32_t>(n)); }
int main() {
  int compared = 0, diffs = 0;
  for (const int32_t width : {1, 7, 8, 61, 380, 727}) {
    for (int kind = 0; kind < 6; ++kind) {
      const int32_t height = 40 + rnd(200), stride = width + rnd(9);
      std::vector<int16_t> tops(width);
      int32_t y = height / 2;
      for (int32_t x = 0; x < width; ++x) {
        if (kind == 0) y = height / 3;
        else if (kind == 1) y = std::max(0, std::min(height - 1, y + rnd(7) - 3));
        else if (kind == 2) y = rnd(height);
        else if (kind == 3) y = 0;
        else if (kind == 4) y = height + 5;
        else y = rnd(5) ? rnd(height) : -1;
        tops[x] = static_cast<int16_t>(y);
      }
      if (kind == 5 && width > 60) std::fill(tops.begin(), tops.begin() + 40, static_cast<int16_t>(-1));
      std::vector<uint16_t> now(static_cast<size_t>(stride) * height, 0xABCD), then = now;
      render_fade(now.data(), stride, width, height, tops.data(), height / 2, height, 0x3A7BD5, 0x1A1A1A, 200);
      render_fade_before(then.data(), stride, width, height, tops.data(), height / 2, height, 0x3A7BD5, 0x1A1A1A, 200);
      ++compared;
      if (now != then) ++diffs;
    }
  }
  std::printf("{\"compared\":%d,\"diffs\":%d}\n", compared, diffs);
  return 0;
}
`;
const out = compileAndRun({label: 'area graph fade rows', harness});
if (out !== null) {
  const run = JSON.parse(out.trim().split('\n').at(-1));
  assert.equal(run.compared, 36);
  assert.equal(run.diffs, 0, `every picture as before ${JSON.stringify(run)}`);
  console.log(`PASS: the faded area is the same picture row by row ${JSON.stringify(run)}`);
}
