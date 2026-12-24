// The Guition S3's touch chip trails the finger as if on a string, on every
// slider ("immer schon"). What it measured before its filter is in its memory:
// the weight over its grid, and the weight times column and row. Real values
// of the b32 and b33 logs, then a made-up chip with that string.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({
  label: 'touch direct',
  harness: String.raw`
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>
#include "src/devices/common/touch_direct.h"
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
struct Chip {
  double x = 0, y = 0, sx = 0, sy = 0, press = 1, wander = 0;
  int32_t words[3] = {};
  unsigned seed = 9;
  int torn = 0, reads = 0;
  bool other = false;
  double noise() { seed = seed * 1103515245U + 12345U; return (seed >> 16 & 0x7FFF) / 32767.0 - 0.5; }
  // Measures; the place it reports trails by up to 28 pixels an axis.
  void scan(bool first) {
    double w = 0, a = 0, b = 0;
    for (int r = 0; r < 12; ++r) for (int c = 0; c < 14; ++c) {
      const double u = (c + 0.5) * 480 / 14 - x - wander, v = (r + 0.5) * 40 - y;
      const double s = std::floor(press * 260 * std::exp(-(u * u + v * v) / (2 * 26 * 26)) + noise() * 6);
      if (s < 12) continue;
      w += s; a += s * c; b += s * r;
    }
    words[0] = static_cast<int32_t>(w); words[1] = static_cast<int32_t>(a); words[2] = static_cast<int32_t>(b);
    if (first) { sx = x; sy = y; }
    sx = std::fmin(std::fmax(sx, x - 28), x + 28);
    sy = std::fmin(std::fmax(sy, y - 28), y + 28);
  }
  bool operator()(uint16_t reg, uint8_t* to, uint32_t bytes) {
    ++reads;
    if (reg != 0x8A04 || bytes != 12) return false;
    int32_t give[3] = {words[0], words[1], words[2]};
    if (other) { give[0] = 0x1708; give[1] = 0x25A5; give[2] = 0x700; }
    if (torn > 0) { --torn; give[1] += 900 * torn; }
    std::memcpy(to, give, 12);
    return true;
  }
};
struct Real { int chip_x, chip_y, weight, columns, rows, own_x, own_y; };
int main() {
  // At the start of a touch the chip does not filter: the same place.
  const Real starts[] = {{413, 313, 288, 3329, 2115, 414, 314}, {374, 110, 533, 5525, 1201, 373, 110}, {447, 387, 466, 5827, 4283, 446, 388}, {257, 331, 193, 1350, 1481, 257, 327}};
  for (const Real& r : starts) {
    DirectTouch touch(true); DirectTouch::Place place;
    const auto read = [&](uint16_t, uint8_t* to, uint32_t) { const int32_t w[3] = {r.weight, r.columns, r.rows}; std::memcpy(to, w, 12); return true; };
    // Used at once, near the rim too, there from the chip's place on.
    CHECK(touch.report(read, true, 1, r.chip_x, r.chip_y, place));
    CHECK(std::abs(touch.touch().own_x - r.own_x) <= 1 && std::abs(touch.touch().own_y - r.own_y) <= 1);
    CHECK(std::abs(touch.touch().own_x - r.chip_x) <= 5 && std::abs(touch.touch().own_y - r.chip_y) <= 5);
    if (r.chip_x <= 420) CHECK(std::abs(place.x - r.own_x) <= 1 && std::abs(place.y - r.own_y) <= 1);
  }
  // A real slow pull upwards (b33): the finger went from 334 to 166, the chip
  // stayed 25 to 52 pixels behind it.
  {
    DirectTouch touch(true); DirectTouch::Place place; Real now{158, 360, 483, 1977, 4110, 0, 0};
    const auto read = [&](uint16_t, uint8_t* to, uint32_t) { const int32_t w[3] = {now.weight, now.columns, now.rows}; std::memcpy(to, w, 12); return true; };
    touch.report(read, true, 1, 158, 360, place); touch.report(read, true, 1, 158, 360, place);
    CHECK(touch.used());
    const Real way[] = {{158, 334, 483, 1977, 3162, 0, 282}, {158, 266, 492, 1941, 2418, 0, 217}, {154, 210, 500, 2003, 1936, 0, 175}, {154, 191, 522, 2101, 1889, 0, 165}, {154, 190, 553, 2226, 2015, 0, 166}};
    for (const Real& step : way) {
      now = step;
      for (int i = 0; i < 20; ++i) CHECK(touch.report(read, false, 1, step.chip_x, step.chip_y, place));
      CHECK(std::abs(place.y - step.own_y) <= 2);
    }
    CHECK(touch.touch().behind_most >= 45);
  }
  Chip chip; DirectTouch touch(true); DirectTouch::Place place;
  const auto down = [&](double x, double y) { chip.x = x; chip.y = y; chip.press = 1; chip.wander = 0; chip.scan(true); return touch.report(chip, true, 1, std::lround(chip.sx), std::lround(chip.sy), place); };
  const auto go = [&](double x, double y) { chip.x = x; chip.y = y; chip.scan(false); return touch.report(chip, false, 1, std::lround(chip.sx), std::lround(chip.sy), place); };
  CHECK(down(200, 200) && go(210, 200) && touch.trusted());
  // A finger that is already on its way when it comes down: b34 went back to
  // the chip's place for these five (user: "manchmal nimmt er wieder den alten
  // Touch her"), and a flick.
  { const int late[][4] = {{243, 292, 228, 289}, {268, 199, 264, 209}, {260, 336, 255, 326}, {233, 298, 217, 300}, {328, 101, 317, 105}, {363, 300, 293, 300}};
    for (const auto& l : late) { chip.x = l[2]; chip.y = l[3]; chip.press = 1; chip.wander = 0; chip.scan(true); CHECK(touch.report(chip, true, 1, l[0], l[1], place)); CHECK(std::abs(place.x - l[2]) <= 3 && std::abs(place.y - l[3]) <= 3 && touch.trusted()); } }
  // No answer at the start: from the next report on, without a jump.
  chip.torn = 9; CHECK(!down(200, 240)); chip.torn = 0;
  chip.x = 215; chip.scan(false); CHECK(touch.report(chip, false, 1, 203, 240, place) && std::abs(place.x - 203) <= 1);
  for (int i = 0; i < 70; ++i) go(215 + i, 240);
  CHECK(std::abs(place.x - 284) <= 3);
  // The two of b35 that went by the chip's place: the first after a start, up at
  // the rim.
  { const int rim[][4] = {{252, 48, 257, 47}, {355, 57, 354, 56}};
    for (const auto& r : rim) { DirectTouch fresh(true); Chip up; up.x = r[2]; up.y = r[3]; up.scan(true); CHECK(fresh.report(up, true, 1, r[0], r[1], place) && fresh.used()); } }
  // A slow drag, 65 pixels a second, there and back: with the finger, evenly.
  CHECK(down(150, 240));
  chip.reads = 0;
  int asked = 0;
  double worst = 0, chip_worst = 0; int still = 0, last = 150, flips = 0;
  for (int i = 1; i <= 400; ++i) {
    const double x = i <= 200 ? 150 + i * 0.65 : 280 - (i - 200) * 0.65;
    asked += touch.needs_chip(false, 1);
    CHECK(go(x, 240));
    if (i > 12) { worst = std::fmax(worst, std::fabs(place.x - x)); chip_worst = std::fmax(chip_worst, std::fabs(chip.sx - x)); }
    CHECK(std::abs(place.x - last) <= 3);
    still += place.x == last;
    last = place.x;
  }
  std::fprintf(stderr, "slow drag: own %.1f px off, chip %.1f, %d of 400 reports without a step\n", worst, chip_worst, still);
  CHECK(worst < 4 && chip_worst > 27 && still < 240);
  // No more on the bus than the chip's place alone took: one reading for most
  // reports, and that place for one in eight.
  std::fprintf(stderr, "400 reports: %d readings, the chip's place %d times\n", chip.reads, asked);
  CHECK(chip.reads < 520 && asked <= 50);
  // At rest: no trembling.
  for (int i = 0; i < 20; ++i) go(150, 240);
  last = place.x;
  for (int i = 0; i < 300; ++i) { go(150, 240); flips += place.x != last; last = place.x; }
  std::fprintf(stderr, "at rest: %d changes in 3 s\n", flips);
  CHECK(flips <= 6 && std::abs(place.x - 150) <= 2);
  // Lifting: less weight, and the middle wanders off; the place stays.
  last = place.x;
  for (int i = 1; i <= 5; ++i) { chip.press = 1 - i * 0.17; chip.wander = i * i; go(150, 240); }
  CHECK(std::abs(place.x - last) <= 6);
  // A quick flick, 2000 pixels a second.
  CHECK(down(80, 300));
  for (int i = 1; i <= 15; ++i) go(80 + i * 20, 300);
  CHECK(place.x > 350 && place.now_x >= place.x);
  // To the rim and beyond: a slider reaches its end.
  for (const bool low : {true, false}) {
    CHECK(down(240, 240));
    for (int i = 0; i <= 240; ++i) go(low ? 240 - i : 240 + i, 240);
    for (int i = 0; i < 10; ++i) go(low ? 0 : 479, 240);
    std::fprintf(stderr, "rim: %ld\n", static_cast<long>(place.x));
    CHECK(low ? place.x <= 8 : place.x >= 471);
  }
  // A tap at the rim is where the chip says.
  { const bool direct = down(12, 470); CHECK(!direct || (place.x == 12 && place.y == 470)); }
  // A second finger: no jump, on with the chip's steps.
  CHECK(down(200, 240)); for (int i = 0; i < 60; ++i) go(200 + i, 240);
  last = place.x;
  const int before = std::lround(chip.sx);
  CHECK(touch.report(chip, false, 2, before, 240, place) && place.x == last);
  CHECK(touch.report(chip, false, 2, before + 10, 240, place) && place.x == last + 10);
  CHECK(touch.report(chip, false, 1, before + 12, 240, place) && place.x == last + 12);
  // Half a new picture is read again, a chip that never holds still is left out.
  CHECK(down(200, 240)); chip.torn = 2; chip.reads = 0; CHECK(go(203, 240) && chip.reads >= 3 && std::abs(place.x - 202) <= 3);
  chip.torn = 9; last = place.x; CHECK(go(260, 240) && place.x == last); chip.torn = 0;
  // Another chip in the panel: its own places, always.
  { Chip strange; strange.other = true; DirectTouch t(true);
    for (int i = 0; i < 50; ++i) { strange.x = 80 + i * 6; strange.y = 100 + i * 5; strange.scan(true); CHECK(!t.report(strange, true, 1, static_cast<int32_t>(strange.x), static_cast<int32_t>(strange.y), place)); CHECK(!t.report(strange, false, 1, 100, 100, place)); }
    CHECK(!t.trusted()); }
  // The same, and a finger that comes down just where its memory seems to say:
  // the place goes on with the chip's within a tenth of a second.
  { DirectTouch t(true); const int32_t same[3] = {500, 3500, 2750};
    const auto read = [&](uint16_t, uint8_t* to, uint32_t) { std::memcpy(to, same, 12); return true; };
    CHECK(t.report(read, true, 1, 257, 240, place));
    for (int i = 1; i <= 60; ++i) CHECK(t.report(read, false, 1, 257 + 2 * i, 240, place));
    CHECK(place.x > 330 && !t.trusted());
    CHECK(!t.report(read, true, 1, 100, 100, place)); }
  // The other 480x480 boards: nobody has seen it there. The same kind of chip is
  // used after three touches far from each other in both directions.
  { DirectTouch t(false); Chip same;
    const auto tap = [&](double x, double y) { same.x = x; same.y = y; same.scan(true); return t.report(same, true, 1, std::lround(x), std::lround(y), place); };
    for (int i = 0; i < 12; ++i) CHECK(!tap(100 + i * 8, 100 + i * 2));  // a row of taps says nothing about the height
    CHECK(tap(240, 300) && t.used() && t.needs_chip(false, 1));
    for (int i = 1; i <= 60; ++i) { same.x = 240 + i; same.scan(false); CHECK(t.report(same, false, 1, std::lround(same.sx), 300, place)); }
    CHECK(std::abs(place.x - 300) <= 4 && same.sx < 275);
    // Its place runs away from the chip's: given up in the same touch, without
    // a jump, and it has to prove itself anew.
    CHECK(tap(100, 200));
    double at = 100;
    int32_t seen = 100;
    for (int i = 0; i < 40; ++i) { at += 12; same.x = 100 + (i & 1); same.scan(false); CHECK(t.report(same, false, 1, static_cast<int32_t>(at), 200, place)); CHECK(std::abs(place.x - seen) <= 14); seen = place.x; }
    CHECK(!t.trusted() && place.x > 330 && !tap(300, 300)); }
  // Memory that means something else, even numbers that look like a finger's.
  { DirectTouch t(false); unsigned seed = 77; int32_t word[3] = {};
    const auto any = [&](int32_t most) { seed = seed * 1103515245U + 12345U; return static_cast<int32_t>((seed >> 8 & 0xFFFFFF) % static_cast<unsigned>(most + 1)); };
    const auto read = [&](uint16_t, uint8_t* to, uint32_t) { std::memcpy(to, word, 12); return true; };
    int agreed = 0;
    for (int i = 0; i < 200000; ++i) {
      word[0] = 100 + any(900); word[1] = any(word[0] * 13); word[2] = any(word[0] * 11);
      CHECK(!t.report(read, true, 1, any(479), any(479), place));
      agreed += std::abs(t.touch().own_x - t.touch().chip_x) <= 10 && std::abs(t.touch().own_y - t.touch().chip_y) <= 10;
    }
    CHECK(agreed > 100); }
  // A grid that lies the other way round agrees along its middle line only.
  { DirectTouch t(false); Chip turned;
    for (int i = 0; i < 400; ++i) { const double x = 60 + i * 37 % 360, y = 60 + i * 53 % 360; turned.x = 480 - x; turned.y = y; turned.scan(true); CHECK(!t.report(turned, true, 1, std::lround(x), std::lround(y), place)); } }
  std::printf("ok\n");
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), 'ok', out);
const read = (file) => fs.readFileSync(file, 'utf8').replace(/\r\n/g, '\n');
const driver = read('src/devices/guition_esp32_4848s040/device_guition_esp32_4848s040.cpp');
assert.match(driver, /g_touch_direct\.report\(readTouchRegisters, !g_touch_active, points, raw_x, raw_y, place\);\s*if \(direct\) \{\s*mapTouch\(/);
assert.match(driver, /const bool chip_place = g_touch_direct\.needs_chip\(!g_touch_active, points\);\s*const bool read_ok = !chip_place \|\|/);
assert.match(driver, /touch_sample::note\(now_x, now_y, micros\(\), direct\);/, 'a page goes by the place as measured');
for (const board of ['golden_security_gs_t3e_v2', 'golden_security_gs_t3e_v24', 'waveshare_s3_touch_lcd_4', 'waveshare_s3_touch_lcd_4b']) {
  const code = read(`src/devices/${board}/device_${board}.cpp`);
  assert.match(code, /DirectTouch g_touch_direct\(false\);/, `${board}: the chip has to prove itself`);
  assert.match(code, /mapTouch\(raw_x, raw_y, x, y\);[^}]*g_touch_direct\.report\(readTouchRegisters, !g_touch_active, points, raw_x, raw_y, place\);\s*if \(direct\) \{[^}]*\}\s*touch_sample::note\(now_x, now_y, micros\(\), direct\);/, board);
}
assert.match(driver, /DirectTouch g_touch_direct\(true\);/);
const manager = read('src/ui/ui_manager.cpp');
assert.match(manager, /const bool direct = known && sample\.direct;\s*touch_pull\.begin\(down\.x, down\.y, touch_pull_us, direct \? touch_rules::kPullTapSlop : touch_rules::kHeldPullTapSlop,/);
console.log('S3 touch direct: with the finger, calm at rest, the chip\'s place where they disagree');
