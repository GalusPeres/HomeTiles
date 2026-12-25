#include "src/network/bridge/picture_decoder.h"

#include <Arduino.h>

#include "src/ui/screensaver/image_screensaver.h"

#if defined(CONFIG_IDF_TARGET_ESP32S3) || defined(CONFIG_IDF_TARGET_ESP32S31)

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/task.h>

#include <atomic>

namespace picture_decoder {
namespace {

constexpr uint32_t kStackBytes = 6144;

enum class Stage : uint8_t { Free, Given, Done };

// The loop fills it while Free, the task while Given.
struct Job {
  const uint8_t* jpeg = nullptr;
  size_t length = 0;
  bool native = false;
  Picture picture;
} g_job;
std::atomic<Stage> g_stage{Stage::Free};
TaskHandle_t g_task = nullptr;

void task(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (g_stage.load(std::memory_order_acquire) != Stage::Given) continue;
    const uint32_t started_ms = millis();
    g_job.picture = Picture();
    g_job.picture.pixels = image_screensaver_decode_software(g_job.jpeg, g_job.length, g_job.native,
                                                             g_job.picture.width, g_job.picture.height);
    g_job.picture.took_ms = millis() - started_ms;
    g_stage.store(Stage::Done, std::memory_order_release);
  }
}

// One above idle like the camera's and the network worker's on the same core:
// none outranks the other, and the idle task no longer sleeps away half of the
// time (camera_stream.cpp kCameraTaskPriority). It rests until the loop took a
// picture and gave the next, so the idle task keeps its turns.
bool ensure_task() {
  if (g_task) return true;
  if (xTaskCreatePinnedToCoreWithCaps(task, "pictures", kStackBytes, nullptr, tskIDLE_PRIORITY + 1, &g_task,
                                      ARDUINO_RUNNING_CORE == 0 ? 1 : 0, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
    return true;
  }
  g_task = nullptr;
  return false;
}

}  // namespace

bool start(const uint8_t* jpeg, size_t length, bool native) {
  if (!jpeg || length < 2 || busy() || !ensure_task()) return false;
  g_job.jpeg = jpeg;
  g_job.length = length;
  g_job.native = native;
  g_stage.store(Stage::Given, std::memory_order_release);
  xTaskNotifyGive(g_task);
  return true;
}

bool busy() { return g_stage.load(std::memory_order_acquire) != Stage::Free; }

bool finished(Picture& out) {
  if (g_stage.load(std::memory_order_acquire) != Stage::Done) return false;
  out = g_job.picture;
  g_job = Job();
  g_stage.store(Stage::Free, std::memory_order_release);
  return true;
}

}  // namespace picture_decoder

#else

// The P4's JPEG hardware takes a few milliseconds in the loop.
namespace picture_decoder {
bool start(const uint8_t*, size_t, bool) { return false; }
bool busy() { return false; }
bool finished(Picture&) { return false; }
}  // namespace picture_decoder

#endif
