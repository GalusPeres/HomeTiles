// A gauge, stripe or ring picture is computed again whenever its value
// changes, and every pixel of every element's box took a square root, beside
// an arc also the sine and cosine of both ends (callgrind on the Linux build,
// 2026-12-23: 4.0 million instructions for one stripe arc). The far pixels now
// leave by the squared distance and the ends are kept with the element. Over
// all looks, sizes and values the picture stays the same byte for byte as with
// the formula written out per pixel.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const harness = `
#include <cstdio>
#include <cmath>
#include <algorithm>
#include "src/types/sensor/sensor_look.h"
using namespace sensor_look;

static float distance(float x, float y, float ax, float ay, float bx, float by) {
  const float dx = bx - ax, dy = by - ay;
  const float length = dx * dx + dy * dy;
  const float t = length > 0 ? clamp01(((x - ax) * dx + (y - ay) * dy) / length) : 0.0f;
  const float ex = x - ax - t * dx, ey = y - ay - t * dy;
  return std::sqrt(ex * ex + ey * ey);
}
// The formula per pixel, as it was before.
static float written_out(const Element& e, const Box& box, float x, float y) {
  switch (e.shape) {
    case Shape::Polyline: {
      float d = 1e9f;
      for (int i = 0; i < e.points; ++i) {
        const int j = i + 1 == e.points ? 0 : i + 1;
        d = std::min(d, distance(x, y, e.px[i], e.py[i], e.px[j], e.py[j]));
      }
      return clamp01(e.grow + 0.5f - d);
    }
    case Shape::Capsule:
    case Shape::Disc:
      return clamp01(e.p[4] + 0.5f - distance(x, y, e.p[0], e.p[1], e.p[2], e.p[3]));
    case Shape::ArcRound:
    case Shape::ArcSlice: {
      const float dx = x - e.p[0], dy = y - e.p[1];
      const float d = std::sqrt(dx * dx + dy * dy);
      if (std::fabs(d - e.p[2]) > e.p[3] + 1) return 0;
      const float a = angle_of(dx, dy);
      if (angle_in(a, e.p[4], e.p[5])) return clamp01(0.5f - (std::fabs(d - e.p[2]) - e.p[3]));
      if (e.shape == Shape::ArcSlice) return 0;
      float best = 1e9f;
      for (const float end : {e.p[4], e.p[5]}) {
        const float ex = e.p[0] + e.p[2] * std::sin(end), ey = e.p[1] - e.p[2] * std::cos(end);
        best = std::min(best, std::sqrt((x - ex) * (x - ex) + (y - ey) * (y - ey)));
      }
      return clamp01(0.5f - (best - e.p[3]));
    }
    default:
      return coverage(e, box, x, y);
  }
}
static int byte_of(float c) { return c <= 0 ? 0 : static_cast<int>(static_cast<uint8_t>(c * 255.0f + 0.5f)); }

int main() {
  const int sizes[][2] = {{182, 68}, {182, 152}, {392, 68}, {130, 60}, {287, 130}, {90, 40}, {392, 236}};
  const float fractions[] = {0, 0.003f, 0.17f, 0.5f, 0.731f, 0.98f, 1};
  long pixels = 0, covered = 0, wrong = 0, elements = 0, shapes[8] = {};
  for (const auto& size : sizes) for (int mode = 0; mode < 32; ++mode) {
    if (!is_look(static_cast<uint8_t>(mode))) continue;
    for (const float fraction : fractions) for (const bool places : {false, true}) {
      Spec spec;
      spec.mode = static_cast<uint8_t>(mode);
      spec.box = make_box(size[0], size[1], 14);
      spec.arc = look_arc(spec.mode, spec.box, spec.metrics);
      spec.fraction = fraction;
      spec.places = places;
      emit_look(spec, [&](const Element& e) {
        ++elements;
        ++shapes[static_cast<int>(e.shape) & 7];
        for (int y = e.y0; y <= e.y1; ++y) for (int x = e.x0; x <= e.x1; ++x) {
          const int now = byte_of(coverage(e, spec.box, x + 0.5f, y + 0.5f));
          ++pixels;
          covered += now > 0;
          wrong += now != byte_of(written_out(e, spec.box, x + 0.5f, y + 0.5f));
        }
      });
    }
  }
  int kinds = 0;
  for (const long n : shapes) kinds += n > 0;
  std::printf("elements=%ld kinds=%d pixels=%ld covered=%ld wrong=%ld\\\\n", elements, kinds, pixels, covered, wrong);
  return 0;
}
`;
const out = compileAndRun({label: 'sensor look coverage', harness});
if (out !== null) {
  const m = out.match(/elements=(\d+) kinds=(\d+) pixels=(\d+) covered=(\d+) wrong=(\d+)/);
  assert.ok(m, out);
  const [, elements, kinds, pixels, covered, wrong] = m.map(Number);
  assert.ok(elements > 1000 && kinds >= 4 && covered > 100000, out);
  assert.equal(wrong, 0, `every byte as the written out formula: ${out}`);
  console.log(`Sensor look coverage: ${pixels} pixels of ${elements} elements unchanged`);
}
