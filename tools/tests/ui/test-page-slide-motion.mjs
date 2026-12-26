// The page follows the finger (user 2026-12-23: a phone's whole picture goes
// with it, here the new page was simply there). The panel's interrupt asks for
// the place once per picture, so it has to move evenly, end exactly at an end
// and never overshoot; and the picture put together from two framebuffers has
// to be exactly what both pages side by side would show.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({
  label: 'page slide',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <random>
#include <utility>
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
  m.follow(700, now);
  for (int i = 0; i < 20; ++i) { const int32_t at = m.next(now += kPicture); CHECK(at >= 0 && at <= 160); }
  CHECK(m.place() == 160);
  m.open();
  m.follow(700, now);
  int32_t before = m.place();
  for (int i = 0; i < 40; ++i) { const int32_t at = m.next(now += kPicture); CHECK(at >= before - 1 && at <= 702); before = at; }
  CHECK(m.place() == 700);
  m.go(-50, now);
  for (int i = 0; i < 40; ++i) m.next(now += kPicture);
  CHECK(m.place() == 0);
  // One pixel is a way too.
  m.go(1, now); for (int i = 0; i < 40; ++i) m.next(now += kPicture); CHECK(m.place() == 1);
  // Every start, end and speed: monotonic, exact end, within the longest time.
  for (int32_t start : {0, 1, 60, 400, 1279, 1280}) for (bool forward : {false, true}) for (int32_t speed : {-2000, 0, 200, 1500, 9000}) {
    Motion s;
    s.begin(1280, 1280);
    s.go(start, now);
    for (int i = 0; i < 80; ++i) s.next(now += kPicture);
    CHECK(s.place() == start);
    s.settle(forward, speed, now);
    const int32_t end = forward ? 1280 : 0;
    int32_t last = start;
    int pictures = 0;
    while (!s.settled()) {
      const int32_t at = s.next(now += kPicture);
      CHECK(forward ? at >= last && at <= end : at <= last && at >= end);
      last = at;
      CHECK(++pictures <= 10);
    }
    CHECK(s.place() == end);
    s.follow(33, now);  // a late point of the finger changes nothing any more
    CHECK(s.next(now += kPicture) == end);
  }
  // The run after the finger is short (user 2026-12-23: swiping was to be
  // quicker; 210 and 150 ms until b26): how many pictures until it is there,
  // and until nine tenths of the way are done.
  const auto run_out = [&](int32_t width, uint32_t picture, int& near_end) {
    Motion q;
    q.begin(width, width);
    q.settle(true, 1500, now);
    int pictures = 0;
    near_end = 0;
    while (!q.settled()) {
      ++pictures;
      if (q.next(now += picture) * 10 >= width * 9 && !near_end) near_end = pictures;
    }
    return pictures;
  };
  { int near_end; CHECK(run_out(1280, kPicture, near_end) == 10 && near_end <= 6); CHECK(run_out(480, 23655, near_end) == 6 && near_end <= 3); }
  // Another touch: at the end with the next picture.
  { Motion j; j.begin(1280, 1280); j.settle(true, 0, now); j.next(now += kPicture); j.jump(); CHECK(j.next(now += kPicture) == 1280 && j.settled()); }
  // The clock wraps every 71 minutes.
  { Motion w; w.begin(1280, 1280); uint32_t t = 0xFFFFF000U; w.settle(true, 0, t); int n = 0; while (!w.settled()) { w.next(t += kPicture); CHECK(++n <= 16); } }

  // The finger as the panels see it: a chip with 60 or 100 points a second that
  // tremble, read every 9 to 13 ms, and pictures at a pace of their own. The
  // page moves evenly, stays close behind and hardly shoots over a stop. b20
  // went most of the way to the newest point: 3.3 pixels of unevenness.
  const auto drag = [&](int chip_hz, uint32_t picture, int kind, double& uneven, int& over, double& rest, bool direct = false) {
    unsigned seed = 7;
    const auto random = [&] { seed = seed * 1103515245U + 12345U; return (seed >> 16 & 0x7FFFU) / 32767.0; };
    const auto finger = [&](double t) {
      if (kind == 0) return 500.0 + 260.0 * std::sin(2 * 3.14159 * 0.6 * t) + 30.0 * std::sin(2 * 3.14159 * 1.3 * t);
      if (kind == 1) return 300.0 + 800.0 * (t < 0.3 ? t : 0.3);
      return 300.0;
    };
    Motion f;
    f.begin(1280, 1280, direct ? kAtTheFinger : Follow{});
    uint32_t read_at = 5000, shown_at = 9000;
    std::vector<int32_t> places;
    std::vector<double> truth;
    double noise = 0;
    long sample = -1;
    f.go(static_cast<int32_t>(finger(0)), 0);
    for (int i = 0; i < 30; ++i) f.next(shown_at - (30 - i) * 200);
    for (; shown_at < 2500000U; shown_at += picture) {
      for (; read_at <= shown_at; read_at += 9000 + static_cast<uint32_t>(random() * 4000)) {
        const long chip = static_cast<long>(read_at / 1e6 * chip_hz);
        if (chip != sample) { sample = chip; noise = (random() + random() + random() - 1.5) * (direct ? 0.7 : 3); }
        f.follow(static_cast<int32_t>(std::lround(finger(static_cast<double>(chip) / chip_hz) + noise)), read_at);
      }
      places.push_back(f.next(shown_at));
      truth.push_back(finger(shown_at / 1e6));
    }
    uneven = rest = 0;
    over = 0;
    for (size_t i = 22; i < places.size(); ++i) {
      uneven += std::fabs((places[i] - 2.0 * places[i - 1] + places[i - 2]) - (truth[i] - 2 * truth[i - 1] + truth[i - 2])) / (places.size() - 22);
      rest += std::abs(places[i] - places[i - 1]) / static_cast<double>(places.size() - 22);
      if (places[i] - 540 > over) over = places[i] - 540;
      CHECK(kind != 0 || std::fabs(places[i] - truth[i]) < (direct ? 32 : 60));
    }
    return 0;
  };
  for (int chip : {60, 100}) for (uint32_t picture : {14564U, 23655U}) {
    double uneven, rest; int over;
    if (drag(chip, picture, 0, uneven, over, rest)) return 1;
    std::fprintf(stderr, "chip %d picture %u: uneven %.2f", chip, picture, uneven);
    CHECK(uneven < (picture < 20000U ? 1.6 : 2.4));
    if (drag(chip, picture, 1, uneven, over, rest)) return 1;
    std::fprintf(stderr, ", over %d", over);
    CHECK(over <= 24);
    if (drag(chip, picture, 2, uneven, over, rest)) return 1;
    std::fprintf(stderr, ", rest %.2f\n", rest);
    CHECK(rest < 0.25);
  }

  // The finger stops and stays on the glass: the page stops with it. It ran on
  // for up to 15 pixels and crept back for half a second, on every panel and in
  // the live demo (user 2026-12-26: "als wuerde der Touch immer zu weit gehen").
  // A mouse stops dead, a finger within some 60 ms; chips tell of it every 8 to
  // 24 ms and tremble by a pixel.
  for (bool direct : {false, true}) for (double hz : {53.0, 60.0, 68.7, 144.0}) for (double speed : {-500.0, 150.0, 300.0, 500.0, 900.0}) {
    double past = 0;
    int worst = 0;
    unsigned seed = 3;
    const auto random = [&] { seed = seed * 1103515245U + 12345U; return (seed >> 16 & 0x7FFFU) / 32767.0; };
    constexpr int kDrags = 60;
    for (int k = 0; k < kDrags; ++k) {
      const double brake = (k % 3) * 0.03, stop = 0.5, start = speed < 0 ? 900 : 100;
      const auto finger = [&](double t) {
        const double u = t <= stop ? 0 : brake > 0 ? std::min(1.0, (t - stop) / brake) : 1;
        return start + speed * (std::max(0.0, std::min(t, stop)) + brake * (u - u * u / 2));
      };
      Motion f;
      f.begin(1280, 1280, direct ? kAtTheFinger : Follow{});
      const double end = finger(9);
      double read = 0, shown = random() * 0.014;
      int32_t far = speed < 0 ? 1280 : 0, last = 0;
      for (double t = 0; t < 1.4; t += 0.0005) {
        const uint32_t us = 1000000U + static_cast<uint32_t>(t * 1e6);
        if (t >= read) { read += 0.008 + 0.016 * random(); f.follow(static_cast<int32_t>(std::lround(finger(t - 0.006) + random() * 2 - 1)), us); }
        if (t < shown) continue;
        shown += 1 / hz;
        last = f.next(us);
        if (t > stop) far = speed < 0 ? std::min(far, last) : std::max(far, last);
      }
      const int beyond = static_cast<int>(std::lround(speed < 0 ? end - far : far - end));
      past += std::max(beyond, 0) / static_cast<double>(kDrags);
      worst = std::max(worst, beyond);
      CHECK(std::fabs(last - end) <= 2);
    }
    std::fprintf(stderr, "stops: %s %5.1f Hz %5.0f px/s: %.1f px past the finger, at most %d\n", direct ? "direct" : "calm  ", hz, speed, past, worst);
    CHECK(past <= 4.0 && worst <= 14);
  }

  // The Guition S3 since b35: its points are at the finger and tremble by a
  // third of a pixel (touch_direct.h), so its page follows directly.
  { double uneven, rest; int over;
    if (drag(100, 23655U, 0, uneven, over, rest, true)) return 1;
    CHECK(uneven < 2.4);
    if (drag(100, 23655U, 1, uneven, over, rest, true)) return 1;
    CHECK(over <= 24);
    if (drag(100, 23655U, 2, uneven, over, rest, true)) return 1;
    CHECK(rest < 0.25);
    // A finger that rested and then goes slowly, 60 pixels a second: how far
    // the page is behind it, 120 to 220 ms later.
    const auto behind = [&](const Follow& follow) {
      Motion p; p.begin(480, 480, follow);
      const auto finger = [](uint32_t us) { return us < 600000U ? 100.0 : 100 + 60 * (us - 600000U) / 1e6; };
      uint32_t read = 1000, shown = 2000; double sum = 0; int n = 0;
      for (; shown < 820000U; shown += 23655U) {
        for (; read <= shown; read += 9500U) p.follow(static_cast<int32_t>(std::lround(finger(read))), read);
        const int32_t at = p.next(shown);
        if (shown > 720000U) { sum += finger(shown) - at; ++n; }
      }
      return sum / n / 60 * 1000;
    };
    std::fprintf(stderr, "slow finger: page %.0f ms behind, calm page %.0f\n", behind(kAtTheFinger), behind(Follow{}));
    CHECK(behind(kAtTheFinger) < 35 && behind(Follow{}) > 80);
  }

  // The start on a chip that holds a finger back and then gives its way in one
  // or two leaps (Waveshare 4B with b72, its log and the user's video: the page
  // shot 130 pixels ahead and came back). The points before the page moved are
  // the log's, then the finger goes on at speeds of the same log. The page never
  // turns back under a finger that goes on, is hardly ahead of it, and is with
  // it after a tenth of a second.
  {
    struct Point { int ms, place; };
    const std::vector<std::vector<Point>> starts = {
      {{0, 0}, {101, 0}, {118, 39}, {135, 73}}, {{0, 0}, {101, 6}, {118, 20}, {135, 75}}, {{0, 0}, {118, 16}, {135, 49}},
      {{0, 0}, {67, 10}, {84, 57}}, {{0, 0}, {84, 6}, {101, 70}}, {{0, 0}, {135, 3}, {152, 15}, {169, 21}}, {{0, 0}, {51, 3}, {67, 80}},
      {{0, 0}, {15, 7}, {39, 16}, {55, 36}, {71, 65}}, {{0, 0}, {27, 42}}};
    std::minstd_rand random(11);
    int32_t back = 0, ahead = 0, behind = 0;
    for (const auto& start : starts) for (int speed : {120, 300, 480, 900, 1500}) for (const Follow& follow : {Follow{}, kAtTheFinger}) for (int turn = 0; turn < 20; ++turn) {
      Motion s;
      s.begin(720, 160, follow);
      const uint32_t t0 = now;
      for (const Point& p : start) s.follow(p.place, t0 + p.ms * 1000);
      double place = start.back().place, chip = start.back().ms * 1000.0 + 16700;
      double read = start.back().ms * 1000.0 + 6000 + random() % 9000, picture = start.back().ms * 1000.0 + 7000 + random() % 16885;
      const double drawn = picture + 24000;
      int32_t at = 0, last_told = start.back().place;
      for (int i = 0; i < 14; ++i, picture += 16885) {
        for (; read <= picture; read += 8000 + random() % 3000) {
          for (; chip <= read; chip += 16700) place += speed * 0.0167;
          const int32_t told = static_cast<int32_t>(std::lround(place));
          if (told != last_told) s.follow(last_told = told, t0 + static_cast<uint32_t>(read));
        }
        if (picture > drawn) s.open();
        const int32_t next = s.next(t0 + static_cast<uint32_t>(picture));
        back = std::max(back, at - next);
        ahead = std::max(ahead, next - last_told - speed / 40);
        if (i == 6) behind = std::max(behind, last_told - next - speed / 40);
        at = next;
      }
      now = t0 + 600000;
    }
    std::fprintf(stderr, "leaps at the start: back %d, ahead %d, behind %d\n", static_cast<int>(back), static_cast<int>(ahead), static_cast<int>(behind));
    CHECK(back <= 1);
    CHECK(ahead <= 14);  // a finger that slows down from 1500 to 120 at once
    CHECK(behind <= 12);
  }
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
  // A slow finger goes less than a pixel from one reading to the next: it
  // moves all the same (30 pixels a second, read every 8 ms).
  v.clear(); for (int i = 0; i < 100; ++i) v.add(i * 8 * 30 / 1000, i * 8);
  CHECK(!v.held(99 * 8) && !v.held(99 * 8 + 150) && v.held(99 * 8 + 420));
  // Held, trembling by two pixels.
  v.clear(); v.add(0, 0); v.add(90, 60); for (int i = 1; i < 45; ++i) v.add(90 + i % 3 - 1, 60 + i * 8);
  CHECK(v.held(60 + 45 * 8));
  // Like on a phone (user 2026-12-23): held and let go, the page springs back
  // unless it is more than half there; a flick turns it.
  const auto let_go = [](int32_t moved, int32_t speed, uint32_t held, bool still) {
    Release r; r.moved = moved; r.place = moved - 12; r.length = 1280; r.speed = speed; r.held_ms = held; r.rested = r.held = still;
    return turns(r, 48);
  };
  // Pulled slowly and let go, without holding it (user 2026-12-23 on b27: "wenn
  // ich langsam ziehe, wird das Wischen nicht genommen"): every one of these
  // sprang back. Place at the lift, its speed, the time since the slide began.
  for (const auto& slow : {std::pair<int, int>{95, 0}, {66, 0}, {30, 0}, {107, 131}, {125, -16}, {98, 84}, {104, -16}, {156, 163}, {131, 48}, {171, 278},
                           {60, 0}, {48, 145}, {62, -15}, {53, 80}, {88, 16}}) {
    Release r; r.place = slow.first; r.moved = slow.first + 48; r.length = 1280; r.speed = slow.second; r.held_ms = 700; r.rested = slow.second == 0;
    CHECK(turns(r, 48));
    r.rested = r.held = true; r.speed = 0;
    CHECK(!turns(r, 48));  // held there: back
  }
  for (const auto& slow : {std::pair<int, int>{73, 62}, {111, 250}, {52, 77}, {72, 174}, {34, 111}}) {
    Release r; r.place = slow.first; r.moved = slow.first + 32; r.length = 480; r.speed = slow.second; r.held_ms = 700;
    CHECK(turns(r, 32));
  }
  CHECK(!let_go(300, 0, 900, true) && !let_go(600, 0, 900, true) && let_go(660, 0, 900, true));
  CHECK(let_go(300, 200, 900, false) && let_go(300, 900, 900, false));
  CHECK(let_go(60, 900, 120, false) && !let_go(25, 900, 120, false));
  // A short flick (S3 b35: 14 pixels in 60 ms, 304 a second) turns the page
  // where the places are the finger's own; elsewhere the last one before a lift
  // may be a jump of the chip.
  { Release r; r.moved = r.place = 14; r.length = 480; r.speed = 304; r.held_ms = 60;
    CHECK(!turns(r, 32)); r.direct = true; CHECK(turns(r, 32));
    r.moved = r.place = 9; CHECK(!turns(r, 32)); r.moved = r.place = 14; r.speed = 100; r.held_ms = 200; CHECK(!turns(r, 32)); }
  // A flick whose last points were the same: by its whole way.
  CHECK(let_go(60, 0, 130, false) && !let_go(60, 0, 400, true) && let_go(60, 0, 400, false));
  // The whole way of a swipe in a short touch turns the page, however fast (S3
  // b20: 49 pixels in 204 ms went back).
  CHECK(let_go(49, 0, 204, false) && !let_go(47, 0, 204, false));
  // A finger set down for the next swipe between two readings is a lift.
  CHECK(another_touch(20, -287, 10, 480) && !another_touch(20, -60, 10, 480) && !another_touch(200, 60, 60, 480));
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
  // A folder goes off to the side: the page under it lies still.
  for (bool up : {false, true}) for (uint32_t rows = 0; rows <= kRows; ++rows) {
    const p4_dsi_slide::Frame f = p4_dsi_slide::uncover(a.data(), b.data(), up, rows, kRow, kBytes, seam,
        [](uint8_t* to, const uint8_t* from, uint32_t bytes) { std::memcpy(to, from, bytes); });
    CHECK(f.count >= 1 && f.count <= 3);
    uint32_t at = 0;
    for (uint32_t i = 0; i < f.count; ++i) {
      const uint8_t* from = f.pieces[i].from;
      const uint32_t bytes = f.pieces[i].bytes;
      CHECK(bytes > 0 && bytes % p4_dsi_slide::kBurstBytes == 0 && at + bytes <= kBytes);
      CHECK((from >= a.data() && from + bytes <= a.data() + kBytes) || (from >= b.data() && from + bytes <= b.data() + kBytes) || from == seam);
      CHECK(from == seam || ((from - (from >= a.data() && from < a.data() + kBytes ? a.data() : b.data())) % 64) == 0);
      std::memcpy(seen.data() + at, from, bytes);
      at += bytes;
    }
    CHECK(at == kBytes);
    const uint32_t gone = rows * kRow, stays = kBytes - gone;
    CHECK(std::memcmp(seen.data() + (up ? 0 : gone), a.data() + (up ? gone : 0), stays) == 0);
    CHECK(std::memcmp(seen.data() + (up ? stays : 0), b.data() + (up ? stays : 0), gone) == 0);
    ++frames;
  }
  std::printf("ok %ld\n", frames);
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), 'ok 3842', out);
assert.match(fs.readFileSync('src/devices/common/rgb_page_slide.cpp', 'utf8'), /g_motion\.begin\([^;]*page_slide::kAtTheFinger\);/);
assert.doesNotMatch(fs.readFileSync('src/devices/common/p4_dsi_page_slide.cpp', 'utf8'), /kAtTheFinger/, "the V2's points tremble");
console.log('page slide: motion, speed and 3842 pictures put together exactly');
