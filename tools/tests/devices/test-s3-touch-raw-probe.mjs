// Every slider on the Guition S3 trails a slow finger: its touch chip repeats
// the same point and then steps (2026-10-07: 83 % of its reports), and its
// settings are fixed. A test build prints the part of the chip's memory where
// its measurements should be, along ordinary touches. Here against a made-up
// chip that has them there, and one that answers nothing below 0x8000.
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
constexpr uint16_t kMatrix = 0x7B9C;  // 12 lines of 14
struct Chip {
  bool open = true, down = false, refuses = false;
  double x = 0, y = 0;
  uint32_t most = 0, in_step = 0, bytes_in_step = 0;
  unsigned seed = 5;
  std::vector<std::string> lines;
  std::vector<uint8_t> heap = std::vector<uint8_t>(P::kMemory + 16, 0xA5);
  bool read(uint16_t reg, uint8_t* to, uint32_t bytes) {
    if (bytes > most) most = bytes;
    bytes_in_step += bytes;
    if (refuses) return false;
    for (uint32_t i = 0; i < bytes; ++i) {
      const uint32_t at = reg + i;
      to[i] = static_cast<uint8_t>(at * 31 >> 3);
      if (at < 0x8000 && !open) to[i] = 0;
      if (!open || at < kMatrix || at >= kMatrix + 336) continue;
      const uint32_t n = (at - kMatrix) / 2;
      if (at % 2 == 0) seed = seed * 1103515245U + 12345U;
      const double a = n / 14 + 0.5 - y / 40.0, b = n % 14 + 0.5 - x / 34.3;
      const int v = static_cast<int>(seed >> 16 & 7) - 4 + (down ? static_cast<int>(630 * std::exp(-(a * a + b * b))) : 0);
      to[i] = static_cast<uint8_t>(at % 2 ? v >> 8 : v);
    }
    return true;
  }
  void line(const char* text) { lines.push_back(text); ++in_step; }
  void* memory() { return heap.data(); }
  int said(const char* text) const { int n = 0; for (const auto& l : lines) n += l.find(text) != std::string::npos; return n; }
};
int main() {
  Chip chip; P probe; uint32_t now = 0; bool calm = true, down_line = false;
  const auto run = [&](uint32_t ms, bool down, double x, double y, double speed) {
    chip.down = down;
    for (uint32_t t = 0; t < ms; t += 9, now += 9) {
      chip.x = x + speed * t / 1000; chip.y = y; chip.in_step = chip.bytes_in_step = 0;
      probe.step(chip, down, down ? static_cast<int>(chip.x) : 0, down ? static_cast<int>(y) : 0, now);
      calm = calm && chip.in_step <= 2 && chip.bytes_in_step <= P::kArea + P::kKnotBytes;
      down_line = down_line || (down && chip.in_step);
    }
  };
  run(19000, false, 0, 0, 0); CHECK(chip.most == 0);
  run(6000, false, 0, 0, 0); CHECK(chip.said("Below 0x8000") == 1 && chip.said("Now use the panel") == 1);
  run(120, true, 100, 100, 0); run(300, false, 0, 0, 0); CHECK(!chip.said("First touch"));  // a tap
  run(2000, true, 171, 190, 35); CHECK(!chip.said("First touch"));  // nothing is printed under the finger
  run(1500, false, 0, 0, 0); CHECK(chip.said("First touch, chip 1") == 1 && chip.said("|") >= 3 && chip.said("Pictures of") == 1);
  for (int i = 0; i < 4; ++i) { run(1500, true, 120 + 40 * i, 190 + 30 * i, 65); run(3000, false, 0, 0, 0); }
  CHECK(probe.done() && chip.said("Picture ") == 24 && chip.said("Done") == 1 && chip.most <= 96 && calm && !down_line);
  for (const auto& l : chip.lines) CHECK(l.size() < 200);
  for (size_t i = P::kMemory; i < chip.heap.size(); ++i) CHECK(chip.heap[i] == 0xA5);
  // The printed pictures hold the finger: the middle of what is there is where
  // it was, to a third of a knot.
  double sum = 0, across = 0, along = 0, worst = 0; int x = 0, y = 0, pictures = 0;
  const auto close = [&] { if (sum > 0) { worst = std::fmax(worst, std::fabs(across / sum - x / 34.3)); worst = std::fmax(worst, std::fabs(along / sum - y / 40.0)); ++pictures; } sum = across = along = 0; };
  bool on = false;
  for (const auto& l : chip.lines) {
    unsigned long n, ms; unsigned from; char bytes[80];
    if (l.find("Picture ") != std::string::npos) { close(); on = std::sscanf(l.c_str(), "[TouchRaw] Picture %lu at %lu ms, chip %d,%d", &n, &ms, &x, &y) == 4; CHECK(on); continue; }
    if (!on || std::sscanf(l.c_str(), "[TouchRaw] %4X %56s", &from, bytes) != 2 || std::strlen(bytes) != 56) continue;
    for (unsigned i = 0; i < 14; ++i) {
      unsigned low, high; std::sscanf(bytes + 4 * i, "%2X%2X", &low, &high);
      const unsigned at = from + 2 * i;
      const int v = static_cast<int16_t>(high << 8 | low);
      if (at < kMatrix || at >= kMatrix + 336 || v < 20) continue;
      sum += v; across += v * ((at - kMatrix) / 2 % 14 + 0.5); along += v * ((at - kMatrix) / 28 + 0.5);
    }
  }
  close();
  CHECK(pictures == 24 && worst < 0.34);
  { Chip shut; shut.open = false; P p; for (uint32_t t = 0; t < 30000; t += 9) p.step(shut, false, 0, 0, t); CHECK(p.done() && shut.said("nothing to be read there")); }
  { Chip no; no.refuses = true; P p; for (uint32_t t = 0; t < 30000; t += 9) p.step(no, false, 0, 0, t); CHECK(p.done() && no.said("refuses 0x6B44")); }
  std::printf("ok\n");
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), 'ok', out);
const driver = fs.readFileSync('src/devices/guition_esp32_4848s040/device_guition_esp32_4848s040.cpp', 'utf8');
assert.match(driver, /#if defined\(HOMETILES_TEST_BETA\)\nnamespace \{\nTouchRawProbe g_touch_probe;/, 'the measurement is in test builds only');
assert.match(driver, /#else\nbool DeviceGuitionESP324848S040::getTouch\(int16_t& x, int16_t& y\) \{ return readTouch\(x, y\); \}\n#endif/);
console.log('S3 touch raw probe: prints the lower memory along ordinary touches, never under the finger');
