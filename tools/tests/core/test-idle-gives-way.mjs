// The tasks beside the idle task on the S3's second core while it shows a video
// (src/core/tasks/idle_gives_way.cpp). One simulated core, scheduled as ESP-IDF's
// FreeRTOS does it (vTaskSwitchContext of arduino-esp32 4.0): the first ready
// task of the highest priority, then to the end of its list; a new choice with
// every tick, interrupt, yield and wait. The idle task's loop is ESP-IDF's: its
// hooks, then sleep until the next interrupt if all of them allow it. The hook
// is the real file. The times are the S3's (user logs 2026-12-25).
//
// Three arrangements: until b61 the tasks shared with an idle task that slept
// through its turns (half the core gone); b62 put them above it (the watchdog
// restarted the panel, core dump 2026-12-25); now the idle task gives way.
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
  'freertos/FreeRTOS.h': '#pragma once\n',
  'freertos/task.h': '#pragma once\nvoid taskYIELD();\n',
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
    g->now = g->next_wifi + 40 + g->random() % 80;
    g->next_wifi = g->now + 800 + g->random() % 2500;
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
Result run(int priority, bool gives_way, uint32_t worker_us, uint32_t seconds) {
  Core core;
  g = &core;
  core.end = seconds * 1000000ULL;
  Result result;
  uint64_t fed = 0, longest = 0;
  bool first = true;
  Semaphore free_, picture;
  free_.given = true;
  auto add = [&](int at, std::function<void()> body) {
    core.tasks.push_back(std::make_unique<Task>());
    core.tasks.back()->priority = at;
    core.tasks.back()->body = std::move(body);
    makeReady(core.tasks.back().get());
    return core.tasks.back().get();
  };
  Task* idle = add(0, [&] {
    for (;;) {
      work(4);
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
    for (;;) { picture.take(); work(38000 + core.random() % 6000); ++result.pictures; free_.give(); delay(1); }
  });
  add(priority, [&] {   // cameraJpeg: hand over, a tick, receive, acknowledge
    for (;;) {
      free_.take(); work(500); picture.give(); work(150); delay(1);
      work(100); waitForData(5000 + core.random() % 4000); work(500); work(250);
    }
  });
  add(priority, [&] { for (;;) { work(worker_us / 2 + core.random() % worker_us); delay(2); } });  // mqttWorker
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
  for (const uint32_t worker_us : {300u, 700u, 1500u}) {
    const Result old_way = run(0, false, worker_us, 60);
    const Result above = run(1, false, worker_us, 60);
    const Result now_way = run(0, true, worker_us, 60);
    std::printf("%u %.1f %llu %.1f %llu %.1f %llu %u\n", worker_us, old_way.pictures / 60.0,
                static_cast<unsigned long long>(old_way.longest_ms), above.pictures / 60.0,
                static_cast<unsigned long long>(above.longest_ms), now_way.pictures / 60.0,
                static_cast<unsigned long long>(now_way.longest_ms), idle_gives_way::takeLongestAwayMs());
  }
}
`;
const ran = compileAndRun({label: 'The idle task gives way', harness, files, sources: ['src/core/tasks/idle_gives_way.cpp']});
if (ran !== null) {
  const runs = ran.trim().split('\n').map(line => line.split(' ').map(Number));
  assert.equal(runs.length, 3);
  for (const [worker, oldFps, oldGap, aboveFps, aboveGap, fps, gap, logged] of runs) {
    const what = `worker ${worker} us: ${oldFps} (${oldGap} ms), ${aboveFps} (${aboveGap} ms), ${fps} (${gap} ms)`;
    // The model is worth something: it shows what the panel showed, about 10
    // pictures a second in b61, and an idle task shut out for seconds in b62.
    assert.ok(oldFps > 7 && oldFps < 12, what);
    assert.ok(aboveGap > 1000, what);
    // Now: as fast as b62, and the idle task comes round within a few ticks.
    assert.ok(fps > 1.6 * oldFps && fps > 0.95 * aboveFps, what);
    assert.ok(gap <= 10, what);
    assert.ok(Math.abs(logged - gap) <= 1, `the log names it: ${logged} ms, ${what}`);
  }
}

// The hook stands before the tasks it is for, on their core, and no task of
// theirs stands above the idle task again.
const manager = read('src/network/network_manager.cpp');
assert.match(manager, /void HomeTilesNetworkManager::beginMqttWorker\(\) \{\n[^\n]*\n  idle_gives_way::begin\(ARDUINO_RUNNING_CORE == 0 \? 1 : 0\);/);
const sketch = read('HomeTiles.ino');
assert.ok(sketch.indexOf('networkManager.beginMqttWorker();') < sketch.indexOf('xTaskCreatePinnedToCoreWithCaps(mqtt_worker_task'));
assert.match(sketch, /mqtt_worker_task, "mqttWorker", 12288,\s*nullptr, tskIDLE_PRIORITY,/);
assert.match(read('src/video/camera_stream.cpp'), /constexpr UBaseType_t kCameraTaskPriority = tskIDLE_PRIORITY;/);
assert.match(read('src/network/bridge/picture_decoder.cpp'), /"pictures", kStackBytes, nullptr, tskIDLE_PRIORITY, &g_task,/);
assert.match(read('src/video/local_camera/local_camera.cpp'), /constexpr UBaseType_t kWorkerPriority = tskIDLE_PRIORITY;/);
assert.match(read('src/video/local_camera/local_camera_upload.cpp'), /constexpr UBaseType_t kSenderPriority = tskIDLE_PRIORITY;/);
console.log(`The idle task gives way${ran === null ? '' : `:\n${ran.trimEnd()}`}\nPASS`);
