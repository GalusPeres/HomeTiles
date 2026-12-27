// A list that scrolls came up torn on the V2: a slider's left part at one place
// and its right part at another, in steps (user 2026-12-16 and 2026-12-27,
// videos). LVGL drew the whole list for every step while the panel read it.
// Now the panel reads it out of a memory of its own and a step writes only the
// rows that come in (list_ring.h, p4_list_rows.h, rgb_slide_lists.h). This
// writes random steps into that memory the way the drivers do, puts the
// pictures together and compares every pixel with the screen it has to be.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const common = String.raw`
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
// The list: a pixel says where it is. Beside it the screen.
uint16_t list_at(int x, int row) { return uint16_t(0x8000 | ((row * 131 + x * 7) & 0x7FFF)); }
uint16_t screen_at(int x, int y) { return uint16_t((y * 61 + x * 3) & 0x7FFF); }
int fail(const char* what, long a = 0, long b = 0, long c = 0) { std::printf("%s %ld %ld %ld\n", what, a, b, c); return 1; }
`;

const p4 = compileAndRun({
  label: 'list rows on the P4',
  files: {'sdkconfig.h': '#pragma once\n#define CONFIG_IDF_TARGET_ESP32P4 1\n'},
  harness: common + String.raw`
#include "src/devices/common/p4_dsi_cpu_rotate.h"
#include "src/devices/common/p4_list_rows.h"
using namespace p4_dsi_slide;
// Where the panel has a pixel of the screen.
int at(const Panel& p, int x, int y) {
  if (p.lies) return p.flipped ? (p.rows - 1 - y) * p.width + (p.width - 1 - x) : y * p.width + x;
  return p.flipped ? (p.rows - 1 - x) * p.width + y : x * p.width + (p.width - 1 - y);
}
struct Window { int x, y, w, h; };
int run(bool lies, bool flipped, const Window& window, int copies, long& exact, long& near) {
  Panel panel;
  panel.lies = lies; panel.flipped = flipped;
  panel.width = lies ? 240 : 160; panel.rows = lies ? 160 : 240;
  std::vector<uint16_t> screen(panel.width * panel.rows);
  for (int y = 0; y < 160; ++y) for (int x = 0; x < 240; ++x) screen[at(panel, x, y)] = screen_at(x, y);
  ListShape shape;
  shape.panel = panel;
  shape.first_row = lies ? (flipped ? panel.rows - window.y - window.h : window.y) : (flipped ? panel.rows - window.x - window.w : window.x);
  shape.rows = lies ? window.h : window.w;
  shape.from = lies ? (flipped ? panel.width - window.x - window.w : window.x) : (flipped ? window.y : panel.width - window.y - window.h);
  shape.pixels = lies ? window.w : window.h;
  shape.length = lies ? list_ring::rows_for(window.h) : length_along(panel.width);
  if (shape.length <= window.h + 3) return fail("length", shape.length);
  // The memories, as wide as the panel; everything beside the list is poison.
  const int rows = lies ? shape.length : window.w;
  std::vector<uint16_t> memory[4];
  uintptr_t bases[4] = {0, 0, 0, 0};
  for (int k = 0; k < 4; ++k) {
    memory[k].assign(panel.width * rows, 0xDEAD);
    if (k == 0 || (!lies && ((k == 2 && copies > 0) || (k == 1 && copies > 1) || (k == 3 && copies > 2)))) bases[k] = reinterpret_cast<uintptr_t>(memory[k].data());
  }
  ListPhases phases;
  if (!lies) phases.begin(shape.length, copies);
  DrawnRows drawn;
  bool wrong = false;
  // The driver's way: a band of LVGL, turned into the memory.
  const auto write = [&](int row, int count) {
    std::vector<uint16_t> band(window.w * count);
    for (int r = 0; r < count; ++r) for (int x = 0; x < window.w; ++x) band[r * window.w + x] = list_at(x, row + r);
    place_rows(shape, row, count, [&](int32_t to, int32_t first, int32_t here) {
      const uint16_t* data = band.data() + first * window.w;
      if (lies) {
        if (to < 0 || to + here > rows) { wrong = true; return; }
        p4_dsi_cpu_rotate::copy_into(memory[0].data(), panel.width, panel.width, rows, window.x, to, window.w, here, data, flipped);
        return;
      }
      const int px = pixels_from(shape, to, here);
      if (px < 0 || px + here > panel.width || px != (flipped ? to : panel.width - to - here)) { wrong = true; return; }
      p4_dsi_cpu_rotate::rotate_into(memory[0].data(), panel.width, px, 0, window.w, here, data, flipped);
      phases.changed(px, here);
    });
  };
  // One stretch the copier does beside the UI.
  const auto copy_one = [&](int top) {
    ListPhases::Stretch job;
    if (lies || !phases.next(shape, top, 44, job)) return false;
    if (job.from < kRim || job.from + job.pixels > panel.width || !bases[job.phase]) { wrong = true; return false; }
    for (int r = 0; r < rows; ++r) for (int i = 0; i < job.pixels; ++i)
      memory[job.phase][r * panel.width + job.from + i - job.phase] = memory[0][r * panel.width + job.from + i];
    phases.copied(true);
    return true;
  };
  std::srand(7);
  int top = 0;
  // The first picture begins on a whole step.
  while (!lies && phase_of(shape, top)) ++top;
  write(top, window.h);
  drawn.from = top; drawn.end = top + window.h;
  std::vector<uint16_t> out(panel.width * panel.rows);
  int shown = top;
  for (int step = 0; step < 1500; ++step) {
    int by = step % 90 < 30 ? std::rand() % 7 - 3 : step % 90 < 60 ? std::rand() % 23 - 5 : std::rand() % 40 - 28;
    if (step % 90 == 89) by = (std::rand() % 2 ? 1 : -1) * (shape.length - window.h - 4);
    top += by;
    if (by > 0) write(top + window.h - by, by);
    else if (by < 0) write(top, -by);
    drawn.show(top, window.h, shape.length);
    // Something in the list changes: a value, over some of its width.
    if (step % 11 == 0) write(top + std::rand() % (window.h - 9), 9);
    for (int i = std::rand() % 6; i > 0; --i) copy_one(top);
    if (step % 50 == 49) while (copy_one(top)) {}
    const int now = nearest_top(shape, phases, top, drawn);
    if (now == INT32_MIN || now - top > 3 || top - now > 3) return fail("no place", step, top, now);
    if (step % 50 == 49 && copies == 3 && now != top) return fail("not there with every copy", step, top, now);
    if (lies && now != top) return fail("whole rows go by one", step);
    now == top ? ++exact : ++near;
    shown = now;
    RowFrame frame;
    if (!compose_list(frame, shape, screen.data(), bases, shown)) return fail("compose", step);
    // As the DMA reads it: piece after piece into the panel's rows.
    if (frame.count > RowFrame::kMostBands || frame.bands[frame.count - 1].end != panel.rows) return fail("bands", frame.count);
    size_t filled = 0;
    uint32_t band = 0, most = 0;
    for (int r = 0; r < panel.rows; ++r) {
      while (frame.bands[band].end <= r) ++band;
      const Band& b = frame.bands[band];
      if (b.count > 4) return fail("pieces", b.count);
      if (r != shape.first_row && b.count > most) most = b.count;
      for (uint32_t i = 0; i < b.count; ++i) {
        const uintptr_t from = b.pieces[i].base + uintptr_t(r) * panel.width * 2;
        if (from % 8 || b.pieces[i].bytes % 8 || !b.pieces[i].bytes) return fail("step", long(from % 8), b.pieces[i].bytes);
        if (filled + b.pieces[i].bytes / 2 > out.size()) return fail("too long", r);
        std::memcpy(out.data() + filled, reinterpret_cast<const void*>(from), b.pieces[i].bytes);
        filled += b.pieces[i].bytes / 2;
      }
    }
    if (filled != out.size()) return fail("too short", long(filled));
    // No row takes more pieces than a page that goes up or down has.
    if (most > 3) return fail("more pieces in a row than were tried", most);
    for (int y = 0; y < 160; ++y) for (int x = 0; x < 240; ++x) {
      const bool in = x >= window.x && x < window.x + window.w && y >= window.y && y < window.y + window.h;
      const uint16_t want = in ? list_at(x - window.x, shown + y - window.y) : screen_at(x, y);
      if (out[at(panel, x, y)] != want) return fail("pixel", step, x, y);
    }
    if (wrong) return fail("outside the memory", step);
  }
  return 0;
}
int main() {
  long exact = 0, near = 0, total = 0;
  for (bool lies : {false, true}) for (bool flipped : {false, true})
    for (const Window& window : {Window{64, 28, 168, 124}, Window{0, 0, 240, 100}, Window{0, 40, 240, 120}, Window{20, 0, 220, 128}, Window{40, 12, 4, 96}})
      for (int copies : {3, 2, 1, 0}) {
        if (lies && copies != 3) continue;
        long e = 0, n = 0;
        if (run(lies, flipped, window, copies, e, n)) { std::printf("lies %d flipped %d window %d,%d %dx%d copies %d\n", lies, flipped, window.x, window.y, window.w, window.h, copies); return 1; }
        if (copies == 3) { exact += e; near += n; }
        total += e + n;
      }
  std::printf("%ld pictures pixel by pixel, %ld%% of those with every copy on the very pixel\n", total, exact * 100 / (exact + near));
  return 0;
}
`});

const chips = ['ESP32S3', 'ESP32S31'].map((chip) => compileAndRun({
  label: `list rows on the ${chip}`,
  files: {'sdkconfig.h': `#pragma once\n#define CONFIG_IDF_TARGET_${chip} 1\n`},
  harness: common + String.raw`
#include "src/devices/common/p4_dsi_cpu_rotate.h"
#include "src/devices/common/rgb_slide_lists.h"
using namespace rgb_slide;
constexpr int W = 240, H = 160;
int at(bool flipped, int x, int y) { return flipped ? (H - 1 - y) * W + (W - 1 - x) : y * W + x; }
int main() {
  long pictures = 0;
  for (bool flipped : {false, true}) for (const List& window : {List{nullptr, 0, 0, 30, W, 130, 0}, List{nullptr, 0, 12, 20, 200, 100, 0}, List{nullptr, 0, 0, 0, W, H - 4, 0}}) {
    std::vector<uint16_t> screen(W * H), out(W * H);
    for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) screen[at(flipped, x, y)] = screen_at(x, y);
    Panel panel; panel.width = W; panel.rows = H; panel.flipped = flipped;
    Picture picture; picture.is_list = true; picture.from = reinterpret_cast<uint8_t*>(screen.data()); picture.list = window;
    List& list = picture.list;
    list.length = list_ring::rows_for(list.h);
    std::vector<uint16_t> memory(W * list.length, 0xDEAD);
    list.memory = reinterpret_cast<uint8_t*>(memory.data());
    const auto write = [&](int row, int count) {
      std::vector<uint16_t> band(list.w * count);
      for (int r = 0; r < count; ++r) for (int x = 0; x < list.w; ++x) band[r * list.w + x] = list_at(x, row + r);
      list_ring::stretches(row, count, list.length, [&](int32_t to, int32_t first, int32_t here) {
        p4_dsi_cpu_rotate::copy_into(memory.data(), W, W, list.length, list.x, to, list.w, here, band.data() + first * list.w, flipped);
      });
    };
    std::srand(3);
    write(0, list.h);
    for (int step = 0; step < 800; ++step) {
      const int by = std::rand() % 60 - 28;
      list.top += by;
      if (by > 0) write(list.top + list.h - by, by); else if (by < 0) write(list.top, -by);
      uint8_t* to = reinterpret_cast<uint8_t*>(out.data());
      uint32_t total = 0, count = 0; bool ok = true;
      pieces(panel, picture, [&](const uint8_t* from, uint32_t bytes) {
        if (bytes > kLongestPiece || bytes % (2 * kStep) || reinterpret_cast<uintptr_t>(from) % (2 * kStep) || total + bytes > W * H * 2) { ok = false; return; }
        std::memcpy(to + total, from, bytes); total += bytes; ++count;
      });
      if (!ok || total != W * H * 2 || count > most_items(H)) return fail("pieces", total, count, step);
      for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        const bool in = x >= list.x && x < list.x + list.w && y >= list.y && y < list.y + list.h;
        if (out[at(flipped, x, y)] != (in ? list_at(x - list.x, list.top + y - list.y) : screen_at(x, y))) return fail("pixel", step, x, y);
      }
      ++pictures;
    }
  }
  std::printf("%ld pictures\n", pictures);
  return 0;
}
`}));

