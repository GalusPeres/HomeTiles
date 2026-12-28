// An RGB panel's pixel clock stands still for a short flash write
// (src/devices/common/rgb_pause.h), so the screen no longer goes dark for every
// setting (user 2026-12-25), and once for every piece of a tile's files, with
// whole frames in between (rgb_pause.cpp). The real code runs here against a
// panel that takes a pixel with every clock, a DMA with a small FIFO that gets
// nothing while the flash has the bus, a flash driver that asks and tells as
// ESP-IDF's does, and the real watch over the picture. Without the pause the
// picture slips here as it does on the glass.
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
  'esp_attr.h': '#pragma once\n#define IRAM_ATTR\n#define DRAM_ATTR\n',
  'freertos/FreeRTOS.h': '#pragma once\n#include <cstdint>\n',
  'freertos/task.h': '#pragma once\n#include <cstdint>\nusing TaskHandle_t = void*;\nTaskHandle_t xTaskGetCurrentTaskHandle();\nvoid vTaskDelay(uint32_t ticks);\n',
  'esp_flash_chips/esp_flash_types.h': '#pragma once\n#include "esp_flash.h"\n',
  'esp_flash.h': `#pragma once
#include <cstddef>
#include <cstdint>
using esp_err_t = int;
constexpr int ESP_OK = 0;
struct esp_flash_os_functions_t {
  esp_err_t (*start)(void* arg);
  esp_err_t (*end)(void* arg);
  esp_err_t (*region_protected)(void* arg, size_t start_addr, size_t size);
};
struct esp_flash_t { const esp_flash_os_functions_t* os_func; void* os_func_data; };
extern esp_flash_t* esp_flash_default_chip;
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
#include "esp_flash.h"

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
  uint32_t taken = 0;        // the panel's place in it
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
      if (++sim.taken == kRows * 480) sim.taken = 0;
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
// Every pixel in its place on the glass.
bool in_place() { return (sim.sent + kRows * 480 - static_cast<uint32_t>(sim.fifo)) % (kRows * 480) == sim.taken; }
int64_t esp_timer_get_time() { step(); return static_cast<int64_t>(sim.us); }
void esp_rom_delay_us(uint32_t us) { while (us--) step(); }
bool rgb_panel_dma::sends_to_panel(int channel) { return channel == 3; }
void rgb_panel_dma::forget_dry(int channel) { CHECK(channel == 3); sim.dry = false; }
bool rgb_panel_dma::ran_dry(int channel) { CHECK(channel == 3); return sim.dry; }

void run(uint32_t us) { while (us--) step(); }
void flash(uint32_t us) { sim.flash = true; run(us); sim.flash = false; }
int g_task = 1;
TaskHandle_t xTaskGetCurrentTaskHandle() { return &g_task + g_task; }
void vTaskDelay(uint32_t ticks) { run(ticks * 1000); }

// ESP-IDF's driver: a write and an erase ask first, a read does not; every
// operation starts with the caches off and tells its end.
int g_asked = 0, g_dangerous = 0;
esp_err_t os_start(void*) { return ESP_OK; }
esp_err_t os_end(void*) { return ESP_OK; }
esp_err_t os_protected(void*, size_t start, size_t) { ++g_asked; if (start == 666) { ++g_dangerous; return 5; } return ESP_OK; }
const esp_flash_os_functions_t kOs = {os_start, os_end, os_protected};
esp_flash_t g_chip = {&kOs, nullptr};
esp_flash_t* esp_flash_default_chip = &g_chip;
esp_err_t change(size_t at, size_t size, uint32_t us) {
  const esp_err_t refused = g_chip.os_func->region_protected(g_chip.os_func_data, at, size);
  if (refused) return refused;
  g_chip.os_func->start(g_chip.os_func_data);
  flash(us);
  return g_chip.os_func->end(g_chip.os_func_data);
}
void look_up() {
  g_chip.os_func->start(g_chip.os_func_data);
  run(40);
  g_chip.os_func->end(g_chip.os_func_data);
}
// What a moved tile writes: 8 KB in pieces of 512 bytes, the blocks erased for
// it, and the directory looked through in between.
void save_a_tile() {
  for (int file = 0; file < 3; ++file) {
    for (int i = 0; i < 60; ++i) look_up();
    change(4096, 4096, 45000);
    for (int i = 0; i < 16; ++i) { change(4096 + i * 512, 512, 1100); run(150); }
    look_up();
    run(3000);
  }
}
struct Screen;
int g_darkened = 0;
rgb_pause::Paced g_paced;
using Guard = StorageGuard<Screen>;
constexpr auto kBrief = Guard::Kind::Brief, kPaced = Guard::Kind::Paced, kLong = Guard::Kind::Long;
struct Screen {
  static bool pause() { return rgb_pause::begin(); }
  static bool resume() { uint32_t us = 0; return rgb_pause::end(us); }
  static bool pace() { return rgb_pause::pace_begin(); }
  static bool unpace() { return rgb_pause::pace_end(g_paced); }
  static void darken() { ++g_darkened; sim.dark = true; run(8000); }
  // The stream starts anew, in step.
  static void lighten() {
    sim.clock = 0; sim.sent = kFifo; sim.taken = 0; sim.fifo = kFifo; sim.stuck = false;
    sim.watch.restart(kFrame, kLine * (kLines - kRows), kClocks);
    run(60000);
    sim.dark = false;
  }
};
void fresh(bool direct = true) {
  sim = Sim();
  sim.sent = kFifo;
  LCD_CAM.lcd_clock.lcd_clk_sel = 3;
  g_darkened = 0;
  rgb_pause::g_off = false;
  sim.watch.restart(kFrame, kLine * (kLines - kRows), kClocks);
  rgb_pause::offer({&sim.frames, kFrame / kClocks, 60, direct, nullptr, [](uint32_t us) { sim.watch.stood(us); }});
  run(500000);
  CHECK(in_place() && !sim.watch.slipped());
}

int main() {
  // Without a pause: 5 ms of flash, and the picture is shifted for good.
  fresh();
  run(7000);
  flash(5000);
  run(1000000);
  CHECK(sim.dry && !in_place() && sim.watch.slipped() != 0);

  // Every place of the frame the write may be asked for at.
  for (uint32_t at = 0; at < kFrame / kClocks; at += 1171) {
    fresh();
    run(at);
    Guard guard;
    guard.begin(kBrief);
    CHECK(LCD_CAM.lcd_clock.lcd_clk_sel == 0);
    flash(5000);
    guard.begin(kBrief);   // one within the other: one pause
    flash(1000);
    guard.end();
    CHECK(LCD_CAM.lcd_clock.lcd_clk_sel == 0);
    guard.end();
    CHECK(LCD_CAM.lcd_clock.lcd_clk_sel == 3);
    CHECK(!sim.dry && !g_darkened && !sim.dark_us);
    CHECK(sim.held_row_us == 0);   // between two frames, no row stood brighter
    run(1000000);
    CHECK(in_place() && !sim.watch.slipped());   // nor does the watch take the pause for a slip
  }

  // A long write is hidden as before, also one inside a brief one.
  fresh();
  {
    Guard guard;
    guard.begin(kLong);
    flash(200000);
    guard.end();
    CHECK(g_darkened == 1 && sim.dark_us > 200000 && !sim.dark);
    guard.begin(kBrief);
    flash(3000);
    guard.begin(kLong);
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
    CHECK(in_place() && !sim.watch.slipped());
  }

  // A panel that does not go on afterwards, and one whose DMA ran dry all the
  // same: the stream starts anew at once, and from then on dark as before.
  for (const bool stuck : {true, false}) {
    fresh();
    Guard guard;
    guard.begin(kBrief);
    flash(5000);
    if (stuck) sim.stuck = true; else sim.dry = true;
    guard.end();
    CHECK(g_darkened == 1 && !sim.dark && !sim.stuck);
    run(500000);
    CHECK(in_place() && !sim.watch.slipped());
    guard.begin(kBrief);
    CHECK(g_darkened == 2 && LCD_CAM.lcd_clock.lcd_clk_sel == 3);
    guard.end();
  }
  // Behind bounce buffers the DMA's flag says nothing about the picture.
  fresh(false);
  {
    Guard guard;
    guard.begin(kBrief);
    sim.dry = true;
    guard.end();
    CHECK(!g_darkened);
  }
  // No panel, or one whose frames do not end: dark as before, without waiting
  // forever.
  fresh();
  sim.stuck = true;
  { Guard guard; guard.begin(kBrief); CHECK(g_darkened == 1); guard.end(); }
  rgb_pause::offer({});
  { Guard guard; guard.begin(kBrief); CHECK(g_darkened == 2); guard.end(); }

  // Files. Without the pauses the same writes shift the picture.
  fresh();
  save_a_tile();
  run(1000000);
  CHECK(!in_place());
  for (uint32_t at = 0; at < kFrame / kClocks; at += 2311) {
    fresh();
    run(at);
    Guard guard;
    guard.begin(kPaced);
    const uint32_t frames = sim.frames;
    const uint64_t started = sim.us;
    save_a_tile();
    guard.begin(kBrief);       // settings on the way, one within the other
    change(8192, 32, 900);
    guard.begin(kPaced);
    save_a_tile();
    guard.end();
    guard.end();
    guard.end();
    CHECK(LCD_CAM.lcd_clock.lcd_clk_sel == 3);
    CHECK(!g_darkened && !sim.dark_us && !sim.dry && sim.held_row_us == 0);
    // No pause longer than an erase and the pieces before it, and a whole frame
    // after each: the glass gets its picture often enough.
    CHECK(g_paced.longest_us < 45000 + 8000 + 2500);
    CHECK(sim.frames - frames >= g_paced.pauses);
    CHECK(g_paced.pauses >= 12 && g_paced.pauses <= 26);
    if (at == 0) std::printf("%u pauses, %u us at most, %u ms of %u\n", g_paced.pauses, g_paced.longest_us, g_paced.stood_us / 1000,
                             static_cast<unsigned>((sim.us - started) / 1000));
    run(1000000);
    CHECK(in_place() && !sim.watch.slipped());
  }
  // The clock goes on right after an erase, whatever the panel reckons then.
  fresh();
  {
    Guard guard;
    guard.begin(kPaced);
    change(4096, 4096, 45000);
    CHECK(LCD_CAM.lcd_clock.lcd_clk_sel == 3);
    change(4096, 512, 1100);
    CHECK(LCD_CAM.lcd_clock.lcd_clk_sel == 0);
    run(8000);
    look_up();
    CHECK(LCD_CAM.lcd_clock.lcd_clk_sel == 3);
    guard.end();
    run(500000);
    CHECK(in_place() && !g_darkened);
  }
  // The stored crash dump, sector by sector (crash_log.cpp): the picture stays.
  // Erased at once, as ESP-IDF does it, the clock would stand for all of it.
  fresh();
  {
    Guard guard;
    guard.begin(kPaced);
    for (int sector = 0; sector < 16; ++sector) {
      change(0xFF0000 + sector * 4096, 4096, 45000);
      vTaskDelay(1);
    }
    change(0xFF0000, 16, 300);
    guard.end();
    CHECK(g_paced.pauses == 17 && g_paced.longest_us < 45000 + 2500 && !g_darkened && !sim.held_row_us);
    run(500000);
    CHECK(in_place() && !sim.watch.slipped());
    guard.begin(kPaced);
    change(0xFF0000, 65536, 300000);
    guard.end();
    CHECK(g_paced.longest_us >= 300000);
  }
  // A clock somebody left standing goes again.
  fresh();
  LCD_CAM.lcd_clock.lcd_clk_sel = 0;
  rgb_pause::let_go();
  CHECK(LCD_CAM.lcd_clock.lcd_clk_sel == 3);
  // The driver's own refusal stays, and nobody else's writes are held up.
  fresh();
  {
    Guard guard;
    guard.begin(kPaced);
    const int asked = g_asked;
    CHECK(change(666, 512, 10) == 5 && g_dangerous == 1);
    guard.end();
    CHECK(change(4096, 512, 0) == ESP_OK && g_asked == asked + 2);
    guard.begin(kPaced);
    const uint32_t pauses = g_paced.pauses;
    g_task = 2;
    CHECK(change(4096, 512, 0) == ESP_OK && LCD_CAM.lcd_clock.lcd_clk_sel == 3);
    g_task = 1;
    guard.end();
    CHECK(g_paced.pauses == 0 && pauses == 1);
  }
  // A long write inside, and small files inside a brief one.
  fresh();
  {
    Guard guard;
    guard.begin(kPaced);
    save_a_tile();
    guard.begin(kLong);
    CHECK(sim.dark && LCD_CAM.lcd_clock.lcd_clk_sel == 3);
    flash(300000);
    guard.end();
    CHECK(sim.dark);
    guard.end();
    CHECK(g_darkened == 1 && !sim.dark);
    guard.begin(kBrief);
    flash(2000);
    guard.begin(kPaced);
    save_a_tile();
    guard.end();
    guard.end();
    CHECK(g_darkened == 1);
    run(1000000);
    CHECK(in_place() && !sim.watch.slipped());
  }
  // A panel that does not go on in the middle of it: the stream starts anew at
  // the end, and from then on dark as before.
  fresh();
  {
    Guard guard;
    guard.begin(kPaced);
    change(4096, 4096, 45000);
    sim.stuck = true;
    save_a_tile();
    guard.end();
    CHECK(g_darkened == 1 && !sim.stuck && !sim.dark);
    run(500000);
    CHECK(in_place() && !sim.watch.slipped());
    guard.begin(kPaced);
    CHECK(g_darkened == 2);
    guard.end();
  }
  std::printf("OK\n");
}
`;
const ran = compileAndRun({label: "The panel's pause", harness, files, sources: ['src/devices/common/rgb_pause.cpp']});
if (ran !== null) assert.match(ran, /^OK$/m);

