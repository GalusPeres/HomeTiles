// A picture that slipped on the Guition S3 stayed shifted until the next flash
// write (2026-12-23, after a swipe out of the screensaver). rgb_scanout_watch.h
// sees it from the end-of-frame interrupts; here it reads a simulated panel:
// late and lost interrupts are no slip, a slip is one within a second.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({
  label: 'S3 scanout watch',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <random>
#include "src/devices/common/rgb_scanout_watch.h"
constexpr uint32_t kLine = 548, kLines = 518, kFrame = kLine * kLines, kBlank = kLine * 38, kAhead = 100;
struct Panel {
  std::mt19937 dice{1};
  double mhz;
  uint64_t frame = 0;
  uint32_t slip = 0;       // pixels the stream is late
  double offset_us = 0;    // when the counter wraps
  explicit Panel(double clock) : mhz(clock) {}
  // The time of the interrupt that reports the end of the next frame.
  uint32_t next(double worst_late_us) {
    // The last pixel is fetched kAhead pixels before it is shown; pixels that
    // do not fit into the frame any more wait for the next one.
    const uint32_t visible_end = kLine * 480 - 68;
    double clock = static_cast<double>(frame) * kFrame + visible_end - kAhead + slip;
    if (slip > kAhead) clock += kBlank + (kLine - 480);
    ++frame;
    double late = 2.0 + (dice() % 100) / 50.0;
    if (dice() % 4 == 0) late += worst_late_us * (dice() % 1000) / 1000.0;
    return static_cast<uint32_t>(static_cast<uint64_t>(offset_us + clock / mhz + late));
  }
};
int fail(const char* what, long value) { std::printf("%s %ld\n", what, value); return 1; }
int main() {
  for (uint32_t seed = 1; seed <= 6; ++seed) for (uint32_t mhz : {12U, 6U}) {
    // Three hours in step, interrupts up to 6 ms late, every 50th lost.
    Panel panel(mhz);
    panel.dice.seed(seed);
    panel.offset_us = 4294967296.0 - 60e6;  // the microsecond counter wraps after a minute
    rgb_scanout::Watch watch;
    watch.restart(kFrame, kBlank, mhz);
    const long frames = static_cast<long>(3.0 * 3600.0 * 1e6 * mhz / kFrame);
    for (long i = 0; i < frames; ++i) {
      const uint32_t at = panel.next(6000);
      if (i % 50 != 49) watch.frame(at);
      if (watch.slipped()) return fail("false alarm in frame", i);
    }
    const int32_t spread = watch.take_spread();
    if (spread >= static_cast<int32_t>(kBlank / 2)) return fail("spread", spread);
    // A slip of every size beyond the FIFOs.
    for (uint32_t slip : {101U, 137U, 480U, 5000U, 60000U, 120000U, 200000U}) {
      Panel slipping(mhz);
      watch.restart(kFrame, kBlank, mhz);
      for (int i = 0; i < 200; ++i) watch.frame(slipping.next(3000));
      if (watch.slipped()) return fail("before the slip", slip);
      slipping.slip = slip;
      int seen = -1;
      for (int i = 0; i < 40 && seen < 0; ++i) {
        watch.frame(slipping.next(3000));
        if (watch.slipped()) seen = i;
      }
      if (seen < 0 || seen > 24) return fail("not seen, slip", slip);
      if (watch.slipped() < static_cast<int32_t>(kBlank)) return fail("too small, slip", slip);
      // The restart puts the stream in step again.
      slipping.slip = 0;
      watch.restart(kFrame, kBlank, mhz);
      for (int i = 0; i < 200; ++i) watch.frame(slipping.next(3000));
      if (watch.slipped()) return fail("after the restart", slip);
    }
    // Stopped for a flash write: nothing counts.
    watch.stop();
    panel.slip = 5000;
    for (int i = 0; i < 100; ++i) watch.frame(panel.next(0));
    if (watch.slipped()) return fail("stopped", 0);
  }
  // A pixel clock 20 ppm beside the nominal one drifts but does not slip.
  Panel off(12.00024);
  rgb_scanout::Watch watch;
  watch.restart(kFrame, kBlank, 12);
  for (long i = 0; i < 400000; ++i) {
    watch.frame(off.next(1000));
    if (watch.slipped()) return fail("drift", i);
  }
  std::printf("ok\n");
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), 'ok');

