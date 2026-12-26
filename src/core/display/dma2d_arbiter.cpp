#include "src/core/display/dma2d_arbiter.h"

#include <esp_rom_sys.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include <atomic>

namespace dma2d_arbiter {
namespace {

std::atomic<uint32_t> g_waiting{0};
std::atomic<uint32_t> g_turns{0};
constexpr uint32_t kHandOverUs = 80;

SemaphoreHandle_t arbiter_mutex() {
  // Thread-safe local static initialization. The first call occurs during
  // display initialization, before the cover worker task exists.
  static SemaphoreHandle_t handle = xSemaphoreCreateMutex();
  return handle;
}

}  // namespace

bool lock(uint32_t timeout_ms) {
  SemaphoreHandle_t handle = arbiter_mutex();
  if (!handle) {
    return false;
  }
  g_waiting.fetch_add(1);
  const bool taken = xSemaphoreTake(handle, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
  g_waiting.fetch_sub(1);
  if (taken) g_turns.fetch_add(1);
  return taken;
}

void hand_over() {
  const bool asked = g_waiting.load() > 0;
  const uint32_t turn = g_turns.load();
  unlock();
  for (uint32_t us = 0; asked && us < kHandOverUs && g_turns.load() == turn; us += 2) esp_rom_delay_us(2);
}

void unlock() {
  SemaphoreHandle_t handle = arbiter_mutex();
  if (handle) {
    xSemaphoreGive(handle);
  }
}

}  // namespace dma2d_arbiter
