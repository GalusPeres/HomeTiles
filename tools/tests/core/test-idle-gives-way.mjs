// The tasks beside the idle task on the S3's second core while it shows a video
// (src/core/tasks/idle_gives_way.cpp). One simulated core, scheduled as ESP-IDF's
// FreeRTOS does it (vTaskSwitchContext of arduino-esp32 4.0): the first ready
// task of the highest priority, then to the end of its list; a new choice with
// every tick, interrupt, yield and wait. The idle task's loop is ESP-IDF's: its
// hooks, then sleep until the next interrupt if all of them allow it. The hook
// and rest() are the real file. The times are the S3's: the decoder's from the
// run time counters of b62's core dump, the rest set so that the three builds
// before come out as the panel showed them (user logs 2026-12-25).
//
// Four arrangements: until b61 the tasks shared with an idle task that slept
// through its turns (9.6 pictures a second); b62 put them above it (14.3, then
// the watchdog restarted the panel); in b63 they shared with an idle task that
// yields (11, its many short turns cost the rest). Now they stand above it and
// rest together.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n/g, '\n');
const files = {
  'Arduino.h': `#pragma once
struct SerialShim { template <typename... A> void printf(const char*, A...) {} };
inline SerialShim Serial;
`,
  'esp_cpu.h': '#pragma once\n#include <cstdint>\nuint32_t esp_cpu_get_cycle_count();\n',
  'esp_rom_sys.h': '#pragma once\n#include <cstdint>\ninline uint32_t esp_rom_get_cpu_ticks_per_us() { return 240; }\n',
  'esp_freertos_hooks.h': `#pragma once
#define ESP_OK 0
using UBaseType_t = unsigned;
int esp_register_freertos_idle_hook_for_cpu(bool (*hook)(), UBaseType_t core);
`,
  'freertos/FreeRTOS.h': '#pragma once\n#include <cstdint>\ninline int xPortGetCoreID() { return 0; }\n',
  'freertos/task.h': '#pragma once\n#include <cstdint>\nvoid taskYIELD();\nvoid vTaskDelay(uint32_t ticks);\n',
};
const harness = String.raw`
#include <algorithm>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <list>
#include <memory>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>
#include "src/core/tasks/idle_gives_way.h"
#include "esp_cpu.h"
#include "esp_freertos_hooks.h"
#include "freertos/task.h"

// Time in microseconds. Only one task's thread runs at any moment.
struct Stop {};
struct Task {
  int priority = 0;
  std::function<void()> body;
  uint64_t wake_tick = 0;
  bool waiting = false;     // for a tick
  uint64_t used = 0;
  std::thread thread;
};
struct Core {
  std::mutex lock;
  std::condition_variable turn;
  Task* current = nullptr;
  std::vector<std::unique_ptr<Task>> tasks;
  std::list<Task*> ready[3];
  uint64_t now = 0, next_tick = 1000, next_wifi = 1700, end = 0;
  bool over = false;
  std::mt19937 random{62};
  uint64_t data_at = 0;     // the next picture's bytes arrive
  Task* data_for = nullptr;
};
Core* g = nullptr;
bool (*g_hook)() = nullptr;
int esp_register_freertos_idle_hook_for_cpu(bool (*hook)(), UBaseType_t core) {
  if (core != 0) std::abort();
  g_hook = hook;
  return ESP_OK;
}
uint32_t esp_cpu_get_cycle_count() { return g ? static_cast<uint32_t>(g->now * 240) : 0; }

void makeReady(Task* task) { g->ready[task->priority].push_back(task); }
Task* choose() {
  for (int priority = 2; priority >= 0; --priority) {
    auto& list = g->ready[priority];
    if (list.empty()) continue;
    Task* task = list.front();
    list.pop_front();
    list.push_back(task);
    return task;
  }
  std::abort();
}
void reschedule(Task* self) {
  std::unique_lock<std::mutex> hold(g->lock);
  if (g->now >= g->end) g->over = true;
  if (g->over) { g->turn.notify_all(); throw Stop{}; }
  g->current = choose();
  if (g->current == self) return;
  g->turn.notify_all();
  g->turn.wait(hold, [&] { return g->over || g->current == self; });
  if (g->over) throw Stop{};
}
Task* self() { return g->current; }
// The tick, Wi-Fi's own work above all of this, and what either wakes.
uint64_t nextEvent() { return std::min(g->next_tick, g->next_wifi); }
void event() {
  if (g->next_tick <= g->next_wifi) {
    g->now = g->next_tick;
    g->next_tick += 1000;
    const uint64_t tick = g->now / 1000;
    for (auto& task : g->tasks)
      if (task->waiting && task->wake_tick <= tick) { task->waiting = false; makeReady(task.get()); }
  } else {
    g->now = g->next_wifi + 180 + g->random() % 360;
    g->next_wifi = g->now + 300 + g->random() % 900;
    while (g->next_tick <= g->now) g->next_tick += 1000;
    if (g->data_for && g->data_at <= g->now) { makeReady(g->data_for); g->data_for = nullptr; }
  }
}
void work(uint64_t us) {
  Task* me = self();
  while (us > 0) {
    const uint64_t until = nextEvent();
    const uint64_t step = until > g->now ? std::min(us, until - g->now) : 0;
    g->now += step;
    me->used += step;
    us -= step;
    if (g->now >= until) { event(); reschedule(me); }
  }
}
void takeOff(Task* me) { g->ready[me->priority].remove(me); }
void delay(uint64_t ticks) {
  Task* me = self();
  takeOff(me);
  me->waiting = true;
  me->wake_tick = g->now / 1000 + ticks;
  reschedule(me);
}
void vTaskDelay(uint32_t ticks) { delay(ticks); }
void waitForData(uint64_t us) {
  Task* me = self();
  takeOff(me);
  g->data_at = g->now + us;
  g->data_for = me;
  reschedule(me);
}
void taskYIELD() { Task* me = self(); g->now += 3; reschedule(me); }
struct Semaphore {
  bool given = false;
  Task* waits = nullptr;
  void give() { if (waits) { makeReady(waits); waits = nullptr; } else given = true; }
  void take() {
    if (given) { given = false; return; }
    Task* me = self();
    takeOff(me);
    waits = me;
    reschedule(me);
  }
};

struct Result { uint32_t pictures = 0; uint64_t longest_ms = 0; double idle = 0; };
Result run(int priority, bool gives_way, bool rests, uint32_t worker_us, uint32_t seconds) {
  Core core;
  g = &core;
  core.end = seconds * 1000000ULL;
  Result result;
  uint64_t fed = 0, longest = 0;
  bool first = true;
  Semaphore free_, picture;
  free_.given = true;
  auto rest = [&] { if (rests) idle_gives_way::rest(); };
  auto add = [&](int at, std::function<void()> body) {
    core.tasks.push_back(std::make_unique<Task>());
    core.tasks.back()->priority = at;
    core.tasks.back()->body = std::move(body);
    makeReady(core.tasks.back().get());
    return core.tasks.back().get();
  };
  Task* idle = add(0, [&] {
    for (;;) {
      work(80);
      longest = std::max(longest, g->now - fed);   // the watchdog's own hook
      fed = g->now;
      const bool sleep = gives_way ? g_hook() : true;
      if (first && gives_way) { first = false; idle_gives_way::takeLongestAwayMs(); }  // the run before
      if (!sleep) continue;
      Task* me = self();
      g->now = std::max(g->now, nextEvent());
      event();
      reschedule(me);
    }
  });
  add(priority, [&] {   // cameraDecode (picture_beside.h)
    for (;;) { picture.take(); work(31700 + core.random() % 3000); ++result.pictures; free_.give(); delay(1); rest(); }
  });
  add(priority, [&] {   // cameraJpeg: hand over, a tick, receive, acknowledge
    for (;;) {
      free_.take(); work(1200); picture.give(); work(600); delay(1); rest();
      work(600);
      for (int piece = 0; piece < 4; ++piece) { waitForData(1500 + core.random() % 2500); work(1000); }
    }
  });
  add(priority, [&] { for (;;) { rest(); work(worker_us / 2 + core.random() % worker_us); delay(2); } });  // mqttWorker
  for (auto& task : core.tasks) {
    Task* me = task.get();
    me->thread = std::thread([&core, me] {
      { std::unique_lock<std::mutex> hold(core.lock); core.turn.wait(hold, [&] { return core.over || core.current == me; }); if (core.over) return; }
      try { me->body(); } catch (const Stop&) {}
    });
  }
  { std::lock_guard<std::mutex> hold(core.lock); core.current = choose(); core.turn.notify_all(); }
  for (auto& task : core.tasks) task->thread.join();
  longest = std::max(longest, core.now - fed);
  result.longest_ms = longest / 1000;
  result.idle = static_cast<double>(idle->used) / core.end;
  g = nullptr;
  return result;
}

int main() {
  idle_gives_way::begin(0);
  if (!g_hook) return 1;
  auto show = [](const Result& result) {
    std::printf("%.1f %llu ", result.pictures / 60.0, static_cast<unsigned long long>(result.longest_ms));
  };
  for (const uint32_t worker_us : {450u, 700u}) {
    show(run(0, false, false, worker_us, 60));
    show(run(1, false, false, worker_us, 60));
    show(run(0, true, false, worker_us, 60));
    idle_gives_way::takeLongestAwayMs();
    show(run(1, true, true, worker_us, 60));
    std::printf("%u ", idle_gives_way::takeLongestAwayMs());
    // The worker asks its socket ten times a second instead of in every pass.
    show(run(1, true, true, 100, 60));
    // A worker with its hands full, as after a reconnect.
    show(run(1, true, true, 6000, 60));
    std::printf("\n");
  }
}
`;
const ran = compileAndRun({label: "The idle task's turns", harness, files, sources: ['src/core/tasks/idle_gives_way.cpp']});
if (ran !== null) {
  const runs = ran.trim().split('\n').map(line => line.split(' ').map(Number));
  assert.equal(runs.length, 2);
  for (const [b61, , b62, b62Gap, b63, , fps, gap, logged, lean, leanGap, , fullGap] of runs) {
    const what = `b61 ${b61}, b62 ${b62} (${b62Gap} ms), b63 ${b63}, now ${fps} (${gap} ms), lean worker ${lean} (${leanGap} ms), full hands ${fullGap} ms`;
    // The model is worth something: it shows what the panel showed.
    assert.ok(b61 > 7 && b61 < 10.5, what);
    assert.ok(b62 > 12.5 && b62 < 15.5 && b62Gap > 1000, what);
    assert.ok(b63 > 10 && b63 < 12.5 && b63 < b62, what);
    // Now: b62's rate, and the idle task is never out for long (the watchdog
    // waits 5 s), whatever the worker has to do.
    assert.ok(fps > 0.97 * b62, what);
    assert.ok(lean > 1.08 * fps, what);
    assert.ok(Math.max(gap, leanGap, fullGap) < 500, what);
    assert.ok(Math.abs(logged - gap) <= 1, `the log names it: ${logged} ms, ${what}`);
  }
}

