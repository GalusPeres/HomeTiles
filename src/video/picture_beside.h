#pragma once

// Pictures decoded beside the receiving (b62, the ESP32-S3's software decoder).
// Until b61 one task received a picture, decoded it and only then turned to the
// next: of 104 ms a picture 14 went by waiting for the next one's bytes (user
// log 2026-12-25). Now the next picture comes in while the one before is being
// decoded, and lies ready when that is done. At most one picture waits here; the
// Bridge keeps thinning its stream to what the panel takes.
//
// One owner, the stream's task: start(), give() for every picture, finish().
// decode() and closed() run in the task of its own, never two at a time.

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include <atomic>

#include "src/core/tasks/idle_gives_way.h"

namespace camera_sync {

class PictureBeside {
 public:
  using Decode = bool (*)(const uint8_t* jpeg, size_t bytes);
  using Stopped = bool (*)();

  // False: no task, the caller decodes by itself.
  bool start(const char* name, uint32_t stack_bytes, UBaseType_t priority, BaseType_t core, Decode decode) {
    if (task_ || !decode) return false;
    if (!free_) free_ = xSemaphoreCreateBinaryStatic(&free_memory_);
    if (!ended_) ended_ = xSemaphoreCreateBinaryStatic(&ended_memory_);
    if (!free_ || !ended_) return false;
    // Whatever an earlier stream left.
    xSemaphoreTake(free_, 0);
    xSemaphoreTake(ended_, 0);
    decode_ = decode;
    failed_.store(false);
    ending_.store(false);
    if (xTaskCreatePinnedToCoreWithCaps(taskMain, name, stack_bytes, this, priority, &task_, core,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
      task_ = nullptr;
      return false;
    }
    xSemaphoreGive(free_);
    return true;
  }

  bool running() const { return task_ != nullptr; }
  TaskHandle_t task() const { return task_; }

  // Waits for the picture before, then hands this one over (copied, the
  // caller's buffer is free for the next). False once a picture could not be
  // decoded; true without handing over when the stream is to stop.
  bool give(const uint8_t* jpeg, size_t bytes, Stopped stopped) {
    if (!task_ || !jpeg || !bytes) return false;
    while (xSemaphoreTake(free_, pdMS_TO_TICKS(kStopPollMs)) != pdTRUE) {
      if (stopped && stopped()) return true;
    }
    if (failed_.load()) {
      xSemaphoreGive(free_);
      return false;
    }
    if (!room(bytes)) {
      // No memory for the copy: the task rests, so decode here.
      const bool shown = decode_(jpeg, bytes);
      xSemaphoreGive(free_);
      return shown;
    }
    memcpy(jpeg_, jpeg, bytes);
    bytes_ = bytes;
    xTaskNotifyGive(task_);
    return true;
  }

  // The last picture handed over is decoded to its end; then the task and its
  // memory are gone. False when a picture could not be decoded.
  bool finish() {
    if (!task_) return true;
    xSemaphoreTake(free_, portMAX_DELAY);
    ending_.store(true);
    xTaskNotifyGive(task_);
    xSemaphoreTake(ended_, portMAX_DELAY);
    task_ = nullptr;
    heap_caps_free(jpeg_);
    jpeg_ = nullptr;
    room_ = 0;
    return !failed_.load();
  }

 private:
  static constexpr uint32_t kStopPollMs = 100;
  static constexpr size_t kRoomStep = 16 * 1024;

  static void taskMain(void* self) {
    static_cast<PictureBeside*>(self)->run();
    vTaskDeleteWithCaps(nullptr);
  }

  void run() {
    for (;;) {
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      if (ending_.load()) break;
      if (!decode_(jpeg_, bytes_)) failed_.store(true);
      xSemaphoreGive(free_);
      // A tick for whatever stands below, however fast the pictures come.
      vTaskDelay(1);
      idle_gives_way::rest();
    }
    xSemaphoreGive(ended_);
  }

  bool room(size_t bytes) {
    if (room_ >= bytes) return true;
    const size_t wanted = (bytes + kRoomStep - 1) / kRoomStep * kRoomStep;
    heap_caps_free(jpeg_);
    jpeg_ = static_cast<uint8_t*>(heap_caps_aligned_alloc(64, wanted, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    room_ = jpeg_ ? wanted : 0;
    return jpeg_ != nullptr;
  }

  Decode decode_ = nullptr;
  TaskHandle_t task_ = nullptr;
  StaticSemaphore_t free_memory_{};
  StaticSemaphore_t ended_memory_{};
  SemaphoreHandle_t free_ = nullptr;   // given: the task rests, jpeg_ is the owner's
  SemaphoreHandle_t ended_ = nullptr;  // given: the task touches nothing here any more
  uint8_t* jpeg_ = nullptr;
  size_t room_ = 0;
  size_t bytes_ = 0;
  std::atomic<bool> failed_{false};
  std::atomic<bool> ending_{false};
};

}  // namespace camera_sync
