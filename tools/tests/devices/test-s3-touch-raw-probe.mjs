// Every slider on the Guition S3 trails a slow finger: its touch chip repeats
// the same point and then steps (2026-10-07: 83 % of its reports), and its
// settings are fixed. A test build looks whether the chip's own measurements
// can be read past that filter. Here against a chip made up of a matrix that
// is live in normal use, and one that only answers command 1.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({
  label: 'touch raw probe',
  harness: String.raw`
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include "src/devices/guition_esp32_4848s040/touch_raw_probe.h"
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
struct Chip {
  bool live = true, command = false, down = false;
  uint32_t end = 0xC000;
  double x = 0, y = 0;
  uint32_t reads = 0, writes = 0, most = 0;
  unsigned seed = 3;
  std::vector<std::string> lines;
  std::vector<uint8_t> heap = std::vector<uint8_t>(TouchRawProbe::kMemory);
  bool read(uint16_t reg, uint8_t* to, uint32_t bytes) {
    ++reads;
    if (bytes > most) most = bytes;
    if (reg == 0x814E) { *to = command ? 0x80 : 0; return true; }
    if (reg + bytes > end) return false;
    for (uint32_t i = 0; i < bytes; ++i) {
      const uint32_t at = reg + i;
      to[i] = static_cast<uint8_t>(at * 31 >> 3);
      if (at < TouchRawProbe::kMatrix || at >= TouchRawProbe::kMatrix + TouchRawProbe::kMatrixBytes) continue;
      const uint32_t n = (at - TouchRawProbe::kMatrix) / 2;
      if (at % 2 == 0) seed = seed * 1103515245U + 12345U;
      int v = 2000 + n % 40;
      if (live || command) v += static_cast<int>(seed >> 16 & 3);
      if (down && (live || command)) {
        const double a = n / 14 - y / 20.0, b = (n % 14 - x / 34.3) * 1.7;
        v -= static_cast<int>(400 * std::exp(-(a * a + b * b) / 3));
      }
      to[i] = static_cast<uint8_t>((at - TouchRawProbe::kMatrix) % 2 ? v >> 8 : v);
    }
    return true;
  }
  bool write(uint16_t reg, uint8_t value) {
    ++writes;
    if (reg == 0x8040) command = value == 1;
    return reg == 0x8040 || reg == 0x814E;
  }
  void line(const char* text) { lines.push_back(text); }
  void* memory() { return heap.data(); }
  bool said(const char* text) const { for (const auto& l : lines) if (l.find(text) != std::string::npos) return true; return false; }
};
int main() {
  // Live: waits, scans, finds the finger, and follows a slow one more finely
  // than the chip's place, which stays and then steps by ten.
  {
    Chip chip; TouchRawProbe probe; uint32_t now = 0;
    const auto run = [&](uint32_t ms, bool down, double x, double y, double speed) {
      chip.down = down;
      for (uint32_t t = 0; t < ms; t += 9, now += 9) {
        chip.x = x + speed * t / 1000; chip.y = y;
        probe.step(chip, down, true, down ? static_cast<int>(chip.x) / 10 * 10 : 0, down ? static_cast<int>(y) : 0, now);
      }
    };
    run(19000, false, 0, 0, 0); CHECK(chip.reads == 0);
    run(8000, false, 0, 0, 0); CHECK(chip.said("No finger") && chip.said("low byte first"));
    run(500, true, 240, 240, 0); run(500, false, 0, 0, 0); CHECK(!chip.said("Finger held"));
    run(3000, true, 240, 240, 0); CHECK(chip.said("Finger held at 240,240") && chip.said("live in normal use") && chip.said("driver 12, sensor 7"));
    run(500, false, 0, 0, 0);
    for (int i = 0; i < 8; ++i) { run(4000, true, 200, 240, 35); run(300, false, 0, 0, 0); }
    CHECK(probe.done() && chip.writes == 0 && chip.most <= 96);
    // The own place in the last drag: moves nearly every time, within a third of a pixel per step.
    std::vector<double> own; int same_chip = 0, last_chip = -1;
    size_t from = 0;
    for (size_t i = 0; i < chip.lines.size(); ++i) if (chip.lines[i].find("Drag 8") != std::string::npos) from = i + 1;
    for (size_t i = from; i < chip.lines.size(); ++i) {
      CHECK(chip.lines[i].size() < 250);
      const char* p = chip.lines[i].c_str() + 11;
      long ms; int cx, cy, d, s; long sum; int used;
      while (std::sscanf(p, "%ld %d,%d %d,%d %ld|%n", &ms, &cx, &cy, &d, &s, &sum, &used) == 6) { own.push_back(s / 100.0 * 34.3); same_chip += cx == last_chip; last_chip = cx; p += used; }
    }
    CHECK(own.size() > 100 && same_chip > static_cast<int>(own.size()) * 7 / 10);
    CHECK(own.back() - own.front() > 80);
    double step = 0; for (size_t i = 1; i < own.size(); ++i) step = std::max(step, std::fabs(own[i] - own[i - 1]));
    CHECK(step < 5);
  }
  // Only by command: asks for it without a finger and with one, gives the
  // places back at once, and ends.
  {
    Chip chip; chip.live = false; TouchRawProbe probe; uint32_t now = 0, held = 0;
    const auto run = [&](uint32_t ms, bool down) {
      chip.down = down; chip.x = 240; chip.y = 240;
      for (uint32_t t = 0; t < ms; t += 9, now += 9) { probe.step(chip, down, true, down ? 240 : 0, down ? 240 : 0, now); held += probe.holds_place(); }
    };
    run(28000, false); run(3000, true); CHECK(chip.said("does not move in normal use") && held == 0);
    run(2500, false); CHECK(chip.said("Command 1, no finger") && !chip.command);
    run(2000, true); CHECK(chip.said("Command 1, finger held") && chip.said("driver 12, sensor 7") && !chip.command && probe.done());
    CHECK(held > 0 && held < 60);
  }
  // Memory that ends early, and none at all.
  { Chip chip; chip.end = 0x8A00; TouchRawProbe probe; for (uint32_t t = 0; t < 40000; t += 9) probe.step(chip, false, true, 0, 0, t); CHECK(probe.done() && chip.said("cannot be read")); }
  std::printf("ok\n");
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), 'ok', out);
const driver = fs.readFileSync('src/devices/guition_esp32_4848s040/device_guition_esp32_4848s040.cpp', 'utf8');
assert.match(driver, /#if defined\(HOMETILES_TEST_BETA\)\nnamespace \{\nTouchRawProbe g_touch_probe;/, 'the measurement is in test builds only');
assert.match(driver, /#else\nbool DeviceGuitionESP324848S040::getTouch\(int16_t& x, int16_t& y\) \{ return readTouch\(x, y\); \}\n#endif/);
console.log('S3 touch raw probe: finds the matrix, follows a slow finger, gives the chip back');
