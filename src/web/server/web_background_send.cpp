#include "src/web/server/web_background_send.h"

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <lwip/sockets.h>

#include <atomic>
#include <cerrno>
#include <new>
#include <utility>

#include "src/web/server/web_admin.h"

namespace web_background_send {
namespace {

// The bodies wait in PSRAM: with less than this free they do not pile up.
constexpr size_t kPsramLeftBytes = 1024U * 1024U;
constexpr uint32_t kStackBytes = 4096;
constexpr uint32_t kNamedMs = 1000;

struct Answer {
  // The server drops its own copy after the handler; the last one closes the
  // connection (WebServer::closeClient).
  NetworkClient connection;
  String body;
  const uint8_t* data = nullptr;
  Progress progress;
};

Answer* g_answers[kSlots] = {};
// Guards g_answers: the loop fills a free place, the task empties it.
SemaphoreHandle_t g_lock = nullptr;
TaskHandle_t g_task = nullptr;
std::atomic<bool> g_stop{false};

void take_away(uint8_t slot, const char* why) {
  Answer* answer = g_answers[slot];
  const uint32_t took_ms = millis() - answer->progress.started_ms;
  if (why) {
    Serial.printf("[WebAdmin] Answer ended after %u of %u bytes: %s\n", static_cast<unsigned>(answer->progress.sent),
                  static_cast<unsigned>(answer->progress.size), why);
  } else if (took_ms >= kNamedMs) {
    Serial.printf("[WebAdmin] Sent %u KB beside the display in %lu ms\n",
                  static_cast<unsigned>(answer->progress.size / 1024), static_cast<unsigned long>(took_ms));
  }
  xSemaphoreTake(g_lock, portMAX_DELAY);
  g_answers[slot] = nullptr;
  xSemaphoreGive(g_lock);
  delete answer;
}

void task(void*) {
  Pace pace;
  for (;;) {
    bool any = false, moved_any = false;
    for (uint8_t slot = 0; slot < kSlots; ++slot) {
      xSemaphoreTake(g_lock, portMAX_DELAY);
      Answer* answer = g_answers[slot];
      xSemaphoreGive(g_lock);
      if (!answer) continue;
      if (g_stop.load()) {
        take_away(slot, "the server stopped");
        continue;
      }
      any = true;
      Progress& progress = answer->progress;
      const uint32_t now = millis();
      const uint32_t free_now = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
      pace.begin(free_now, now);
      if (pace.waits(free_now, now)) continue;
      int take = send(answer->connection.fd(), answer->data + progress.sent, next_piece(progress), MSG_DONTWAIT);
      if (take < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOMEM)) take = 0;
      switch (moved(progress, take, now)) {
        case Step::Moved:
          moved_any = true;
          pace.piece_ms = now;
          break;
        case Step::Done: take_away(slot, nullptr); break;
        case Step::Lost: take_away(slot, "the connection is gone"); break;
        case Step::Full: break;
      }
    }
    if (!any) {
      pace.running = false;  // The next answer measures the RAM again.
      g_stop.store(false);
      ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
      continue;
    }
    // Covers and other work wait while the Web Admin is busy.
    webAdminMarkActivity();
    vTaskDelay(pdMS_TO_TICKS(moved_any ? 2 : 5));
  }
}

bool ensure_task() {
  if (g_task) return true;
  if (!g_lock) g_lock = xSemaphoreCreateMutex();
  if (g_lock && xTaskCreatePinnedToCoreWithCaps(task, "web_send", kStackBytes, nullptr, 1, &g_task, 0,
                                                MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS) {
    return true;
  }
  g_task = nullptr;
  return false;
}

// A free place, or kSlots.
uint8_t free_slot() {
  uint8_t slot = 0;
  xSemaphoreTake(g_lock, portMAX_DELAY);
  while (slot < kSlots && g_answers[slot]) ++slot;
  xSemaphoreGive(g_lock);
  return slot;
}

bool hand_over(const NetworkClient& connection, String* body, const uint8_t* flash, size_t size) {
  if (connection.fd() < 0 || !size || g_stop.load() || !ensure_task()) return false;
  if (body && heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < kPsramLeftBytes) return false;
  const uint8_t slot = free_slot();
  if (slot >= kSlots) return false;
  Answer* answer = new (std::nothrow) Answer();
  if (!answer) return false;
  answer->connection = connection;
  if (body) answer->body = std::move(*body);
  answer->data = body ? reinterpret_cast<const uint8_t*>(answer->body.c_str()) : flash;
  answer->progress.size = size;
  answer->progress.started_ms = millis();
  xSemaphoreTake(g_lock, portMAX_DELAY);
  g_answers[slot] = answer;
  xSemaphoreGive(g_lock);
  xTaskNotifyGive(g_task);
  return true;
}

}  // namespace

bool start(const NetworkClient& connection, String&& body) {
  return hand_over(connection, &body, nullptr, body.length());
}

bool start(const NetworkClient& connection, const uint8_t* flash, size_t size) {
  return hand_over(connection, nullptr, flash, size);
}

void stop() {
  if (!g_task) return;
  g_stop.store(true);
  xTaskNotifyGive(g_task);
}

}  // namespace web_background_send
