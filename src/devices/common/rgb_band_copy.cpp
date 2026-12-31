#include "src/devices/common/rgb_band_copy.h"

#if defined(CONFIG_IDF_TARGET_ESP32S3)

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <atomic>

#include "src/core/display/display_flush_gate.h"
#include "src/core/display/frame_pace.h"
#include "src/core/hardware/board_hal.h"

namespace rgb_band_copy {
namespace {

// Above everything that works for longer (pictures, the camera's frames),
// below the network's tasks and the one that moves a page (rgb_page_slide.cpp).
constexpr UBaseType_t kTaskPriority = 10;
constexpr uint32_t kStackBytes = 3072;

struct Job {
  int32_t x = 0;
  int32_t y = 0;
  int32_t w = 0;
  int32_t h = 0;
  const uint16_t* data = nullptr;
};

enum State : uint8_t {
  kNone,     // no copy
  kWaiting,  // handed over, nobody has begun
  kTheirs,   // the task has it; it gives g_done when it is through
  kOurs,     // the UI's core did it itself
};

TaskHandle_t g_task = nullptr;
SemaphoreHandle_t g_done = nullptr;
std::atomic<uint8_t> g_state{kNone};
std::atomic<bool> g_through{false};
Job g_job;

void copy() { BoardHAL::displayPushPixels(g_job.x, g_job.y, g_job.w, g_job.h, g_job.data); }

bool claim(State as) {
  uint8_t waiting = kWaiting;
  return g_state.compare_exchange_strong(waiting, as, std::memory_order_acq_rel);
}

void task(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (!claim(kTheirs)) continue;
    copy();
    g_through.store(true, std::memory_order_release);
    xSemaphoreGive(g_done);
  }
}

bool begin(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  // A paced frame is written at its own moment, by the loop (rgb_readout.h).
  if (!g_task || frame_pace::g_active || g_state.load(std::memory_order_acquire) != kNone) return false;
  g_job = {x, y, w, h, data};
  g_through.store(false, std::memory_order_relaxed);
  g_state.store(kWaiting, std::memory_order_release);
  xTaskNotifyGive(g_task);
  return true;
}

// Asked only when the UI's core has nothing else to do.
bool done() {
  if (claim(kOurs)) copy();
  return g_state.load(std::memory_order_acquire) != kTheirs || g_through.load(std::memory_order_acquire);
}

void finish() {
  if (claim(kOurs)) copy();
  if (g_state.load(std::memory_order_acquire) == kTheirs) xSemaphoreTake(g_done, portMAX_DELAY);
  g_state.store(kNone, std::memory_order_release);
}

}  // namespace

void offer() {
  if (g_task) return;
  g_done = xSemaphoreCreateBinary();
  // Its stack is in PSRAM: the internal RAM goes to the draw bands.
  if (!g_done || xTaskCreatePinnedToCoreWithCaps(task, "band_copy", kStackBytes, nullptr, kTaskPriority, &g_task, 0,
                                                 MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    g_task = nullptr;
    Serial.println("[Display/S3] No task for the second core: the UI's core copies its bands itself");
    return;
  }
  display_flush_gate::set_backend({begin, done, finish});
}

}  // namespace rgb_band_copy

#endif  // CONFIG_IDF_TARGET_ESP32S3
