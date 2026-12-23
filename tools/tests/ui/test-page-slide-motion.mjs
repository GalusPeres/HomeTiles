// The page follows the finger (user 2026-12-23: a phone's whole picture goes
// with it, here the new page was simply there). The panel's interrupt asks for
// the place once per picture, so it has to move evenly, end exactly at an end
// and never overshoot; and the picture put together from two framebuffers has
// to be exactly what both pages side by side would show.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({
  label: 'page slide',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "src/ui/navigation/page_slide_motion.h"
#include "src/devices/common/p4_dsi_slide_frame.h"
using namespace page_slide;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main() {
  constexpr uint32_t kPicture = 14564;  // us, the V2's panel
  // Follows, within the limit until the page is drawn, and catches up.
  Motion m;
  m.begin(1280, 160);
  uint32_t now = 1000;
  m.follow(700);
  for (int i = 0; i < 20; ++i) { const int32_t at = m.next(now += kPicture); CHECK(at >= 0 && at <= 160); }
  CHECK(m.place() == 160);
  m.open();
  m.follow(700);
  int32_t before = m.place();
  for (int i = 0; i < 20; ++i) { const int32_t at = m.next(now += kPicture); CHECK(at >= before && at <= 700); before = at; }
  CHECK(m.place() == 700);
  m.follow(-50);
  for (int i = 0; i < 20; ++i) m.next(now += kPicture);
  CHECK(m.place() == 0);
  // One pixel is a way too.
  m.follow(1); m.next(now += kPicture); CHECK(m.place() == 1);
  // Every start, end and speed: monotonic, exact end, within the longest time.
  for (int32_t start : {0, 1, 60, 400, 1279, 1280}) for (bool forward : {false, true}) for (int32_t speed : {-2000, 0, 200, 1500, 9000}) {
    Motion s;
    s.begin(1280, 1280);
    s.follow(start);
    for (int i = 0; i < 40; ++i) s.next(now += kPicture);
    CHECK(s.place() == start);
    s.settle(forward, speed, now);
    const int32_t end = forward ? 1280 : 0;
    int32_t last = start;
    int pictures = 0;
    while (!s.settled()) {
      const int32_t at = s.next(now += kPicture);
      CHECK(forward ? at >= last && at <= end : at <= last && at >= end);
      last = at;
      CHECK(++pictures <= 16);
    }
    CHECK(s.place() == end);
    s.follow(33);  // a late point of the finger changes nothing any more
    CHECK(s.next(now += kPicture) == end);
  }
  // Another touch: at the end with the next picture.
  { Motion j; j.begin(1280, 1280); j.settle(true, 0, now); j.next(now += kPicture); j.jump(); CHECK(j.next(now += kPicture) == 1280 && j.settled()); }
  // The clock wraps every 71 minutes.
  { Motion w; w.begin(1280, 1280); uint32_t t = 0xFFFFF000U; w.settle(true, 0, t); int n = 0; while (!w.settled()) { w.next(t += kPicture); CHECK(++n <= 16); } }

  // The finger's speed: steady, rested before the lift, and one point only.
  Speed v;
  CHECK(v.at(0) == 0);
  for (int i = 0; i < 12; ++i) v.add(1000 - i * 16, 100 + i * 8);
  CHECK(v.at(190) == -2000);
  CHECK(v.at(188 + 71) == 0);
  v.clear(); v.add(5, 10); CHECK(v.at(11) == 0);
  // Lies still: the same point again and again (the S3's touch chip).
  v.clear(); v.add(100, 0); v.add(160, 40); for (int i = 1; i < 6; ++i) v.add(160 + i % 2, 40 + i * 9);
  CHECK(!v.rested(105) && v.rested(120));
  // Like on a phone (user 2026-12-23): held and let go, the page springs back
  // unless it is more than half there; a flick turns it.
  const auto let_go = [](int32_t moved, int32_t speed, uint32_t held, bool rested) {
    Release r; r.moved = moved; r.place = moved - 12; r.length = 1280; r.speed = speed; r.held_ms = held; r.rested = rested;
    return turns(r, 48);
  };
  CHECK(!let_go(300, 0, 900, true) && !let_go(600, 0, 900, true) && let_go(660, 0, 900, true));
  CHECK(!let_go(300, 200, 900, false) && let_go(300, 900, 900, false));
  CHECK(let_go(60, 900, 120, false) && !let_go(25, 900, 120, false));
  // A flick whose last points were the same: by its whole way.
  CHECK(let_go(60, 0, 130, false) && !let_go(60, 0, 130, true) && !let_go(60, 0, 400, false));
  // Pulled back at the end: back, also from far over.
  CHECK(!let_go(900, -900, 700, false) && let_go(900, -100, 700, false) && !let_go(60, -100, 130, false));

  // The picture: every offset, against both pages in one long one.
  constexpr uint32_t kRow = 1600, kRows = 1280, kBytes = kRow * kRows;
  static_assert(kBytes % p4_dsi_slide::kBurstBytes == 0, "the frame is whole bursts");
  std::vector<uint8_t> a(kBytes), b(kBytes), seen(kBytes);
  for (uint32_t i = 0; i < kBytes; ++i) { a[i] = static_cast<uint8_t>(i * 7 + i / 1600); b[i] = static_cast<uint8_t>(i * 13 + 5 + i / 1600); }
  alignas(64) uint8_t seam[p4_dsi_slide::kBurstBytes];
  long frames = 0;
  for (uint32_t rows = 0; rows < kRows; ++rows) {
    const p4_dsi_slide::Frame f = p4_dsi_slide::compose(a.data(), b.data(), rows, kRow, kBytes, seam,
        [](uint8_t* to, const uint8_t* from, uint32_t bytes) { std::memcpy(to, from, bytes); });
    CHECK(f.count >= 1 && f.count <= 3);
    uint32_t at = 0;
    for (uint32_t i = 0; i < f.count; ++i) {
      CHECK(f.pieces[i].bytes > 0 && f.pieces[i].bytes % p4_dsi_slide::kBurstBytes == 0);
      CHECK(at + f.pieces[i].bytes <= kBytes);
      const uint8_t* from = f.pieces[i].from;
      CHECK((from >= a.data() && from + f.pieces[i].bytes <= a.data() + kBytes) ||
            (from >= b.data() && from + f.pieces[i].bytes <= b.data() + kBytes) || from == seam);
      // The DMA reads 64 bit at a time.
      CHECK(from == seam || ((from - (from >= a.data() && from < a.data() + kBytes ? a.data() : b.data())) % 64) == 0);
      std::memcpy(seen.data() + at, from, f.pieces[i].bytes);
      at += f.pieces[i].bytes;
    }
    CHECK(at == kBytes);
    const uint32_t skipped = rows * kRow;
    CHECK(std::memcmp(seen.data(), a.data() + skipped, kBytes - skipped) == 0);
    CHECK(skipped == 0 || std::memcmp(seen.data() + kBytes - skipped, b.data(), skipped) == 0);
    if (rows == 0) CHECK(f.count == 1 && f.pieces[0].from == a.data());
    ++frames;
  }
  std::printf("ok %ld\n", frames);
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), 'ok 1280', out);
console.log('page slide: motion, speed and 1280 pictures put together exactly');
