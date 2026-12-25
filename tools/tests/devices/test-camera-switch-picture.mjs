// Popup <-> full screen without black in between (b67, user 2026-12-25): the
// last picture stands in the other view's size and place until that view's own
// first one (src/video/picture_fit.h). b318 did that with the PPA, missed the
// video's place by its 1/16 steps and jumped when the video came. Here the real
// code draws; every pixel is compared with the same picture worked out slowly
// and upright, for every way a panel's framebuffer lies.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const harness = String.raw`
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <vector>
#include "src/video/picture_fit.h"
using namespace picture_fit;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)

static bool same(const Rect& r, int x, int y, int w, int h) { return r.x == x && r.y == y && r.w == w && r.h == h; }

// The picture upright, and as a memory turned clockwise with some rows' rest.
struct Upright { int w, h; std::vector<uint16_t> p; uint16_t& at(int x, int y) { return p[y * w + x]; } };
static Plane plane_of(int w, int h, int turn, int extra) {
  return {w, h, (turn == 90 || turn == 270 ? h : w) + extra, static_cast<uint16_t>(turn)};
}
static size_t cells(const Plane& p) { return static_cast<size_t>(p.stride) * (p.turn == 90 || p.turn == 270 ? p.w : p.h); }
// Where a picture turned clockwise has its upright pixel, from the plain rule.
static size_t place(const Plane& p, int x, int y) {
  int mx = x, my = y;
  if (p.turn == 90) { mx = p.h - 1 - y; my = x; }
  if (p.turn == 180) { mx = p.w - 1 - x; my = p.h - 1 - y; }
  if (p.turn == 270) { mx = y; my = p.w - 1 - x; }
  return static_cast<size_t>(my) * p.stride + mx;
}
static int part(uint16_t p, int c) { return c == 0 ? p >> 11 : c == 1 ? p >> 5 & 63 : p & 31; }

static double smooth(Upright& u, const Rect& a, double x, double y, int c) {
  const auto clamp = [](double v, double top) { return v < 0 ? 0 : v > top ? top : v; };
  x = clamp(x, a.w - 1); y = clamp(y, a.h - 1);
  const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
  const int x1 = x0 + 1 < a.w ? x0 + 1 : x0, y1 = y0 + 1 < a.h ? y0 + 1 : y0;
  const double fx = x - x0, fy = y - y0;
  const auto v = [&](int px, int py) { return static_cast<double>(part(u.at(a.x + px, a.y + py), c)); };
  return (v(x0, y0) * (1 - fx) + v(x1, y0) * fx) * (1 - fy) + (v(x0, y1) * (1 - fx) + v(x1, y1) * fx) * fy;
}

