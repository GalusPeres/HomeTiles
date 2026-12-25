// An RGB panel's pixel clock stands still for a short flash write
// (src/devices/common/rgb_pause.h), so the screen no longer goes dark for every
// setting (user 2026-12-25). The real header runs here against a panel that
// takes a pixel with every clock, a DMA with a small FIFO that gets nothing
// while the flash has the bus, and the real watch over the picture. Without the
// pause the picture slips here as it does on the glass.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n/g, '\n');
const files = {
  'sdkconfig.h': '#pragma once\n#define CONFIG_IDF_TARGET_ESP32S3 1\n',
  'esp_timer.h': '#pragma once\n#include <cstdint>\nint64_t esp_timer_get_time();\n',
  'esp_rom_sys.h': '#pragma once\n#include <cstdint>\nvoid esp_rom_delay_us(uint32_t us);\n',
  'soc/lcd_cam_struct.h': `#pragma once
#include <cstdint>
struct LcdCam { struct { uint32_t lcd_clk_sel; } lcd_clock; };
extern LcdCam LCD_CAM;
`,
  'src/devices/common/rgb_panel_dma.h': `#pragma once
namespace rgb_panel_dma {
constexpr int kChannels = 5;
bool sends_to_panel(int channel);
void forget_dry(int channel);
bool ran_dry(int channel);
}
`,
};
const harness = String.raw`
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include "src/devices/common/rgb_pause.h"
#include "src/devices/common/rgb_scanout_watch.h"
#include "src/devices/common/storage_guard.h"

#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::fflush(stdout); std::_Exit(1); } } while (0)

// The Guition S3's stream (548 x 518 clocks, 12 MHz), a microsecond at a time.
constexpr uint32_t kClocks = 12, kLine = 548, kLines = 518, kRows = 480, kFrame = kLine * kLines;
constexpr int32_t kFifo = 100;
LcdCam LCD_CAM;
struct Sim {
  uint64_t us = 0;
  uint32_t clock = 0;        // of this frame, the active rows first
  int32_t fifo = kFifo;
  uint32_t sent = 0;         // pixels the DMA has sent of the picture
  volatile uint32_t frames = 0;
  bool flash = false, dry = false, stuck = false;
  uint32_t dark_us = 0; bool dark = false;
  uint32_t held_row_us = 0;  // the clock stood within the picture
  rgb_scanout::Watch watch;
} sim;
bool active_pixel(uint32_t clock) { return clock < kRows * kLine && clock % kLine < 480; }
void step() {
  ++sim.us;
  if (sim.dark) ++sim.dark_us;
  const bool runs = LCD_CAM.lcd_clock.lcd_clk_sel != 0 && !sim.stuck;
  if (!runs && active_pixel(sim.clock)) ++sim.held_row_us;
  for (uint32_t i = 0; runs && i < kClocks; ++i) {
    if (active_pixel(sim.clock)) {
      if (sim.fifo > 0) --sim.fifo; else sim.dry = true;   // the panel goes on without a pixel
    }
    if (++sim.clock == kFrame) sim.clock = 0;
  }
  if (sim.flash) return;
  while (sim.fifo < kFifo) {
    ++sim.fifo;
    if (++sim.sent == kRows * 480) {
      sim.sent = 0;
      sim.frames = sim.frames + 1;
      sim.watch.frame(static_cast<uint32_t>(sim.us));
    }
  }
}
int64_t esp_timer_get_time() { step(); return static_cast<int64_t>(sim.us); }
void esp_rom_delay_us(uint32_t us) { while (us--) step(); }
bool rgb_panel_dma::sends_to_panel(int channel) { return channel == 3; }
void rgb_panel_dma::forget_dry(int channel) { CHECK(channel == 3); sim.dry = false; }
bool rgb_panel_dma::ran_dry(int channel) { CHECK(channel == 3); return sim.dry; }

void run(uint32_t us) { while (us--) step(); }
void flash(uint32_t us) { sim.flash = true; run(us); sim.flash = false; }
int g_darkened = 0;
struct Screen {
  static bool pause() { return rgb_pause::begin(); }
  static bool resume() { uint32_t us = 0; return rgb_pause::end(us); }
  static void darken() { ++g_darkened; sim.dark = true; run(8000); }
  // The stream starts anew, in step.
  static void lighten() {
    sim.clock = 0; sim.sent = 0; sim.fifo = kFifo; sim.stuck = false;
    sim.watch.restart(kFrame, kLine * (kLines - kRows), kClocks);
    run(60000);
    sim.dark = false;
  }
};
void fresh(bool direct = true) {
  sim = Sim();
  LCD_CAM.lcd_clock.lcd_clk_sel = 3;
  g_darkened = 0;
  rgb_pause::g_off = false;
  sim.watch.restart(kFrame, kLine * (kLines - kRows), kClocks);
  rgb_pause::offer({&sim.frames, kFrame / kClocks, 60, direct, nullptr, [](uint32_t us) { sim.watch.stood(us); }});
  run(500000);
  CHECK(!sim.watch.slipped());
}

int main() {
  // Without a pause: 5 ms of flash, and the picture is shifted for good.
  fresh();
  run(7000);
  flash(5000);
  run(1000000);
  CHECK(sim.dry && sim.watch.slipped() != 0);

  // Every place of the frame the write may be asked for at.
  for (uint32_t at = 0; at < kFrame / kClocks; at += 1171) {
    fresh();
    run(at);
    StorageGuard<Screen> guard;
    guard.begin(true);
    CHECK(LCD_CAM.lcd_clock.lcd_clk_sel == 0);
    flash(5000);
    guard.begin(true);   // one within the other: one pause
    flash(1000);
    guard.end();
    CHECK(LCD_CAM.lcd_clock.lcd_clk_sel == 0);
    guard.end();
    CHECK(LCD_CAM.lcd_clock.lcd_clk_sel == 3);
    CHECK(!sim.dry && !g_darkened && !sim.dark_us);
    CHECK(sim.held_row_us == 0);   // between two frames, no row stood brighter
    run(1000000);
    CHECK(!sim.watch.slipped());   // nor does the watch take the pause for a slip
  }

  // A long write is hidden as before, also one inside a brief one.
  fresh();
  {
    StorageGuard<Screen> guard;
    guard.begin(false);
    flash(200000);
    guard.end();
    CHECK(g_darkened == 1 && sim.dark_us > 200000 && !sim.dark);
    guard.begin(true);
    flash(3000);
    guard.begin(false);
    CHECK(LCD_CAM.lcd_clock.lcd_clk_sel == 3 && sim.dark);
    flash(90000);
    guard.end();
    CHECK(sim.dark);     // what the brief one still writes is hidden too
    flash(3000);
    guard.end();
    CHECK(g_darkened == 2 && !sim.dark);
    guard.end();         // one too many
    CHECK(g_darkened == 2);
    run(500000);
    CHECK(!sim.watch.slipped());
  }

  // A panel that does not go on afterwards, and one whose DMA ran dry all the
  // same: the stream starts anew at once, and from then on dark as before.
  for (const bool stuck : {true, false}) {
    fresh();
    StorageGuard<Screen> guard;
    guard.begin(true);
    flash(5000);
    if (stuck) sim.stuck = true; else sim.dry = true;
    guard.end();
    CHECK(g_darkened == 1 && !sim.dark && !sim.stuck);
    run(500000);
    CHECK(!sim.watch.slipped());
    guard.begin(true);
    CHECK(g_darkened == 2 && LCD_CAM.lcd_clock.lcd_clk_sel == 3);
    guard.end();
  }
  // Behind bounce buffers the DMA's flag says nothing about the picture.
  fresh(false);
  {
    StorageGuard<Screen> guard;
    guard.begin(true);
    sim.dry = true;
    guard.end();
    CHECK(!g_darkened);
  }
  // No panel, or one whose frames do not end: dark as before, without waiting
  // forever.
  fresh();
  sim.stuck = true;
  { StorageGuard<Screen> guard; guard.begin(true); CHECK(g_darkened == 1); guard.end(); }
  rgb_pause::offer({});
  { StorageGuard<Screen> guard; guard.begin(true); CHECK(g_darkened == 2); guard.end(); }
  std::printf("OK\n");
}
`;
const ran = compileAndRun({label: "The panel's pause", harness, files});
if (ran !== null) assert.match(ran, /^OK$/m);

