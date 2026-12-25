#pragma once

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <stddef.h>
#include <stdint.h>

// How a few tasks shared a core since the last look: FreeRTOS counts every
// task's time in microseconds anyway (CONFIG_FREERTOS_GENERATE_RUN_TIME_STATS).
// For a log line that names who took the time instead of guessing it (b64).
// One owner, no lock; the tasks must live as long as it looks at them.
class CoreShare {
 public:
  // Tasks that do not exist (another chip's) are left out.
  void add(const char* label, TaskHandle_t task);
  void addByName(const char* label, const char* task_name);
  // "decode 47% network 12% ...", and counts anew from here.
  void take(char* out, size_t size);

 private:
  struct Entry {
    const char* label = nullptr;
    TaskHandle_t task = nullptr;
    uint32_t used_us = 0;
  };
  static uint32_t usedUs(TaskHandle_t task);

  static constexpr size_t kMost = 8;
  Entry entries_[kMost];
  size_t count_ = 0;
  uint32_t since_us_ = 0;
};
