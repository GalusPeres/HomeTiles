// The page that goes with a finger, on a board whose touch driver notes nothing
// itself (Waveshare 4B and most others): getTouch() gives the chip's last point
// again until the next one, twice for every report. A loop held up for a moment
// (a Camera tile's picture, 2026-12-25) then made a quick finger look as if it
// had stopped, and the page jumped. The real touch_sample.h and
// page_slide_motion.h run here behind such a chip.
import assert from 'node:assert/strict';
import {readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const read = file => readRepoFile(file).replace(/\r\n/g, '\n');
assert.match(read('src/core/display/display_manager.cpp'), /if \(touch_sample::last_us\(\) == noted_us\) touch_sample::note_read\(mapped_x, mapped_y, micros\(\)\);/);
assert.match(read('src/ui/navigation/page_slide.cpp'), /if \(!touch_sample::take\(sample\) \|\| sample\.again\) return;/);

console.log(compileAndRun({label: 'finger read again', files: {}, harness: String.raw`
#undef NDEBUG
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>
#include "src/core/hardware/touch_sample.h"
#include "src/ui/navigation/page_slide_motion.h"

static double g_from_us = 0;  // the clock goes on from one run to the next
// How far a picture's step is off the finger's, on average.
static double run(double speed, double chip_us, double held_up_us, bool every_reading, unsigned seed, double& behind_ms) {
  std::mt19937 random(seed);
  std::uniform_real_distribution<double> unit(0, 1);
  constexpr double kPicture = 16885, kLasts = 500000;
  page_slide::Motion motion;
  motion.begin(720, 720);
  double report = 3000 + unit(random) * chip_us, reading = 1000, picture = 5000 + unit(random) * kPicture, held_up = 40000 + unit(random) * 20000;
  int32_t point = 0;
  bool any = false;
  double last = -1, sum = 0, late = 0;
  int steps = 0;
  while (picture < kLasts) {
    if (report <= reading && report <= picture) {
      point = static_cast<int32_t>(std::lround(speed * report / 1e6 + 2 * unit(random) - 1));
      any = true;
      report += chip_us;
      continue;
    }
    if (reading <= picture) {
      if (any) {
        touch_sample::note_read(point, 100, static_cast<uint32_t>(g_from_us + reading));
        touch_sample::Sample sample;
        if (touch_sample::take(sample) && (every_reading || !sample.again)) motion.follow(sample.x, sample.us);
      }
      double next = 8000 + 1500 * unit(random);
      if (held_up_us > 0 && reading > held_up) { next += held_up_us; held_up += 66000; }
      reading += next;
      continue;
    }
    const int32_t place = motion.next(static_cast<uint32_t>(g_from_us + picture));
    if (picture > 120000 && place < 700) {
      if (last >= 0) { const double off = place - last - speed * kPicture / 1e6; sum += off * off; ++steps; }
      late += (speed * picture / 1e6 - place) / speed * 1000;
      last = place;
    }
    picture += kPicture;
  }
  g_from_us += kLasts + 1000000;
  behind_ms += steps ? late / (steps + 1) : 0;
  return steps ? std::sqrt(sum / steps) : 0;
}

int main() {
  for (double chip_us : {10000.0, 16700.0}) {
    for (double held_up_us : {0.0, 12000.0}) {
      double again = 0, news = 0, again_ms = 0, news_ms = 0;
      for (unsigned seed = 0; seed < 300; ++seed) {
        again += run(1300, chip_us, held_up_us, true, seed, again_ms) / 300;
        news += run(1300, chip_us, held_up_us, false, seed, news_ms) / 300;
      }
      std::printf("chip every %.1f ms, loop held up %.0f ms: every reading %.2f px uneven, %.1f ms behind; only news %.2f px, %.1f ms\n",
                  chip_us / 1000, held_up_us / 1000, again, again_ms / 300, news, news_ms / 300);
      assert(news < 2.8 && news_ms < again_ms);
      if (held_up_us > 0) assert(news < again * 0.8);
    }
  }
  // A finger that rests is told after 20 ms, not kept back for good.
  touch_sample::Sample sample;
  const uint32_t t = 900000000;
  touch_sample::note_read(5, 5, t);
  assert(touch_sample::take(sample) && !sample.again);
  touch_sample::note_read(5, 5, t + 8000);
  assert(touch_sample::take(sample) && sample.again && sample.us == t + 8000);
  touch_sample::note_read(5, 5, t + 21000);
  assert(touch_sample::take(sample) && !sample.again);
  touch_sample::note_read(6, 5, t + 22000);
  assert(touch_sample::take(sample) && !sample.again);
  // Where the driver notes the chip's points itself (Guition V2, the S3 boards
  // with direct touch) nothing is left out.
  touch_sample::note(6, 5, t + 30000, true);
  touch_sample::note_read(6, 5, t + 38000);
  assert(touch_sample::take(sample) && !sample.again && !sample.direct);
}
`}).trim());