// Settings are the brief writes, on every S3 board; whatever writes files stays
// hidden.
const batch = read('src/core/config/batched_nvs_write.h');
assert.equal([...batch.matchAll(/inline constexpr Device::StorageWrite kNeedsDisplayGuard = Device::StorageWrite::Brief;/g)].length, 2);
const device = read('src/devices/device.h');
assert.match(device, /explicit ScopedStorageWrite\(bool active = true\)/);
assert.match(device, /explicit ScopedStorageWrite\(StorageWrite kind\)/);
const dispatch = read('src/devices/device.cpp');
assert.match(dispatch, /void storageWriteBegin\(StorageWrite kind\) \{\s*#if S3_STORAGE_GUARD\s*g_storage_guard\.begin\(kind == StorageWrite::Brief\);/);
for (const [file, count] of [
  ['src/devices/common/rgb_sliding_display.h', 1],
  ['src/devices/waveshare_s3_touch_lcd_7/device_waveshare_s3_touch_lcd_7.cpp', 1],
  ['src/devices/waveshare_s3_touch_lcd_7b/device_waveshare_s3_touch_lcd_7b.cpp', 1],
  ['src/devices/btt_panda_touch/device_btt_panda_touch.cpp', 1]]) {
  assert.equal([...read(file).matchAll(/rgb_pause::offer\(/g)].length, count, file);
}
// A slip found right after a pause ends the pauses.
assert.match(read('src/devices/common/rgb_sliding_display.h'), /if \(rgb_pause::just_ended\(\)\) \{\s*rgb_pause::give_up\(\);/);
console.log('A setting is written while the pixel clock stands still, the picture stays: PASS');