// A panel that takes a few large pieces only (ESP32-P4 v3.x): what is copied for
// a picture while the list goes with the finger, with the sizes of the real
// panels. The copies have to be done within a picture.
const copied = compileAndRun({
  label: 'what a scrolled list copies',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <algorithm>
#include "src/devices/common/p4_list_rows.h"
#include "src/devices/common/p4_work_pages.h"
using namespace p4_dsi_slide;
using namespace p4_work_pages;
struct Case { const char* name; int width, rows; bool lies; int x, y, w, h; double pixels_us, picture_us; };
int main() {
  static RowFrame frame; static Parts picture, placed, rest; static Plan plan;
  // Settings' list; the copies' pace as measured (V2 2026-12-26: a picture in
  // 25.8 ms; Waveshare 4B: in 10.0).
  const Case cases[] = {{"V2", 800, 1280, false, 384, 136, 888, 656, 39.7, 14564}, {"JC8012 V3", 800, 1280, false, 384, 136, 888, 656, 51.7, 14564},
                        {"Waveshare 5", 720, 1280, false, 384, 128, 888, 584, 51.7, 18200}, {"Waveshare 4B", 720, 720, true, 0, 120, 720, 592, 51.7, 16888},
                        {"JC1060 V3", 1024, 600, true, 320, 104, 696, 488, 51.7, 16900}, {"JC1060 V3 alone", 1024, 600, true, 0, 104, 1024, 488, 51.7, 16900}};
  for (const Case& c : cases) {
    ListShape shape;
    shape.panel.width = c.width; shape.panel.rows = c.rows; shape.panel.lies = c.lies;
    shape.first_row = c.lies ? c.y : c.x; shape.rows = c.lies ? c.h : c.w;
    shape.from = c.lies ? c.x : c.width - c.y - c.h; shape.pixels = c.lies ? c.w : c.h;
    shape.length = c.lies ? list_ring::rows_for(c.h) : length_along(c.width);
    Shape work; work.width = c.width; work.rows = c.rows; work.new_rows = c.lies ? shape.length : c.w; work.goes_on = !c.lies;
    // Only places count here: nothing is read. Two places far apart.
    const auto* a = reinterpret_cast<const void*>(uintptr_t(0x10000000)); const auto* m = reinterpret_cast<const void*>(uintptr_t(0x20000000));
    double worst = 0;
    std::printf("%s:", c.name);
    for (int speed : {1, 5, 17, 40, 90}) {
      static WorkPage holds[2]; holds[0].begin(); holds[1].begin();
      int top = 0, stands = 0; long pixels = 0, most = 0; int counted = 0;
      for (int n = 0; n < 90; ++n) {
        top += speed;
        stands = c.lies ? top : place_in(n & 1, top, stands, INT32_MAX);
        compose_list_exactly(frame, shape, a, m, stands);
        // The rows that came in, as LVGL wrote them.
        list_ring::stretches(top + shape.window() - speed, speed, shape.length, [&](int32_t at, int32_t, int32_t rows) {
          for (WorkPage& h : holds) c.lies ? h.changed(1, c.x, at, c.w, rows, rest) : h.changed(1, pixels_from(shape, kRim + at, rows), 0, rows, c.w, rest);
        });
        if (!parts_of(frame, work, a, m, picture) || !holds[n & 1].plan(work, picture, plan, placed, rest)) return 1;
        long here = 0;
        for (uint32_t i = 0; i < plan.count; ++i) here += long(plan.copies[i].w) * plan.copies[i].h;
        holds[n & 1].done(work, picture, plan.layout);
        if (n >= 4) { pixels += here; ++counted; most = std::max(most, here); }
      }
      const double us = pixels / counted / c.pixels_us;
      worst = std::max(worst, us / c.picture_us);
      std::printf(" %d px %.1f ms (%.1f)", speed, us / 1000, most / c.pixels_us / 1000);
    }
    std::printf(" of %.1f | %.2f\n", c.picture_us / 1000, worst);
  }
  return 0;
}
`});

if (!p4 || chips.some((chip) => !chip)) {
  console.log('SKIP: no C++ compiler');
  process.exit(0);
}
assert.ok(Number(p4.match(/(\d+)%/)[1]) >= 50, 'the copies keep up with a slow finger: ' + p4);
if (process.env.LOOK) console.log(copied);
// The V2 has the older chip and takes its rows in pieces; it only goes this way
// to try it out, and a quick flick is just too much for its copies.
for (const line of copied.trim().split('\n')) assert.ok(Number(line.split('|')[1]) < (line.startsWith('V2') ? 1.05 : 0.9), `the copies are done within a picture ${line}`);
console.log(`P4: ${p4.trim()}; S3: ${chips[0].trim()}; S31: ${chips[1].trim()}`);