// Settings are the brief writes and whatever a changed tile or layout, a
// screensaver, a message or an input writes the small files, on every S3 board.
// Large files stay hidden: the icon file, an upload, an update.
const batch = read('src/core/config/batched_nvs_write.h');
assert.equal([...batch.matchAll(/inline constexpr Device::StorageWrite kNeedsDisplayGuard = Device::StorageWrite::Brief;/g)].length, 2);
const device = read('src/devices/device.h');
assert.match(device, /explicit ScopedStorageWrite\(bool active = true\)/);
assert.match(device, /explicit ScopedStorageWrite\(StorageWrite kind, bool active = true\)/);
const dispatch = read('src/devices/device.cpp');
assert.match(dispatch, /void storageWriteBegin\(StorageWrite kind\) \{\s*#if S3_STORAGE_GUARD\s*g_storage_guard\.begin\(kind == StorageWrite::Brief\s*\? S3StorageGuard::Kind::Brief\s*: kind == StorageWrite::SmallFiles \? S3StorageGuard::Kind::Paced\s*: S3StorageGuard::Kind::Long\);/);
for (const [file, count] of [
  ['src/devices/common/rgb_sliding_display.h', 1],
  ['src/devices/waveshare_s3_touch_lcd_7/device_waveshare_s3_touch_lcd_7.cpp', 1],
  ['src/devices/waveshare_s3_touch_lcd_7b/device_waveshare_s3_touch_lcd_7b.cpp', 1],
  ['src/devices/waveshare_s3_touch_lcd_5b/device_waveshare_s3_touch_lcd_5b.cpp', 1],
  ['src/devices/btt_panda_touch/device_btt_panda_touch.cpp', 1]]) {
  assert.equal([...read(file).matchAll(/rgb_pause::offer\(/g)].length, count, file);
}
for (const [file, small] of [['src/tiles/config/tile_config.cpp', 2], ['src/tiles/config/tile_layouts.cpp', 1],
  ['src/ui/status/message_settings.cpp', 1], ['src/ui/screensaver/screensaver_config.cpp', 4], ['src/io/hardware_io.cpp', 2],
  ['src/web/server/handlers/web_admin_handlers.cpp', 1], ['src/web/server/handlers/web_admin_files.cpp', 1],
  ['src/core/diagnostics/crash_log.cpp', 2], ['src/tiles/icons/mdi_icon_store.cpp', 0], ['HomeTiles.ino', 0]]) {
  assert.equal([...read(file).matchAll(/Device::StorageWrite::SmallFiles/g)].length, small, file);
}
// A slip found right after a pause ends the pauses.
assert.match(read('src/devices/common/rgb_sliding_display.h'), /if \(rgb_pause::just_ended\(\)\) \{\s*rgb_pause::give_up\(\);/);
console.log(`Settings and tiles are written while the pixel clock stands still, the picture stays${ran === null ? '' : `: ${ran.split('\n')[0]}`}: PASS`);
