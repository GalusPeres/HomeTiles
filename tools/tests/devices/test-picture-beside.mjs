// The S3 decodes a camera picture beside the receiving of the next one
// (src/video/picture_beside.h, b62): until b61 one task did both in turn, and
// 14 of 104 ms a picture were spent waiting for bytes. The real header runs
// here with threads and a heap that spoils what is freed. Every picture handed
// over is decoded once, in order and unchanged, though the receiver writes over
// its buffer at once; the next one really comes in while the one before is
// being decoded; a failure, a stop, no memory and no task all end well.
//
// And the tasks of the second core stand one above the idle task, together:
// beside it they got every other millisecond at best (idle never yields in
// arduino-esp32 4.0). So nothing there may wait without sleeping, or the idle
// task misses the watchdog and the panel restarts.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n/g, '\n');
const files = {
  'src/video/picture_beside.h': read('src/video/picture_beside.h'),
  'esp_heap_caps.h': `#pragma once
#include <cstddef>
#include <cstdint>
constexpr uint32_t MALLOC_CAP_SPIRAM = 2, MALLOC_CAP_8BIT = 4;
void* heap_caps_aligned_alloc(size_t alignment, size_t bytes, uint32_t caps);
void heap_caps_free(void* memory);
`,
  'freertos/FreeRTOS.h': `#pragma once
#include <cstdint>
using BaseType_t = int;
using UBaseType_t = unsigned;
using TickType_t = uint32_t;
constexpr uint32_t portMAX_DELAY = 0xFFFFFFFFu;
constexpr int pdTRUE = 1, pdFALSE = 0, pdPASS = 1;
constexpr uint32_t pdMS_TO_TICKS(uint32_t ms) { return ms; }
`,
  'freertos/semphr.h': `#pragma once
#include "freertos/FreeRTOS.h"
#include <condition_variable>
#include <mutex>
struct StaticSemaphore_t { std::mutex lock; std::condition_variable changed; bool given = false; };
using SemaphoreHandle_t = StaticSemaphore_t*;
SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t* memory);
int xSemaphoreTake(SemaphoreHandle_t, uint32_t ticks);
int xSemaphoreGive(SemaphoreHandle_t);
`,
  'freertos/task.h': `#pragma once
#include "freertos/FreeRTOS.h"
struct ShimTask;
using TaskHandle_t = ShimTask*;
void xTaskNotifyGive(TaskHandle_t);
uint32_t ulTaskNotifyTake(int, uint32_t);
void vTaskDelay(uint32_t ticks);
`,
  'freertos/idf_additions.h': `#pragma once
#include "freertos/task.h"
int xTaskCreatePinnedToCoreWithCaps(void (*run)(void*), const char*, uint32_t, void*, unsigned, TaskHandle_t* out, int, uint32_t);
void vTaskDeleteWithCaps(TaskHandle_t);
`,
};
const harness = String.raw`
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <thread>
#include <vector>
#include "src/video/picture_beside.h"

#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::fflush(stdout); std::_Exit(1); } } while (0)

// Heap: what is freed is spoiled first, and everything is counted.
std::mutex g_heap_lock;
std::map<void*, size_t> g_heap;
std::atomic<bool> g_no_memory{false};
void* heap_caps_aligned_alloc(size_t, size_t bytes, uint32_t) {
  if (g_no_memory) return nullptr;
  void* memory = std::malloc(bytes);
  std::lock_guard<std::mutex> hold(g_heap_lock);
  g_heap[memory] = bytes;
  return memory;
}
void heap_caps_free(void* memory) {
  if (!memory) return;
  std::lock_guard<std::mutex> hold(g_heap_lock);
  auto found = g_heap.find(memory);
  CHECK(found != g_heap.end());
  std::memset(memory, 0xDD, found->second);
  g_heap.erase(found);
  std::free(memory);
}

SemaphoreHandle_t xSemaphoreCreateBinaryStatic(StaticSemaphore_t* memory) { return memory; }
int xSemaphoreTake(SemaphoreHandle_t s, uint32_t ticks) {
  std::unique_lock<std::mutex> hold(s->lock);
  if (ticks == portMAX_DELAY) s->changed.wait(hold, [&] { return s->given; });
  else if (!s->changed.wait_for(hold, std::chrono::milliseconds(ticks), [&] { return s->given; })) return pdFALSE;
  s->given = false;
  return pdTRUE;
}
int xSemaphoreGive(SemaphoreHandle_t s) {
  std::lock_guard<std::mutex> hold(s->lock);
  s->given = true;
  s->changed.notify_all();
  return pdTRUE;
}

struct ShimTask {
  std::mutex lock;
  std::condition_variable changed;
  uint32_t notes = 0;
  unsigned priority = 0;
  uint32_t pauses = 0;
  bool deleted = false;
  std::thread thread;
};
thread_local ShimTask* t_task = nullptr;
std::vector<std::unique_ptr<ShimTask>> g_tasks;
bool g_no_task = false;
void xTaskNotifyGive(TaskHandle_t task) {
  std::lock_guard<std::mutex> hold(task->lock);
  ++task->notes;
  task->changed.notify_all();
}
uint32_t ulTaskNotifyTake(int, uint32_t) {
  std::unique_lock<std::mutex> hold(t_task->lock);
  t_task->changed.wait(hold, [] { return t_task->notes > 0; });
  const uint32_t notes = t_task->notes;
  t_task->notes = 0;
  return notes;
}
void vTaskDelay(uint32_t ticks) {
  CHECK(ticks >= 1);
  if (t_task) ++t_task->pauses;
  std::this_thread::yield();
}
int xTaskCreatePinnedToCoreWithCaps(void (*run)(void*), const char*, uint32_t, void* self, unsigned priority,
                                    TaskHandle_t* out, int, uint32_t) {
  if (g_no_task) return 0;
  g_tasks.push_back(std::make_unique<ShimTask>());
  ShimTask* task = g_tasks.back().get();
  task->priority = priority;
  *out = task;
  task->thread = std::thread([=] { t_task = task; run(self); });
  return pdPASS;
}
void vTaskDeleteWithCaps(TaskHandle_t task) { CHECK(!task); t_task->deleted = true; }

// The decoder: what it saw, and never two at a time.
std::atomic<int> g_decoding{0};
std::atomic<uint32_t> g_decoded{0};
std::atomic<uint32_t> g_expected{0};
std::atomic<uint32_t> g_fail_at{0};
std::atomic<bool> g_hold{false};
std::atomic<bool> g_holding{false};
std::atomic<ShimTask*> g_decoded_by{nullptr};
uint8_t byteOf(uint32_t picture, size_t at) { return static_cast<uint8_t>(picture * 31 + at * 7 + (at >> 8)); }
bool decode(const uint8_t* jpeg, size_t bytes) {
  CHECK(g_decoding.fetch_add(1) == 0);
  g_decoded_by = t_task;
  uint32_t picture = 0;
  std::memcpy(&picture, jpeg, 4);
  CHECK(picture == ++g_expected);
  while (g_hold) { g_holding = true; std::this_thread::sleep_for(std::chrono::milliseconds(1)); }
  g_holding = false;
  if (picture % 7 == 0) std::this_thread::sleep_for(std::chrono::microseconds(200));
  for (size_t at = 4; at < bytes; ++at) CHECK(jpeg[at] == byteOf(picture, at));
  ++g_decoded;
  g_decoding.fetch_sub(1);
  return picture != g_fail_at;
}

std::vector<uint8_t> input(256 * 1024);
size_t receive(uint32_t picture, size_t bytes) {
  std::memcpy(input.data(), &picture, 4);
  for (size_t at = 4; at < bytes; ++at) input[at] = byteOf(picture, at);
  return bytes;
}
std::atomic<bool> g_stop{false};
bool stopped() { return g_stop; }
void fresh() { g_decoded = 0; g_expected = 0; g_fail_at = 0; g_stop = false; g_hold = false; }

camera_sync::PictureBeside beside;

int main() {
  std::mt19937 random(62);
  // A stream after the other: every picture once, in order, unchanged.
  uint32_t pictures = 0;
  for (int stream = 0; stream < 12; ++stream) {
    fresh();
    CHECK(!beside.running());
    CHECK(beside.start("cameraDecode", 16384, 1, 0, decode));
    CHECK(beside.running());
    CHECK(!beside.start("cameraDecode", 16384, 1, 0, decode));
    ShimTask* task = g_tasks.back().get();
    const uint32_t count = 1 + random() % 300;
    for (uint32_t i = 1; i <= count; ++i) {
      const size_t bytes = receive(i, 4 + random() % (random() % 20 == 0 ? 200000 : 9000));
      CHECK(beside.give(input.data(), bytes, stopped));
      std::memset(input.data(), 0xAA, bytes);  // the next one's bytes
    }
    CHECK(beside.finish());
    CHECK(g_decoded == count);
    CHECK(!beside.running());
    task->thread.join();
    CHECK(task->deleted);
    CHECK(task->pauses >= count && "a tick for the idle task after every picture");
    CHECK(g_heap.empty());
    pictures += count;
  }
  std::printf("%u pictures\n", pictures);

  // Really beside: the second picture is received while the first one is still
  // being decoded, the third waits for its turn.
  fresh();
  g_hold = true;
  CHECK(beside.start("cameraDecode", 16384, 1, 0, decode));
  CHECK(beside.give(input.data(), receive(1, 5000), stopped));
  while (!g_holding) std::this_thread::yield();
  const size_t second = receive(2, 7000);
  CHECK(g_decoded == 0 && g_decoding == 1);
  std::thread release([] { std::this_thread::sleep_for(std::chrono::milliseconds(20)); g_hold = false; });
  CHECK(beside.give(input.data(), second, stopped));
  CHECK(g_decoded >= 1);
  release.join();
  CHECK(beside.finish() && g_decoded == 2);

  // Asked to stop while the decoder is busy: no wait for it, nothing handed over.
  fresh();
  g_hold = true;
  CHECK(beside.start("cameraDecode", 16384, 1, 0, decode));
  CHECK(beside.give(input.data(), receive(1, 5000), stopped));
  while (!g_holding) std::this_thread::yield();
  g_stop = true;
  CHECK(beside.give(input.data(), receive(2, 5000), stopped));
  CHECK(g_decoded == 0);
  g_hold = false;
  CHECK(beside.finish() && g_decoded == 1);

  // A picture that cannot be decoded ends the stream at the next one, or at its
  // end when it was the last.
  fresh();
  g_fail_at = 3;
  CHECK(beside.start("cameraDecode", 16384, 1, 0, decode));
  for (uint32_t i = 1; i <= 3; ++i) CHECK(beside.give(input.data(), receive(i, 3000), stopped));
  CHECK(!beside.give(input.data(), receive(4, 3000), stopped));
  CHECK(!beside.give(input.data(), receive(4, 3000), stopped));
  CHECK(!beside.finish() && g_decoded == 3);
  fresh();
  g_fail_at = 1;
  CHECK(beside.start("cameraDecode", 16384, 1, 0, decode));
  CHECK(beside.give(input.data(), receive(1, 3000), stopped));
  CHECK(!beside.finish());

  // No memory for the copy: decoded by the caller, in order, then beside again.
  fresh();
  CHECK(beside.start("cameraDecode", 16384, 1, 0, decode));
  CHECK(beside.give(input.data(), receive(1, 3000), stopped));
  g_no_memory = true;
  CHECK(beside.give(input.data(), receive(2, 60000), stopped));
  CHECK(g_decoded == 2 && g_decoded_by == nullptr);
  g_no_memory = false;
  CHECK(beside.give(input.data(), receive(3, 60000), stopped));
  CHECK(beside.finish() && g_decoded == 3 && g_decoded_by != nullptr);

  // No task: the caller is told and decodes by itself.
  fresh();
  g_no_task = true;
  CHECK(!beside.start("cameraDecode", 16384, 1, 0, decode));
  CHECK(!beside.running());
  CHECK(beside.finish());
  g_no_task = false;

  CHECK(g_heap.empty());
  for (auto& task : g_tasks) if (task->thread.joinable()) task->thread.join();
  std::printf("OK\n");
}
`;
const ran = compileAndRun({label: 'Pictures decoded beside the receiving', harness, files});
if (ran !== null) assert.match(ran, /^OK$/m);

