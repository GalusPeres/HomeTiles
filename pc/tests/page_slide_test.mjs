// The page that follows the finger (platform/src/page_slide_picture.h): every
// picture of a slide against what it should show, pixel by pixel, for the
// panel as it is, turned by 180 degrees and upright both ways, for all six
// ways a page comes, with and without a head that stays. Needs clang or gcc.
//   node tests/page_slide_test.mjs [HomeTiles folder, default the one above]
import { mkdtempSync, writeFileSync, rmSync } from 'node:fs';
import { spawnSync } from 'node:child_process';
import { tmpdir } from 'node:os';
import { dirname, join, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const here = dirname(fileURLToPath(import.meta.url)), root = resolve(here, '..');
const hometiles = resolve(process.argv[2] || join(root, '..'));
const work = mkdtempSync(join(tmpdir(), 'page-slide-'));
const source = join(work, 'test.cpp'), program = join(work, process.platform === 'win32' ? 'test.exe' : 'test');
writeFileSync(source, String.raw`
#include <cstdio>
#include <cstdlib>
#include <random>
#include "platform/src/page_slide_picture.h"

static constexpr int W = 96, H = 64;  // the panel
struct Screen { bool turned, flipped; int w() const { return turned ? H : W; } int h() const { return turned ? W : H; }
  // device_linux_panel.cpp put() and put_turned()
  int at(int x, int y) const {
    if (!turned) return flipped ? (H - 1 - y) * W + (W - 1 - x) : y * W + x;
    return flipped ? x * W + (W - 1 - y) : (H - 1 - x) * W + y;
  } };
static int fail(const char* what, int a, int b, int c, int d) { std::printf("FAILED: %s (%d %d %d %d)\n", what, a, b, c, d); std::exit(1); }

int main() {
  std::mt19937 random(5);
  constexpr uint16_t kGround = 0x1234, kEdge = 0xABCD;
  int pictures = 0;
  for (int lay = 0; lay < 4; ++lay) for (int w = 0; w < 6; ++w) for (int head : {0, 12}) for (int pulled = 0; pulled < 2; ++pulled) {
    const Screen s{(lay & 1) != 0, (lay & 2) != 0};
    const PageWay way = static_cast<PageWay>(w);
    const int sw = s.w(), sh = s.h(), strip = 16;
    std::vector<uint16_t> shown(W * H), from(sw * sh), to(sw * sh);
    for (auto& p : from) p = static_cast<uint16_t>(random() & 0x7FFF);
    for (auto& p : to) p = static_cast<uint16_t>(0x8000 | (random() & 0x7FFF));
    for (int y = 0; y < sh; ++y) for (int x = 0; x < sw; ++x) shown[s.at(x, y)] = from[y * sw + x];
    PageSlidePicture slide;
    if (!slide.begin(shown.data(), W, H, !s.turned, s.turned != s.flipped, way, head, strip, kGround, kEdge, pulled != 0)) fail("begin", lay, w, head, pulled);
    // The rim of a page that is pushed up or down.
    if (way_is_upright(way)) for (int i = 0; i < 2; ++i) for (int x = 0; x < sw; ++x) from[((way == PageWay::FromBelow ? sh - 2 : head) + i) * sw + x] = kEdge;
    // And of one that goes off to the side.
    if (way == PageWay::OffRight || way == PageWay::OffLeft) for (int i = 0; i < 2; ++i) for (int y = head; y < sh; ++y) from[y * sw + (way == PageWay::OffLeft ? sw - 2 : 0) + i] = kEdge;
    const int length = way_is_upright(way) ? sh - head : sw;
    const auto check = [&](int d, bool open, bool new_head) {
      ++pictures;
      for (int y = 0; y < sh; ++y) for (int x = 0; x < sw; ++x) {
        const auto old_page = [&](int px, int py) { return from[py * sw + px]; };
        const auto new_page = [&](int px, int py) -> uint16_t { return open ? to[py * sw + px] : kGround; };
        uint16_t want;
        if (y < head) want = new_head ? to[y * sw + x] : from[y * sw + x];
        else if (way == PageWay::FromRight) want = x < sw - d ? old_page(x + d, y) : new_page(x - (sw - d), y);
        else if (way == PageWay::FromLeft) want = x < d ? new_page(x + sw - d, y) : old_page(x - d, y);
        else if (way == PageWay::OffRight) want = x < d ? new_page(x, y) : old_page(x - d, y);
        else if (way == PageWay::OffLeft) want = x < sw - d ? old_page(x + d, y) : new_page(x, y);
        else if (way == PageWay::FromBelow) want = y + d < sh ? old_page(x, y + d) : new_page(x, y);
        else want = y - d >= head ? old_page(x, y - d) : new_page(x, y);
        if (shown[s.at(x, y)] != want) fail("a pixel", lay, w, d, y * 1000 + x);
      }
    };
    uint32_t us = 1000000;
    slide.follow(9, us, true);
    for (int i = 0; i < 60; ++i) slide.picture(us += 16667);
    check(9, false, false);
    if (pulled) {
      slide.settle(false, 0, us);
      while (!slide.settled(us)) slide.picture(us += 16667);
      check(0, false, false);
      slide.end(false);
      check(0, false, false);
      continue;
    }
    for (int y = 0; y < sh; ++y) for (int x = 0; x < sw; ++x) slide.canvas()[s.at(x, y)] = to[y * sw + x];
    slide.drawn();
    slide.open();
    for (int d : {9, 10, 11, 13, length / 2 + 3, length - 1}) {
      slide.follow(d, us, true);
      for (int i = 0; i < 80; ++i) slide.picture(us += 16667);
      check(d, true, d * 2 > length);
    }
    const bool forward = (lay + w) % 2 == 0;
    slide.settle(forward, 500, us);
    while (!slide.settled(us)) slide.picture(us += 16667);
    if (slide.picture(us += 16667)) fail("a picture without a change", lay, w, head, 0);
    slide.end(forward);
    for (int y = 0; y < sh; ++y) for (int x = 0; x < sw; ++x) if (shown[s.at(x, y)] != (forward ? to : from)[y * sw + x]) fail("the page that stays", lay, w, y, x);
  }
  // Nobody asks for pictures (a hidden page): it is over after a moment.
  std::vector<uint16_t> shown(W * H, 0);
  PageSlidePicture slide;
  slide.begin(shown.data(), W, H, true, false, PageWay::FromRight, 0, 16, 0, 0, false);
  slide.open();
  slide.settle(true, 0, 5000000);
  if (slide.settled(5100000) || !slide.settled(5700000)) fail("a hidden page", 0, 0, 0, 0);
  std::printf("page slide: ok, %d pictures\n", pictures);
}
`);
const args = ['-std=c++20', '-O1', '-Wall', '-I', root, '-I', hometiles, source, '-o', program];
let built = null;
for (const cxx of ['clang++', 'g++']) {
  built = spawnSync(cxx, args, { encoding: 'utf8' });
  if (!built.error) break;
}
if (built.error) { console.log('SKIP: no clang++ or g++'); process.exit(0); }
if (built.status !== 0) { console.error(built.stderr); process.exit(1); }
const run = spawnSync(program, { encoding: 'utf8' });
process.stdout.write(run.stdout + run.stderr);
rmSync(work, { recursive: true, force: true });
process.exit(run.status ?? 1);
