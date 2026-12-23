// Every slider on the Guition S3 trails a slow finger: its touch chip repeats
// the same point and then steps (2026-10-07: 83 % of its reports), and its
// settings are fixed. A test build prints the part of the chip's memory that
// changes with a finger down. Here against a made-up chip whose measurements
// lie right before Goodix' address, and one that shows them by command 1 only.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({
  label: 'touch raw probe',
  harness: String.raw`
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include "src/devices/guition_esp32_4848s040/touch_raw_probe.h"
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
using P = TouchRawProbe;
struct Chip {
  bool live = true, command = false, down = false, broken = false;
  double x = 0, y = 0;
  uint32_t writes = 0, most = 0, lines_in_step = 0;
  std::vector<std::string> lines;
  std::vector<uint8_t> heap = std::vector<uint8_t>(P::kMemory + 16, 0xA5);
  bool read(uint16_t reg, uint8_t* to, uint32_t bytes) {
    if (bytes > most) most = bytes;
    if (reg == 0x814E) { *to = 0x80; return true; }
    if (broken || reg < P::kFrom || reg + bytes > 0xC000) return false;
    for (uint32_t i = 0; i < bytes; ++i) {
      const uint32_t at = reg + i;
      to[i] = static_cast<uint8_t>(at * 31 >> 3);
      if (at < P::kArea || at >= P::kArea + P::kAreaBytes) continue;
      const uint32_t n = (at - P::kArea) / 2;
      const double a = n / 14 - y / 20.0, b = (n % 14 - x / 34.3) * 1.7;
      const int v = down && (live || command) ? static_cast<int>(224 * std::exp(-(a * a + b * b) / 3)) : 0;
      to[i] = static_cast<uint8_t>((at - P::kArea) % 2 ? v : v >> 8);
    }
    return true;
  }
  bool write(uint16_t reg, uint8_t value) {
    ++writes;
    if (reg == 0x8040) command = value == 1;
    return reg == 0x8040 || reg == 0x814E;
  }
  void line(const char* text) { lines.push_back(text); ++lines_in_step; }
  void* memory() { return heap.data(); }
  int said(const char* text) const { int n = 0; for (const auto& l : lines) n += l.find(text) != std::string::npos; return n; }
};
int main() {
  for (const bool live : {true, false}) {
    Chip chip; chip.live = live;
    P probe; uint32_t now = 0, held = 0; bool one = true;
    const auto run = [&](uint32_t ms, bool down, double x, double y, double speed) {
      chip.down = down;
      for (uint32_t t = 0; t < ms; t += 9, now += 9) {
        chip.x = x + speed * t / 1000; chip.y = y; chip.lines_in_step = 0;
        probe.step(chip, down, down ? static_cast<int>(chip.x) : 0, down ? static_cast<int>(y) : 0, now);
        held += probe.holds_place();
        one = one && chip.lines_in_step <= 3;
      }
    };
    run(19000, false, 0, 0, 0); CHECK(chip.most == 0);
    run(8000, false, 0, 0, 0); CHECK(chip.said("1. Hold a finger"));
    // A drag is no held finger.
    run(1200, true, 100, 240, 150); run(300, false, 0, 0, 0); CHECK(!chip.said("finger held at"));
    run(5000, true, 171, 190, 0); CHECK(chip.said("Normal use, finger held at 171,190") && chip.said("2. Lift for 5 s") && chip.writes == 0);
    const int normal = chip.said("|");
    CHECK(live ? normal >= 4 && normal <= 12 : chip.said("0 lines changed") == 1);
    run(5000, false, 0, 0, 0); CHECK(!chip.command && held > 0);
    run(5000, true, 171, 190, 0); CHECK(!chip.command && chip.said("By command 1, finger held at 171,190") && chip.said("3. Drag slowly"));
    CHECK(chip.said("|") - normal >= 4);
    held = 0;
    for (int i = 0; i < 4; ++i) { run(3000, true, 120, 190, 35); run(2500, false, 0, 0, 0); }
    CHECK(probe.done() && held == 0 && chip.said("Picture ") == 36 && chip.most <= 96 && one);
    for (const auto& l : chip.lines) CHECK(l.size() < 150);
    for (size_t i = P::kMemory; i < chip.heap.size(); ++i) CHECK(chip.heap[i] == 0xA5);
    if (!live) continue;
    // What it printed is what the chip had: the largest value of a picture is
    // under the finger, high byte first.
    double worst = 0; int x = 0, y = 0, best = -1, at = 0, pictures = 0;
    const auto close = [&] { if (best > 0) { worst = std::fmax(worst, std::fabs(at / 14 - y / 20.0)); worst = std::fmax(worst, std::fabs(at % 14 - x / 34.3)); ++pictures; } best = -1; };
    for (const auto& l : chip.lines) {
      unsigned long n, ms; unsigned from; char bytes[80];
      if (l.find("Picture ") != std::string::npos) close();
      if (std::sscanf(l.c_str(), "[TouchRaw] Picture %lu at %lu ms, chip %d,%d", &n, &ms, &x, &y) == 4) { best = 0; continue; }
      if (best < 0 || std::sscanf(l.c_str(), "[TouchRaw] %4X %56s", &from, bytes) != 2 || std::strlen(bytes) != 56) continue;
      for (int i = 0; i < 14; ++i) { unsigned v; std::sscanf(bytes + 4 * i, "%4X", &v); if (static_cast<int>(v) > best) { best = static_cast<int>(v); at = static_cast<int>((from - P::kArea) / 2) + i; } }
    }
    close();
    CHECK(pictures == 36 && worst <= 0.55);
  }
  { Chip chip; chip.broken = true; P probe; for (uint32_t t = 0; t < 40000; t += 9) probe.step(chip, false, 0, 0, t); CHECK(probe.done() && chip.said("cannot be read") && !chip.writes); }
  std::printf("ok\n");
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), 'ok', out);
const driver = fs.readFileSync('src/devices/guition_esp32_4848s040/device_guition_esp32_4848s040.cpp', 'utf8');
assert.match(driver, /#if defined\(HOMETILES_TEST_BETA\)\nnamespace \{\nTouchRawProbe g_touch_probe;/, 'the measurement is in test builds only');
assert.match(driver, /#else\nbool DeviceGuitionESP324848S040::getTouch\(int16_t& x, int16_t& y\) \{ return readTouch\(x, y\); \}\n#endif/);
console.log('S3 touch raw probe: prints the memory under the finger, one line a step, and gives the chip back');
