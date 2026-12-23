// The LED strip's effects and colors (src/io/led_effects.h): every effect
// moves smoothly, colors reach the strip in its chip's order, the white LED
// of an RGBW strip takes over white, and the supply is never asked for more
// current than it has. Runs on the host.
import assert from 'node:assert/strict';

import {compileAndRun} from '../../lib/cpp-host.mjs';

const output = compileAndRun({label: 'LED effects', harness: String.raw`
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include "src/io/led_effects.h"
using namespace led_effects;
int failed = 0;
void check(bool ok, const char* what) { if (!ok) { std::printf("FAILED %s\n", what); failed = 1; } }
int diff(const Color& a, const Color& b) { return std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b); }
int main() {
  for (uint8_t i = 0; i < static_cast<uint8_t>(Effect::Count); ++i) {
    Effect e = Effect::Count;
    check(parse(name(static_cast<Effect>(i)), e) && e == static_cast<Effect>(i), "every name reads back");
  }
  Effect kept = Effect::Fire;
  check(!parse("disco", kept) && kept == Effect::Fire && !parse(nullptr, kept), "an unknown name changes nothing");
  const Color warm{255, 180, 107};
  check(diff(pixel(Effect::Off, warm, 3, 10, 1234), warm) == 0, "without an effect the color itself");

  // No effect jumps from one frame (25 ms) to the next, at any length.
  for (uint8_t e = 1; e < static_cast<uint8_t>(Effect::Count); ++e) {
    for (uint16_t count : {1, 8, 60, 300}) {
      int worst = 0;
      for (uint32_t t = 0; t < 30000; t += 25) {
        for (uint16_t i = 0; i < count; i += (count > 60 ? 7 : 1)) {
          const int d = diff(pixel(static_cast<Effect>(e), warm, i, count, t), pixel(static_cast<Effect>(e), warm, i, count, t + 25));
          if (d > worst) worst = d;
        }
      }
      // Sparkle flashes and Chase's head arrive within two frames.
      const int allowed = e == static_cast<uint8_t>(Effect::Sparkle) ? 140 : e == static_cast<uint8_t>(Effect::Chase) ? 280 : 90;
      if (worst > allowed) { std::printf("FAILED %s with %u LEDs jumps by %d\n", name(static_cast<Effect>(e)), count, worst); failed = 1; }
    }
  }
  // A rainbow along the strip, and moving.
  check(diff(pixel(Effect::Rainbow, warm, 0, 60, 0), pixel(Effect::Rainbow, warm, 30, 60, 0)) > 300, "rainbow along the strip");
  check(diff(pixel(Effect::Rainbow, warm, 0, 60, 0), pixel(Effect::Rainbow, warm, 0, 60, 4000)) > 300, "rainbow moves");
  // Breathing stays in its color and never goes dark.
  uint8_t low = 255, high = 0;
  for (uint32_t t = 0; t < 5000; t += 10) { const Color c = pixel(Effect::Breathe, warm, 0, 1, t); if (c.r < low) low = c.r; if (c.r > high) high = c.r; }
  check(low >= 20 && low <= 32 && high >= 250, "breathe from a tenth to full");
  // Chase: one bright head, a tail behind it, dark ahead.
  int bright = 0, dark = 0;
  for (uint16_t i = 0; i < 60; ++i) { const Color c = pixel(Effect::Chase, warm, i, 60, 1000); if (c.r > 230) ++bright; if (c.r == 0) ++dark; }
  check(bright >= 1 && bright <= 2 && dark >= 35, "chase has one head");
  // Fire stays in red to yellow.
  for (uint32_t t = 0; t < 20000; t += 50) { const Color c = pixel(Effect::Fire, warm, static_cast<uint16_t>(t % 60), 60, t); check(c.r >= c.g && c.g >= c.b && c.r >= 90, "fire colors"); }

  // The strip's own order.
  uint8_t out[4] = {};
  put(Model::Ws2812b, {255, 0, 0}, 255, out); check(out[0] == 0 && out[1] == 255 && out[2] == 0, "WS2812B: green, red, blue");
  put(Model::Ws2811, {255, 0, 0}, 255, out); check(out[0] == 255 && out[1] == 0, "WS2811: red, green, blue");
  put(Model::Sk6812Rgbw, {255, 255, 255}, 255, out); check(out[0] == 0 && out[1] == 0 && out[2] == 0 && out[3] == 255, "RGBW: white by the white LED");
  put(Model::Sk6812Rgbw, {255, 0, 0}, 255, out); check(out[1] == 255 && out[3] == 0, "RGBW: red without white");
  put(Model::Ws2812b, {255, 255, 255}, 128, out); check(out[0] > 50 && out[0] < 80, "half brightness looks like half");
  put(Model::Ws2812b, {255, 255, 255}, 3, out); check(out[0] == 1, "the lowest brightness still glows");
  put(Model::Ws2812b, {0, 0, 0}, 255, out); check(out[0] == 0 && out[1] == 0 && out[2] == 0, "black is off");

  // 60 white LEDs at full need 3.6 A: half an ampere is all a USB port gives.
  uint8_t frame[180];
  for (uint8_t& b : frame) b = 255;
  limitCurrent(frame, sizeof(frame), 60, 500);
  uint32_t sum = 0; for (uint8_t b : frame) sum += b;
  check(sum * 20 / 255 + 60 <= 500 && sum * 20 / 255 + 60 > 440, "within the supply and not much below");
  for (uint8_t& b : frame) b = 10;
  limitCurrent(frame, sizeof(frame), 60, 500); check(frame[0] == 10, "a dim frame stays as it is");

  check(pace(1) == 51 && pace(50) == 256 && pace(100) == 1280 && pace(0) == 51 && pace(200) == 1280, "speed");
  check(gamma(0) == 0 && gamma(255) == 255 && gamma(2) == 0, "gamma");
  std::printf("%s", failed ? "" : "ok");
  return failed;
}
`});
if (output !== null) assert.equal(output.trim(), 'ok');
console.log('LED effects move smoothly and stay within the supply');
