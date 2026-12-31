// The ESP32-S3 has no engine that brings a drawn band into the framebuffer: the
// UI's core copied each one itself and could not draw meanwhile, 33 of the
// 66 ms of a full frame (S3 b71 FrameProbe). rgb_band_copy.cpp gives the band
// to a task on core 0 while the next one is drawn into the other half of the
// draw memory. Real threads run its own code here, with a second core that is
// sometimes late: no band is lost, written twice or drawn over while it is
// still read, and a band the task has not begun is copied by the UI's core.
// How often each comes first is up to the computer's scheduler (a busy GitHub
// runner gave the task 66 of 9200), so three bands of every frame wait for the
// task and three find it held up.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n?/g, '\n');
const freertos = String.raw`
#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <mutex>
#include <thread>
struct Bell {
  std::mutex lock;
  std::condition_variable rung;
  int count = 0;
  void ring() { std::lock_guard<std::mutex> hold(lock); count = 1; rung.notify_one(); }
  void wait() { std::unique_lock<std::mutex> hold(lock); rung.wait(hold, [this] { return count > 0; }); count = 0; }
};
using TaskHandle_t = Bell*;
using SemaphoreHandle_t = Bell*;
using UBaseType_t = unsigned;
using BaseType_t = int;
constexpr int pdTRUE = 1, pdPASS = 1;
constexpr uint32_t portMAX_DELAY = 0xFFFFFFFFu;
constexpr uint32_t MALLOC_CAP_SPIRAM = 1, MALLOC_CAP_8BIT = 2;
// Where the task waits before it looks for a band: held, it goes no further.
struct Gate {
  std::mutex lock;
  std::condition_variable moved;
  bool held = false, before = false;
  void arrive() { std::lock_guard<std::mutex> hold(lock); before = true; moved.notify_all(); }
  void pass() { std::unique_lock<std::mutex> hold(lock); moved.wait(hold, [this] { return !held; }); before = false; }
  // Back only when the task stands in front of it, not on its way to a band.
  void close() { std::unique_lock<std::mutex> hold(lock); held = true; moved.wait(hold, [this] { return before; }); }
  void open() { std::lock_guard<std::mutex> hold(lock); held = false; moved.notify_all(); }
};
// A sleep lasts at least a tick of the computer's timer, up to 15 ms.
inline void pass_time(uint32_t us) {
  const auto until = std::chrono::steady_clock::now() + std::chrono::microseconds(us);
  while (us && std::chrono::steady_clock::now() < until) std::this_thread::yield();
}
extern Bell g_task_bell;
extern Gate g_gate;
extern std::atomic<uint32_t> g_late_us;
extern int g_core;
inline uint32_t ulTaskNotifyTake(int, uint32_t) {
  g_gate.arrive();
  g_task_bell.wait();
  pass_time(g_late_us);
  g_gate.pass();
  return 1;
}
inline void xTaskNotifyGive(TaskHandle_t task) { task->ring(); }
inline SemaphoreHandle_t xSemaphoreCreateBinary() { return new Bell; }
inline void xSemaphoreGive(SemaphoreHandle_t s) { s->ring(); }
inline int xSemaphoreTake(SemaphoreHandle_t s, uint32_t) { s->wait(); return pdTRUE; }
inline int xTaskCreatePinnedToCoreWithCaps(void (*run)(void*), const char*, uint32_t, void* with, unsigned, TaskHandle_t* out, int core, uint32_t) {
  *out = &g_task_bell;
  g_core = core;
  std::thread(run, with).detach();
  return pdPASS;
}
struct Log { void println(const char* line) { std::puts(line); } template <class... T> void printf(const char*, T...) {} };
inline Log Serial;
inline uint32_t micros() { return 0; }
inline uint32_t millis() { return 0; }
`;
const out = compileAndRun({
  label: 'S3 band copy',
  files: {
    'freertos/FreeRTOS.h': '#pragma once\n#include "fake_rtos.h"\n',
    'freertos/idf_additions.h': '#pragma once\n', 'freertos/semphr.h': '#pragma once\n', 'freertos/task.h': '#pragma once\n',
    'esp_heap_caps.h': '#pragma once\n', 'Arduino.h': '#pragma once\n#include "fake_rtos.h"\n', 'fake_rtos.h': freertos,
    'lvgl.h': '#pragma once\n', 'sdkconfig.h': '#pragma once\n#define CONFIG_IDF_TARGET_ESP32S3 1\n',
  },
  harness: String.raw`
#include <cstdlib>
#include <cstring>
#include "fake_rtos.h"
Bell g_task_bell;
std::atomic<uint32_t> g_late_us{0};
Gate g_gate;
int g_core = -1;
constexpr int kW = 64, kRows = 8, kBands = 24;
uint16_t g_screen[kW * kRows * kBands];
std::atomic<const uint16_t*> g_reading{nullptr};
std::atomic<int> g_copies{0}, g_by_task{0}, g_together{0};
std::thread::id g_ui;
std::atomic<uint32_t> g_slow_us{0};
#include "${'src/devices/common/rgb_band_copy.cpp'}"
void BoardHAL::displayPushPixels(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  if (g_reading.exchange(data)) ++g_together;
  pass_time(g_slow_us);
  for (int32_t row = 0; row < h; ++row) std::memcpy(g_screen + (y + row) * kW + x, data + row * w, static_cast<size_t>(w) * 2);
  ++g_copies;
  if (std::this_thread::get_id() != g_ui) ++g_by_task;
  g_reading = nullptr;
}
int main() {
  using namespace display_flush_gate;
  g_ui = std::this_thread::get_id();
  rgb_band_copy::offer();
  if (g_core != 0 || !g_backend.begin) return 1;
  g_dispatch_gated = true;
  static uint16_t bands[2][kW * kRows];
  bool held = false;
  int by_task_before = 0;
  int handed = 0, frames = 0, waited_for = 0, held_up = 0;
  for (; frames < 400; ++frames) {
    g_late_us = frames % 4 == 1 ? 300 : frames % 4 == 3 ? 40 : 0;
    g_slow_us = frames % 3 == 0 ? 50 : 0;
    for (int b = 0; b < kBands; ++b) {
      uint16_t* const band = bands[b & 1];
      // LVGL asks before the first pixel in the frames it draws its own way.
      if (frames % 5 == 4) while (!ready()) std::this_thread::yield();
      if (g_reading.load() == band) { std::printf("drawn over band %d of frame %d\n", b, frames); return 2; }
      for (int i = 0; i < kW * kRows; ++i) band[i] = static_cast<uint16_t>(frames * 31 + b * 977 + i);
      settle();  // the flush: the band before is through
      if (held) {
        if (g_by_task != by_task_before) { std::printf("a held task copied band %d of frame %d\n", b - 1, frames); return 7; }
        ++held_up;
        held = false;
        g_gate.open();
      }
      const bool last = b == kBands - 1;
      const int by_task = g_by_task;
      if (b % 8 == 5) { g_gate.close(); by_task_before = g_by_task; held = true; }
      if (!last && display_flush_gate::begin(0, b * kRows, kW, kRows, band)) ++handed;
      else BoardHAL::displayPushPixels(0, b * kRows, kW, kRows, band);
      if (b % 8 == 2) {
        const auto started = std::chrono::steady_clock::now();
        while (g_by_task == by_task) {
          if (std::chrono::steady_clock::now() - started > std::chrono::seconds(20)) { std::printf("the task never took band %d of frame %d\n", b, frames); return 8; }
          std::this_thread::yield();
        }
        ++waited_for;
      }
    }
    if (g_pending) return 3;
    for (int b = 0; b < kBands; ++b) for (int i = 0; i < kW * kRows; ++i)
      if (g_screen[b * kRows * kW + i] != static_cast<uint16_t>(frames * 31 + b * 977 + i)) { std::printf("frame %d band %d pixel %d\n", frames, b, i); return 4; }
  }
  if (g_together || g_copies != frames * kBands) { std::printf("copies %d, together %d\n", g_copies.load(), g_together.load()); return 5; }
  // A paced frame's write waits for the panel's read-out: the loop's own.
  frame_pace::g_active = true;
  if (display_flush_gate::begin(0, 0, kW, kRows, bands[0])) return 6;
  frame_pace::g_active = false;
  std::printf("%d %d %d %d %d\n", handed, g_by_task.load(), g_copies.load(), waited_for, held_up);
  std::fflush(stdout);
  std::_Exit(0);
}
`,
});
if (out === null) process.exit(0);
const [handed, byTask, copies, waitedFor, heldUp] = out.trim().split('\n').pop().split(' ').map(Number);
assert.equal(copies, 400 * 24);
assert.equal(handed, 400 * 23, 'every band but a frame\'s last goes to the second core');
assert.equal(waitedFor, 400 * 3);
assert.equal(heldUp, 400 * 3);
assert.ok(byTask >= waitedFor && byTask <= handed - heldUp, `both cores copy: ${byTask} of ${handed} by the task`);

// Registered before the gate is put in front of LVGL's draw unit.
const display = read('src/core/display/display_manager.cpp');
assert.match(display, /#if defined\(CONFIG_IDF_TARGET_ESP32S3\)\n\s*rgb_band_copy::offer\(\);[^\n]*\n#endif\n\s*display_flush_gate::install_dispatch\(\);/);
console.log(`S3 band copy: ${byTask} of ${handed} bands copied by the second core, the rest by the UI's when it was late`);
