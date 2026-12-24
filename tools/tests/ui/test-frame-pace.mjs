// The graph's cursor under a finger (user 2026-12-23: it moves in stairs, on
// the Guition S3 above all). The slow motion video showed its line in two or
// three pieces there: written while the panel read those rows, the old place
// and the new one 5 ms apart. This runs the panel's read-out row by row
// against the writes, as b37 did them and as frame_pace.h and rgb_readout.h do.
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({
  label: 'frame pace',
  files: {
    'Arduino.h': '#pragma once\n#include <cstdint>\n#include <cstdio>\n#define pdMS_TO_TICKS(ms) (ms)\ninline uint32_t micros() { return 0; }\ninline uint32_t millis() { return 0; }\ninline void vTaskDelay(int) {}\ninline void delayMicroseconds(uint32_t) {}\n',
    'esp_attr.h': '#pragma once\n#define IRAM_ATTR\n',
    'esp_timer.h': '#pragma once\n#include <cstdint>\ninline int64_t esp_timer_get_time() { return 0; }\n',
  },
  harness: String.raw`
#undef NDEBUG
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <random>
#include <vector>
#include "src/core/display/frame_pace.h"
#include "src/devices/common/rgb_readout.h"
#include "src/ui/navigation/page_slide_motion.h"

struct Panel {
  const char* name;
  uint32_t period_us;
  rgb_readout::Lines lines;
  bool upright_line;  // the cursor runs along the read-out's way (S3), else it is one of its rows (V2)
  int32_t top, bottom;
  uint32_t touch_us;
  double tremble;
  bool direct;
};

// The line stands at x from its write on, erased before that at the old place.
struct Write {
  double start_us, end_us;
  int32_t erase, draw;  // -1: nothing
};

static void drop(std::vector<int32_t>& lines, int32_t place) { lines.erase(std::remove(lines.begin(), lines.end(), place), lines.end()); }

struct Result {
  double torn = 0;    // share of pictures whose line stands in pieces, twice or not at all
  double uneven = 0;  // of a step, against the finger's even way
  double late_ms = 0;
};

// paced: this module; otherwise as b37 did it, by LVGL's timer in two pieces.
static Result run(const Panel& panel, double speed, bool paced, unsigned seed) {
  std::mt19937 random(seed);
  std::uniform_real_distribution<double> unit(0, 1);
  const double lasts_us = 1500000;
  // The finger's points as the chip gives them.
  struct Point { double us; int32_t x; };
  std::vector<Point> points;
  for (double at = 3000; at < lasts_us; at += panel.touch_us * (0.95 + 0.1 * unit(random)) * (unit(random) < 0.05 ? 1.6 : 1)) {
    points.push_back({at, static_cast<int32_t>(std::lround(40 + speed * at / 1e6 + panel.tremble * (2 * unit(random) - 1)))});
  }
  page_slide::Finger finger;
  finger.begin(panel.direct ? page_slide::kAtTheFinger : page_slide::Follow{});
  frame_pace::Lead lead;
  std::vector<Write> writes;
  size_t next_point = 0;
  int32_t shown = -1;
  double now = 100000 + 5000 * unit(random);
  while (now < lasts_us) {
    // Touches are read every 8 ms, the frame goes with the last one read.
    while (next_point < points.size() && points[next_point].us <= now - 8000 * unit(random)) {
      finger.add(points[next_point].x, static_cast<uint32_t>(points[next_point].us));
      ++next_point;
    }
    int32_t x = next_point ? points[next_point - 1].x : 40;
    if (paced) {
      page_slide::Finger::Line line;
      if (finger.at(static_cast<uint32_t>(now), line)) x = (line.place16 + 8) >> 4;
    }
    const double draw_us = panel.upright_line ? 4500 + 800 * unit(random) : 2600 + 500 * unit(random);
    const double copy_us = panel.upright_line ? 1500 : 600;
    lead.started(static_cast<uint32_t>(now));
    double end = now;
    if (x != shown) {
      if (paced) {
        double at = now + draw_us;
        lead.wrote(static_cast<uint32_t>(at));
        if (panel.upright_line) {
          const double phase = std::fmod(at, panel.period_us);
          at += rgb_readout::wait_us(static_cast<uint32_t>(phase), panel.period_us, panel.lines, panel.top, panel.bottom,
                                     static_cast<uint32_t>(copy_us));
        }
        writes.push_back({at, at + copy_us, shown, x});
        end = at + copy_us;
      } else {
        const double first = now + draw_us, second = first + copy_us + draw_us * 0.8;
        writes.push_back({first, first + copy_us, shown, -1});
        writes.push_back({second, second + copy_us, -1, x});
        end = second + copy_us;
      }
      shown = x;
    }
    // The value above the graph, in most frames.
    if (unit(random) < 0.7) end += panel.upright_line ? 3500 : 2500;
    if (paced) {
      now += frame_pace::until_start_us(static_cast<uint32_t>(std::fmod(now, panel.period_us)), panel.period_us, lead.us(), 8000);
    } else {
      now += 17000;
    }
    now = std::max(now, end + 500) + 2500 * unit(random);
  }
  // What the panel shows: every row at the time it is read.
  Result result;
  std::vector<double> places;
  int pictures = 0, torn = 0;
  double late = 0;
  for (double frame = 12 * panel.period_us; frame + 2 * panel.period_us < lasts_us; frame += panel.period_us) {
    ++pictures;
    std::vector<int32_t> seen;
    bool broken = false;
    double read_us = 0;
    for (int32_t row = panel.top; row <= panel.bottom; row += 4) {
      const double way = panel.upright_line ? double(row - panel.top) / (panel.bottom - panel.top) : 0;
      std::vector<int32_t> lines;
      for (const Write& write : writes) {
        if (panel.upright_line) {
          const double at = frame + double(panel.lines.blank + row) * panel.period_us / panel.lines.all;
          read_us = at;
          if (write.start_us + way * (write.end_us - write.start_us) > at) break;
          if (write.erase >= 0) drop(lines, write.erase);
          if (write.draw >= 0) lines.push_back(write.draw);
        } else {
          // Each place is a row of its own, read at its own time.
          const auto read = [&](int32_t place) { return frame + double(place) * panel.period_us / panel.lines.all; };
          if (write.erase >= 0 && write.end_us <= read(write.erase)) drop(lines, write.erase);
          if (write.draw >= 0 && write.end_us <= read(write.draw)) lines.push_back(write.draw);
        }
      }
      if (lines.size() != 1) broken = true;
      for (const int32_t line : lines) if (std::find(seen.begin(), seen.end(), line) == seen.end()) seen.push_back(line);
      if (!panel.upright_line) break;
    }
    if (broken || seen.size() != 1) ++torn;
    if (seen.empty()) continue;
    places.push_back(seen.back());
    if (!panel.upright_line) read_us = frame + double(seen.back()) * panel.period_us / panel.lines.all;
    late += 40 + speed * read_us / 1e6 - seen.back();
  }
  const double step = speed * panel.period_us / 1e6;
  double sum = 0;
  for (size_t i = 1; i < places.size(); ++i) sum += std::pow(places[i] - places[i - 1] - step, 2);
  result.torn = double(torn) / pictures;
  result.uneven = std::sqrt(sum / (places.size() - 1)) / step;
  result.late_ms = late / places.size() / speed * 1000;
  return result;
}

int main() {
  using frame_pace::until_start_us;
  // The write falls on the panel's next end of a picture, not while this frame
  // is still drawn.
  for (uint32_t period : {14564u, 23655u}) for (uint32_t phase = 0; phase < 2 * period; phase += 97) for (uint32_t lead : {0u, 2500u, 5200u, 9000u}) {
    const uint32_t until = until_start_us(phase, period, lead, 8000);
    assert(until >= 8000 && until < 8000 + period);
    assert((phase + until + lead) % period == 0);
  }
  assert(until_start_us(5, 0, 1, 1) == 0);
  frame_pace::Lead lead;
  lead.wrote(500);  // no frame started
  lead.started(1000);lead.wrote(7000);lead.wrote(9000);
  assert(lead.us() == 6000);
  lead.started(10000);lead.wrote(12000);
  assert(lead.us() == 5500);
  lead.started(0xFFFFFF00u);lead.wrote(1000);
  assert(lead.us() < 5500);
  lead.started(0);lead.wrote(400000);
  assert(lead.us() == frame_pace::Lead::kMostUs);

  // The read-out is never inside the rows while they are written.
  const rgb_readout::Lines lines{518, 38};
  constexpr uint32_t kPeriod = 23655;
  for (uint32_t first = 0; first < 480; first += 7) for (uint32_t last = first; last < 480; last += 13) for (uint32_t phase = 0; phase < kPeriod; phase += 311) {
    const uint32_t copy = 200 + (last - first) * 6;
    const uint32_t wait = rgb_readout::wait_us(phase, kPeriod, lines, first, last, copy);
    assert(wait <= kPeriod + rgb_readout::kMarginUs);
    const double from = phase + wait, to = from + copy;
    for (int frame = 0; frame < 4; ++frame) {
      const double enters = (frame * 518.0 + 38 + first) * kPeriod / 518, leaves = (frame * 518.0 + 39 + last) * kPeriod / 518;
      // Rows nearly as high as the screen leave no such time; they are written behind the read-out.
      if ((last - first + 1) * double(kPeriod) / 518 + copy + 2 * rgb_readout::kMarginUs < kPeriod) assert(to <= enters + 1 || from >= leaves - 1);
    }
  }
  // Behind bounce buffers the CPU reads 20 rows at a time, two buffers ahead of
  // the glass: the first two of a frame right after the last one's end and once
  // more at the driver's restart in the blanking, each other as the one before
  // the last is out (Waveshare S3 7-inch 800x480, 7B 1024x600).
  for (const auto& panel : {std::pair<uint32_t, uint32_t>{516, 480}, std::pair<uint32_t, uint32_t>{634, 600}}) {
    const uint32_t all = panel.first, rows = panel.second, period = all * 57, blank = all - rows;
    const rgb_readout::Lines bounce = rgb_readout::bounce_lines(all, rows, 20);
    for (uint32_t first = 0; first < rows; first += 7) for (uint32_t last = first; last < rows; last += 13) for (uint32_t phase = 0; phase < period; phase += 407) {
      const uint32_t copy = 200 + (last - first) * 6;
      if ((last - first + 41) * double(period) / all + copy + 2 * rgb_readout::kMarginUs >= period - (first < 40 ? (blank + 60) * 57.0 : 0.0)) continue;
      const uint32_t wait = rgb_readout::wait_us(phase, period, bounce, first, last, copy);
      assert(wait <= period + rgb_readout::kMarginUs);
      const double from = phase + wait, to = from + copy;
      const auto apart = [&](double read_line, int frame) {
        const double starts = (frame * double(all) + read_line) * 57, ends = starts + 900;
        assert(to <= starts + 1 || from >= ends - 1);
      };
      for (int frame = 0; frame < 4; ++frame) for (uint32_t chunk = first / 20; chunk <= last / 20; ++chunk) {
        if (chunk < 2) {
          apart(20.0 * (chunk + 1), frame);
          apart(40.0 + blank / 2.0, frame);
        } else {
          apart(20.0 + blank + 20.0 * chunk, frame);
        }
      }
    }
  }
  assert(rgb_readout::wait_us(100, 0, lines, 0, 5, 10) == 0 && rgb_readout::wait_us(100, kPeriod, {}, 0, 5, 10) == 0);

  const Panel panels[] = {
      {"Guition S3", 23655, {518, 38}, true, 130, 362, 9400, 0.8, true},
      {"Guition V2", 14564, {1280, 0}, false, 0, 0, 16600, 1.2, false},
  };
  for (const Panel& panel : panels) for (double speed : {150.0, 500.0, 1200.0}) {
    Result before, after;
    constexpr int kRuns = 12;
    if (speed * 1.6 > panel.lines.all && !panel.upright_line) continue;
    for (int seed = 1; seed <= kRuns; ++seed) {
      const Result a = run(panel, speed, false, seed), b = run(panel, speed, true, seed);
      before.torn += a.torn / kRuns; before.uneven += a.uneven / kRuns; before.late_ms += a.late_ms / kRuns;
      after.torn += b.torn / kRuns; after.uneven += b.uneven / kRuns; after.late_ms += b.late_ms / kRuns;
    }
    std::printf("%s, %4.0f px/s: pieces in %4.1f -> %4.1f %% of the pictures, steps uneven by %3.0f -> %3.0f %%, behind the finger %4.1f -> %4.1f ms\n",
                panel.name, speed, 100 * before.torn, 100 * after.torn, 100 * before.uneven, 100 * after.uneven, before.late_ms, after.late_ms);
    std::fflush(stdout);
    assert(before.torn > (panel.upright_line ? 0.25 : 0.02) && "The model shows what the video showed");
    assert(after.torn <= (panel.upright_line ? 0.0 : 0.03) && "The line is whole in every picture");
    // A slow finger's own trembling stays, one or two pixels.
    const double step_px = speed * panel.period_us / 1e6;
    assert((after.uneven < before.uneven * 0.6 || after.uneven * step_px < 1.8) && "The line moves evenly");
    assert(after.late_ms < before.late_ms + 12 && "And not far behind");
  }
}
`,
});
if (out !== null) process.stdout.write(out);