// The stream: started before the first picture, gone before any closing status
// and before the decoder it used is closed.
const stream = read('src/video/camera_stream.cpp');
const task = stream.slice(stream.lastIndexOf('static void run_camera_task() {'));
const starts = task.indexOf('g_picture_beside.start(');
const loop = task.indexOf('while (!g_stop_requested && stream_ok) {');
const ends = task.indexOf('g_picture_beside.finish()');
assert.ok(starts > 0 && starts < loop && loop < ends && ends < task.indexOf('TCP ACK stream ended'));
assert.ok(ends < task.indexOf('g_soft_decoder.close();'));
assert.doesNotMatch(task.slice(starts, ends), /\breturn;/, 'no way out of the loop past finish()');
assert.match(stream, /if \(g_picture_beside\.running\(\)\) return g_picture_beside\.give\(jpeg, jpeg_bytes, stream_stop_requested\);\n#endif\n  return decode_and_keep\(jpeg, jpeg_bytes\);/);
assert.equal([...stream.matchAll(/g_decode_times\b/g)].length, 7, 'its times only under the lock (note_decode, take_decode_times)');

// Priorities: the camera's, the network worker's and the picture decoder's
// tasks of the second core stand together, one above idle.
assert.match(stream, /constexpr UBaseType_t kCameraTaskPriority = tskIDLE_PRIORITY \+ 1;/);
assert.match(stream, /"cameraJpeg", kCameraTaskStackBytes, nullptr, kCameraTaskPriority,/);
assert.match(stream, /start\("cameraDecode", kCameraTaskStackBytes, kCameraTaskPriority,/);
const sketch = read('HomeTiles.ino');
assert.match(sketch, /mqtt_worker_task, "mqttWorker", 12288,\s*nullptr, tskIDLE_PRIORITY \+ 1,/);
assert.match(read('src/network/bridge/picture_decoder.cpp'), /"pictures", kStackBytes, nullptr, tskIDLE_PRIORITY \+ 1, &g_task,/);

// The idle task's turns: a real pause in every loop of theirs. taskYIELD() and
// yield() never reach a task below.
assert.match(task.slice(loop, ends), /vTaskDelay\(1\);\n  \}\n/, 'after every frame');
assert.match(sketch, /networkManager\.serviceMqttWorker\(\);\s*vTaskDelay\(pdMS_TO_TICKS\(2\)\);/);
const mqtt = read('src/network/vendor/pubsubclient/PubSubClient.cpp');
assert.doesNotMatch(mqtt, /\byield\(\);/);
const waits = [...mqtt.matchAll(/while ?\(!_client->available\(\)\) \{([\s\S]*?)\n {3,12}\}/g)];
assert.equal(waits.length, 2);
for (const [, body] of waits) assert.match(body, /vTaskDelay\(1\);/, 'waiting for the broker sleeps');
const link = read('src/network/link/bridge_link_client.cpp');
assert.match(link, /if \(deadlinePassed\(deadline_ms\)\) return false;\s*vTaskDelay\(pdMS_TO_TICKS\(5\)\);/);
console.log('Pictures decoded beside the receiving, the second core\'s tasks above idle with their pauses: PASS');
