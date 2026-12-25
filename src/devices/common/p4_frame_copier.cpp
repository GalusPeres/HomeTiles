#include "src/devices/common/p4_frame_copier.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <Arduino.h>
#include <esp_async_memcpy.h>
#include <esp_attr.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

namespace p4_frame_copier {
namespace {

// A piece takes well under a millisecond: the panel's own DMA and the
// interrupt that looks after it always come in between.
constexpr uint32_t kPieces[kPaces] = {64 * 1024, 32 * 1024};
constexpr uint32_t kPausesMs[kPaces] = {0, 1};
constexpr uint32_t kPieceTimeoutMs = 40;
constexpr uint32_t kTaskStack = 3072;
constexpr UBaseType_t kTaskPriority = 6;

async_memcpy_handle_t g_dma = nullptr;
TaskHandle_t g_task = nullptr;
SemaphoreHandle_t g_piece_done = nullptr;
SemaphoreHandle_t g_all_done = nullptr;
Job g_jobs[kMostJobs];
uint32_t g_count = 0;
volatile uint32_t g_done = 0;
volatile bool g_busy = false;
volatile bool g_cancel = false;
volatile bool g_broken = false;
volatile uint32_t g_took_us = 0;
uint32_t g_pace = 0;
// The running jobs'.
uint32_t g_job_pace = 0;

bool IRAM_ATTR piece_done(async_memcpy_handle_t, async_memcpy_event_t*, void*) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(g_piece_done, &woken);
  return woken == pdTRUE;
}

bool copy(const Job& job) {
  const uint32_t piece = kPieces[g_job_pace];
  for (uint32_t at = 0; at < job.bytes && !g_cancel; at += piece) {
    const uint32_t bytes = job.bytes - at < piece ? job.bytes - at : piece;
    if (esp_async_memcpy(g_dma, job.to + at, const_cast<uint8_t*>(job.from) + at, bytes, piece_done, nullptr) != ESP_OK) return false;
    if (xSemaphoreTake(g_piece_done, pdMS_TO_TICKS(kPieceTimeoutMs)) != pdTRUE) return false;
    if (kPausesMs[g_job_pace]) vTaskDelay(pdMS_TO_TICKS(kPausesMs[g_job_pace]));
  }
  return !g_cancel;
}

void task(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    const uint32_t started = static_cast<uint32_t>(esp_timer_get_time());
    for (uint32_t i = 0; i < g_count && !g_cancel; ++i) {
      if (!copy(g_jobs[i])) {
        // A piece that never came back may still be written: no more of them.
        if (!g_cancel) g_broken = true;
        break;
      }
      g_done = i + 1;
    }
    g_took_us = static_cast<uint32_t>(esp_timer_get_time()) - started;
    g_busy = false;
    xSemaphoreGive(g_all_done);
  }
}

}  // namespace

bool init() {
  if (g_task) return !g_broken;
  g_piece_done = xSemaphoreCreateBinary();
  g_all_done = xSemaphoreCreateBinary();
  async_memcpy_config_t config = {};
  config.backlog = 2;
  config.dma_burst_size = 64;
  if (!g_piece_done || !g_all_done || esp_async_memcpy_install_gdma_axi(&config, &g_dma) != ESP_OK) {
    g_dma = nullptr;
    return false;
  }
  return xTaskCreatePinnedToCore(task, "frame_copy", kTaskStack, nullptr, kTaskPriority, &g_task, 0) == pdPASS;
}

bool start(const Job* jobs, uint32_t count, uint32_t pace) {
  if (!g_task || g_busy || g_broken || !count || count > kMostJobs) return false;
  for (uint32_t i = 0; i < count; ++i) g_jobs[i] = jobs[i];
  g_count = count;
  g_job_pace = pace < kPaces ? pace : g_pace;
  g_done = 0;
  g_cancel = false;
  xSemaphoreTake(g_all_done, 0);
  g_busy = true;
  xTaskNotifyGive(g_task);
  return true;
}

void set_pace(uint32_t pace) { g_pace = pace < kPaces ? pace : 0; }

uint32_t done() { return g_done; }
bool busy() { return g_busy; }

bool wait(uint32_t timeout_ms) {
  if (g_busy) xSemaphoreTake(g_all_done, pdMS_TO_TICKS(timeout_ms));
  return !g_busy && !g_broken && g_done == g_count;
}

void cancel() {
  g_cancel = true;
  if (g_busy) xSemaphoreTake(g_all_done, pdMS_TO_TICKS(2 * kPieceTimeoutMs));
}

uint32_t took_us() { return g_took_us; }

}  // namespace p4_frame_copier

#endif  // CONFIG_IDF_TARGET_ESP32P4