// The hook stands before the tasks it is for, on their core, and every task
// above the idle task on that core rests in its loop.
const manager = read('src/network/network_manager.cpp');
assert.match(manager, /void HomeTilesNetworkManager::beginMqttWorker\(\) \{\n[^\n]*\n  idle_gives_way::begin\(ARDUINO_RUNNING_CORE == 0 \? 1 : 0\);/);
const sketch = read('HomeTiles.ino');
assert.ok(sketch.indexOf('networkManager.beginMqttWorker();') < sketch.indexOf('xTaskCreatePinnedToCoreWithCaps(mqtt_worker_task'));
assert.match(sketch, /mqtt_worker_task, "mqttWorker", 12288,\s*nullptr, tskIDLE_PRIORITY \+ 1,/);
assert.match(manager, /void HomeTilesNetworkManager::serviceMqttWorker\(\) \{\n  idle_gives_way::rest\(\);/);
const stream = read('src/video/camera_stream.cpp');
assert.match(stream, /constexpr UBaseType_t kCameraTaskPriority = tskIDLE_PRIORITY \+ 1;/);
assert.match(stream, /vTaskDelay\(1\);\n    idle_gives_way::rest\(\);\n/, 'the camera task, every picture');
assert.match(read('src/video/picture_beside.h'), /vTaskDelay\(1\);\n      idle_gives_way::rest\(\);\n/, 'the decoder, every picture');
const pictures = read('src/network/bridge/picture_decoder.cpp');
assert.match(pictures, /"pictures", kStackBytes, nullptr, tskIDLE_PRIORITY \+ 1, &g_task,/);
assert.match(pictures, /g_stage\.store\(Stage::Done, std::memory_order_release\);\n    idle_gives_way::rest\(\);/);
// The built-in camera's stay beside the idle task, which yields to them.
assert.match(read('src/video/local_camera/local_camera.cpp'), /constexpr UBaseType_t kWorkerPriority = tskIDLE_PRIORITY;/);
assert.match(read('src/video/local_camera/local_camera_upload.cpp'), /constexpr UBaseType_t kSenderPriority = tskIDLE_PRIORITY;/);
console.log(`The idle task's turns${ran === null ? '' : `:\n${ran.trimEnd()}`}\nPASS`);
