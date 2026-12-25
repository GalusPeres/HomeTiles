#include "src/core/tasks/core_share.h"

#include <esp_timer.h>
#include <stdio.h>

uint32_t CoreShare::usedUs(TaskHandle_t task) {
  TaskStatus_t status{};
  vTaskGetInfo(task, &status, pdFALSE, eRunning);
  return static_cast<uint32_t>(status.ulRunTimeCounter);
}

void CoreShare::add(const char* label, TaskHandle_t task) {
  if (!task || !label || count_ >= kMost) return;
  if (count_ == 0) since_us_ = static_cast<uint32_t>(esp_timer_get_time());
  entries_[count_].label = label;
  entries_[count_].task = task;
  entries_[count_].used_us = usedUs(task);
  ++count_;
}

void CoreShare::addByName(const char* label, const char* task_name) {
  if (task_name) add(label, xTaskGetHandle(task_name));
}

void CoreShare::take(char* out, size_t size) {
  if (!out || size == 0) return;
  out[0] = '\0';
  const uint32_t now_us = static_cast<uint32_t>(esp_timer_get_time());
  const uint32_t elapsed_us = now_us - since_us_;
  since_us_ = now_us;
  size_t length = 0;
  for (size_t i = 0; i < count_; ++i) {
    Entry& entry = entries_[i];
    const uint32_t used_us = usedUs(entry.task);
    const uint32_t took_us = used_us - entry.used_us;
    entry.used_us = used_us;
    if (!elapsed_us || length >= size) continue;
    const int written = snprintf(out + length, size - length, "%s%s %u%%", length ? " " : "", entry.label,
                                 static_cast<unsigned>((static_cast<uint64_t>(took_us) * 100U + elapsed_us / 2) / elapsed_us));
    if (written > 0) length += static_cast<size_t>(written);
  }
}