int main() {
  // Where the Bridge puts a 16:9 camera on each panel (FFmpeg's own numbers).
  CHECK(same(contained(752, 424, 1280, 800), 0, 40, 1280, 720));
  CHECK(same(contained(672, 378, 1280, 720), 0, 0, 1280, 720));
  CHECK(same(contained(552, 310, 1024, 592), 0, 8, 1024, 576));
  CHECK(same(contained(672, 378, 720, 720), 0, 156, 720, 406));
  CHECK(same(contained(448, 252, 800, 480), 0, 14, 800, 450));
  CHECK(same(contained(448, 252, 480, 800), 0, 264, 480, 270));
  CHECK(same(contained(448, 252, 480, 480), 0, 104, 480, 270));
  // A radar's own shape, and none.
  CHECK(same(contained(448, 300, 480, 480), 0, 78, 480, 322));
  CHECK(same(contained(0, 0, 480, 480), 0, 0, 0, 0));
  // The popup's part of a full picture.
  CHECK(same(covered({0, 0, 480, 270}, 448, 252), 0, 0, 480, 270));
  CHECK(same(covered({0, 0, 480, 360}, 448, 252), 0, 45, 480, 270));
  CHECK(same(covered({0, 40, 1280, 720}, 752, 424), 1, 40, 1277, 720));

  std::srand(7);
  const int turns[] = {0, 90, 180, 270};
  for (int from_turn : turns) for (int to_turn : turns) for (int size = 0; size < 5; ++size) {
    const int sizes[5][4] = {{94, 53, 160, 90}, {160, 90, 94, 53}, {61, 47, 61, 47}, {40, 30, 41, 90}, {33, 80, 7, 9}};
    const int sw = sizes[size][0], sh = sizes[size][1], tw = sizes[size][2], th = sizes[size][3];
    Upright u{sw + 6, sh + 9, {}};
    u.p.resize(static_cast<size_t>(u.w) * u.h);
    for (int y = 0; y < u.h; ++y) for (int x = 0; x < u.w; ++x) {
      u.at(x, y) = static_cast<uint16_t>((x * 31 / u.w) << 11 | (y * 63 / u.h) << 5 | ((x / 5 + y / 7) % 2 ? 31 : 3));
    }
    const bool swapped = (size + from_turn / 90) % 2;
    const Plane from = plane_of(u.w, u.h, from_turn, 10), to = plane_of(tw + 12, th + 20, to_turn, 3);
    const Rect a{2, 5, sw, sh}, b{8, 6, tw, th};
    std::vector<uint16_t> source_memory(cells(from), 0xDEAD), memory(cells(to), 0xBEEF);
    for (int y = 0; y < u.h; ++y) for (int x = 0; x < u.w; ++x) {
      const uint16_t p = u.at(x, y);
      source_memory[place(from, x, y)] = swapped ? static_cast<uint16_t>(p << 8 | p >> 8) : p;
    }
    // Not a byte more than asked for (behind it a guard).
    const size_t bytes = work_bytes(b);
    std::vector<uint32_t> work(bytes / 4 + 3, 0x5A5A5A5A);
    CHECK(draw(source_memory.data(), from, a, swapped, 0, memory.data(), to, b, work.data()));
    for (size_t i = (bytes + 3) / 4; i < work.size(); ++i) CHECK(work[i] == 0x5A5A5A5A);
    std::vector<bool> written(memory.size());
    for (int y = 0; y < th; ++y) for (int x = 0; x < tw; ++x) {
      const size_t at = place(to, b.x + x, b.y + y);
      written[at] = true;
      const double sx = (x + 0.5) * sw / tw - 0.5, sy = (y + 0.5) * sh / th - 0.5;
      for (int c = 0; c < 3; ++c) {
        const double off = part(memory[at], c) - smooth(u, a, sx, sy, c);
        // Shares of 1/32 and whole steps: under two of blue's 28 here, and rounded down twice.
        if (off > 1.8 || off < -3.8) { std::printf("turn %d to %d, size %d, %d,%d part %d: off by %f\n", from_turn, to_turn, size, x, y, c, off); return 1; }
        // The same size is the same picture.
        if (sw == tw && sh == th) CHECK(memory[at] == u.at(a.x + x, a.y + y));
      }
    }
    for (size_t i = 0; i < memory.size(); ++i) CHECK(written[i] || memory[i] == 0xBEEF);
    // The bars: black all around, the picture untouched, the memory's rest too.
    std::vector<uint16_t> before = memory;
    clear_around(memory.data(), to, b);
    std::vector<bool> inside(memory.size());
    for (int y = 0; y < to.h; ++y) for (int x = 0; x < to.w; ++x) inside[place(to, x, y)] = true;
    for (size_t i = 0; i < memory.size(); ++i) CHECK(memory[i] == (written[i] ? before[i] : inside[i] ? 0 : 0xBEEF));
  }

  // The popup's round corners carry the card's color: none of it in the full screen.
  for (int turn : turns) for (int radius : {0, 12, 28}) {
    const int w = 224, h = 126, r = radius, d = 2 * r;
    std::vector<uint16_t> popup(w * h, 0x7BEF);
    for (int y = 0; y < r; ++y) for (int x = 0; x < r; ++x) {
      const int dx = d - 1 - 2 * x, dy = d - 1 - 2 * y;
      if (dx * dx + dy * dy <= d * d) continue;
      popup[y * w + x] = popup[y * w + w - 1 - x] = popup[(h - 1 - y) * w + x] = popup[(h - 1 - y) * w + w - 1 - x] = 0xF800;
    }
    const Plane to = plane_of(320, 200, turn, 0);
    const Rect at = contained(w, h, 320, 200);
    CHECK(same(at, 0, 10, 320, 180));
    std::vector<uint16_t> memory(cells(to), 1);
    std::vector<uint32_t> work(work_bytes(at) / 4 + 1);
    CHECK(draw(popup.data(), {w, h, w, 0}, {0, 0, w, h}, false, r, memory.data(), to, at, work.data()));
    clear_around(memory.data(), to, at);
    int bars = 0;
    for (uint16_t p : memory) { CHECK(p == 0x7BEF || p == 0); bars += p == 0; }
    CHECK(bars == 320 * 20);
  }

  // Outside either picture nothing is read or written.
  uint16_t one = 0;
  uint32_t work[64];
  CHECK(!draw(&one, {1, 1, 1, 0}, {0, 0, 2, 1}, false, 0, &one, {1, 1, 1, 0}, {0, 0, 1, 1}, work));
  CHECK(!draw(&one, {1, 1, 1, 0}, {0, 0, 1, 1}, false, 0, &one, {1, 1, 1, 0}, {0, 1, 1, 1}, work));
  CHECK(!draw(&one, {1, 1, 1, 0}, {0, 0, 1, 1}, false, 0, &one, {1, 1, 1, 0}, {}, work));
  std::puts("ok");
  return 0;
}
`;
const ran = compileAndRun({label: 'The camera picture between two views', harness});
if (ran !== null) assert.match(ran, /^ok$/m);
console.log('Camera switch: the last picture lies where the other view\'s video lies, in every turn, without the popup\'s corners');