// One or two pixels too far right (user 2026-12-23) are far below what Watch
// sees. Place counts CPU cycles, 20 a pixel; the interrupt has some jitter, and
// now and then it is late by milliseconds.
const place = compileAndRun({
  label: 'S3 picture place',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <random>
#include "src/devices/common/rgb_scanout_watch.h"
constexpr uint32_t kFrame = 548 * 518, kPixel = 20;
struct Panel {
  std::mt19937 dice;
  uint64_t frame = 0;
  int slip = 0;
  double ppm = 0;
  int apart = 0;   // the second framebuffer's last pixels take longer
  explicit Panel(uint32_t seed) : dice(seed) {}
  uint32_t next(uint32_t index) {
    double at = 4294967296.0 - 3e8 + static_cast<double>(frame++) * kFrame * kPixel * (1.0 + ppm * 1e-6) + slip * static_cast<int>(kPixel) + (index ? apart : 0);
    at += dice() % 60;                                 // the interrupt's own jitter
    if (dice() % 5 == 0) at += dice() % 200000;        // another one was running
    return static_cast<uint32_t>(static_cast<uint64_t>(at));
  }
};
int fail(const char* what, long value) { std::printf("%s %ld\n", what, value); return 1; }
int main() {
  for (uint32_t seed = 1; seed <= 20; ++seed) {
    Panel panel(seed);
    panel.apart = static_cast<int>(seed % 4) * 9;
    rgb_scanout::Place place;
    place.restart(kFrame * kPixel, kPixel);
    // An hour of pages, popups and lost interrupts: it stands where it stood.
    uint32_t index = 0;
    for (long i = 0; i < 152000; ++i) {
      if (panel.dice() % 400 == 0) {
        for (int k = 0; k < 12; ++k) place.frame(panel.next(index), index, false);
        index ^= 1;
      }
      const uint32_t at = panel.next(index);
      if (i % 70 != 69) place.frame(at, index, true);
      if (const int32_t moved = place.slipped()) return fail("moved by itself", moved);
    }
    // Every slip from one pixel on is seen within six seconds, as large as it
    // is, and is gone after the stream started again: the place was kept.
    for (int slip : {1, 2, 3, 7, 40}) {
      panel.slip = slip;
      int32_t seen = 0;
      int frames = 0;
      while (!seen && frames < 230) { place.frame(panel.next(index), index, true); seen = place.slipped(); ++frames; }
      if (seen != slip) return fail("slip seen as", seen * 100 + slip);
      panel.slip = 0;
      for (int k = 0; k < 8; ++k) place.frame(panel.next(index), index, false);
      for (int k = 0; k < 400; ++k) { place.frame(panel.next(index), index, true); if (place.slipped()) return fail("after the restart", slip); }
    }
  }
  // Clocks that differ are found out and nothing is measured; a difference
  // too small for that is followed.
  for (double ppm : {0.001, 0.003, 0.01, 0.05, 0.1, 20.0, -0.002, -5.0}) {
    Panel off(3);
    off.ppm = ppm;
    rgb_scanout::Place place;
    place.restart(kFrame * kPixel, kPixel);
    for (long i = 0; i < 100000; ++i) { place.frame(off.next(0), 0, true); if (place.slipped()) return fail("drift", i); }
    if (ppm >= 0.05 && !place.drifts()) return fail("drift not found", static_cast<long>(ppm * 1000));
    if (ppm > -0.01 && ppm <= 0.01 && place.drifts()) return fail("no drift", static_cast<long>(ppm * 1000));
  }
  std::printf("ok\n");
}
`,
});
assert.equal(place.trim(), 'ok');

const driver = fs.readFileSync(new URL('../../../src/devices/guition_esp32_4848s040/device_guition_esp32_4848s040.cpp', import.meta.url), 'utf8');
const straighten = driver.slice(driver.indexOf('void straightenPicture()'), driver.indexOf('static bool IRAM_ATTR onVsync('));
assert.match(straighten, /if \(atomic_pending_ \|\| storage_transition_ \|\| sliding_\) return;/, 'never while a hidden frame is drawn or storage writes');
assert.match(straighten, /canonicalizeForStorage\(\)[\s\S]*restartAfterStorage\(wait_ms\)/, 'the proven one-shot restart');
assert.match(driver, /watch_\.frame\(static_cast<uint32_t>\(esp_timer_get_time\(\)\)\)/);
const canonical = driver.slice(driver.indexOf('bool canonicalizeForStorage()'), driver.indexOf('esp_err_t restartAfterStorage('));
assert.match(canonical, /watch_\.stop\(\);/, 'a flash write is no slip');
const restart = driver.slice(driver.indexOf('esp_err_t restartAfterStorage('), driver.indexOf('esp_err_t setPixelClockAndResynchronize('));
assert.match(restart, /if \(restart_vsync_seen_\) \{[\s\S]*watch_\.restart\(/, 'the watch starts over with the stream');
// The picture's place outlives such a restart; only another pixel clock or CPU
// clock starts it anew. The log tells what came before, nothing is corrected.
assert.match(restart, /if \(!place_\.running\(\)\) \{\s*startPlace\(\);\s*\} else if \(!place_marked_\) \{\s*place_\.known_as_right\(\);/);
assert.match(driver, /const uint32_t cycles = esp_cpu_get_cycle_count\(\);\s*auto\* self/, 'read before anything else');
assert.equal([...straighten.matchAll(/restartAfterStorage\(/g)].length, 1, 'only a large slip restarts the stream');
console.log('S3 scanout watch: slips seen, late and lost interrupts are none');
