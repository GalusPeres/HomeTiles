#include "src/web/server/web_background_send.h"

#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <lwip/sockets.h>

#include <atomic>
#include <cerrno>
#include <cstdint>
#include <new>
#include <utility>

#include "src/web/server/web_admin.h"
#include "src/web/server/web_gzip.h"

namespace web_background_send {
namespace {

// The bodies wait in PSRAM: with less than this free they do not pile up.
constexpr size_t kPsramLeftBytes = 1024U * 1024U;
constexpr uint32_t kStackBytes = 4096;
constexpr uint32_t kNamedMs = 1000;
// A packed answer of at least this much gets its line in the log.
constexpr size_t kNamedBytes = 100U * 1024U;

// An answer packed on its way. Its length is known only at the end: HTTP/1.1
// gets chunks (their length in hex, the bytes, a line end; an empty one ends
// the answer), HTTP/1.0 the bytes alone until the connection closes.
struct Packing {
  static constexpr size_t kChunkHead = 6;                                       // "0ff8\r\n"
  static constexpr size_t kBody = kPieceBytes - kChunkHead - 2 - 5;  // and "\r\n", "0\r\n\r\n"
  static_assert(kBody < 0x10000 && kBody >= web_gzip::kMinRoom, "four digits name a chunk's length");

  web_gzip::Packer packer;
  bool chunked = false;
  const uint8_t* from = nullptr;  // what is left to send of the piece
  size_t left = 0;
  uint16_t places[web_gzip::kPlaces];
  uint8_t piece[kPieceBytes];

  // The next piece; true: it is the last one.
  bool fill() {
    uint8_t* body = piece + kChunkHead;
    const size_t length = packer.next(body, kBody);
    uint8_t* end = body + length;
    from = body;
    if (chunked) {
      static constexpr char kHex[] = "0123456789abcdef";
      for (int digit = 0; digit < 4; ++digit) piece[digit] = static_cast<uint8_t>(kHex[(length >> (12 - 4 * digit)) & 15]);
      piece[4] = '\r';
      piece[5] = '\n';
      from = piece;
      for (const char* c = packer.done() ? "\r\n0\r\n\r\n" : "\r\n"; *c; ++c) *end++ = static_cast<uint8_t>(*c);
    }
    left = static_cast<size_t>(end - from);
    return packer.done();
  }
};

struct Answer {
  ~Answer() { heap_caps_free(packing); }

  // The server drops its own copy after the handler; the last one closes the
  // connection (WebServer::closeClient).
  NetworkClient connection;
  String body;
  const uint8_t* data = nullptr;
  Progress progress;
  Packing* packing = nullptr;
};

Answer* g_answers[kSlots] = {};
// Guards g_answers: the loop fills a free place, the task empties it.
SemaphoreHandle_t g_lock = nullptr;
TaskHandle_t g_task = nullptr;
std::atomic<bool> g_stop{false};
// A packed answer whose head the loop is writing.
Answer* g_ready = nullptr;

void take_away(uint8_t slot, const char* why) {
  Answer* answer = g_answers[slot];
  const uint32_t took_ms = millis() - answer->progress.started_ms;
  if (why && answer->packing) {
    Serial.printf("[WebAdmin] Packed answer ended after %u bytes: %s\n", static_cast<unsigned>(answer->progress.sent), why);
  } else if (why) {
    Serial.printf("[WebAdmin] Answer ended after %u of %u bytes: %s\n", static_cast<unsigned>(answer->progress.sent),
                  static_cast<unsigned>(answer->progress.size), why);
  } else if (answer->packing && (took_ms >= kNamedMs || answer->body.length() >= kNamedBytes)) {
    Serial.printf("[WebAdmin] Sent %u KB as %u KB beside the display in %lu ms\n",
                  static_cast<unsigned>(answer->body.length() / 1024), static_cast<unsigned>(answer->progress.size / 1024),
                  static_cast<unsigned long>(took_ms));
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
      Packing* packing = answer->packing;
      if (packing && !packing->left && packing->fill()) progress.size = progress.sent + packing->left;
      const uint8_t* piece = packing ? packing->from : answer->data + progress.sent;
      int take = send(answer->connection.fd(), piece, packing ? packing->left : next_piece(progress), MSG_DONTWAIT);
      if (take < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == ENOMEM)) take = 0;
      if (packing && take > 0) {
        packing->from += take;
        packing->left -= static_cast<size_t>(take);
      }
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

// Whether an answer could go now: only the loop fills a place, so one that is
// free stays free until the loop is back here.
bool room_for(bool in_psram) {
  if (g_stop.load() || !ensure_task()) return false;
  if (in_psram && heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < kPsramLeftBytes) return false;
  return free_slot() < kSlots;
}

void go(Answer* answer, const NetworkClient& connection) {
  answer->connection = connection;
  answer->progress.started_ms = millis();
  const uint8_t slot = free_slot();
  xSemaphoreTake(g_lock, portMAX_DELAY);
  g_answers[slot] = answer;
  xSemaphoreGive(g_lock);
  xTaskNotifyGive(g_task);
}

bool hand_over(const NetworkClient& connection, String* body, const uint8_t* flash, size_t size) {
  if (connection.fd() < 0 || !size || !room_for(body != nullptr)) return false;
  Answer* answer = new (std::nothrow) Answer();
  if (!answer) return false;
  if (body) answer->body = std::move(*body);
  answer->data = body ? reinterpret_cast<const uint8_t*>(answer->body.c_str()) : flash;
  answer->progress.size = size;
  go(answer, connection);
  return true;
}

}  // namespace

bool start(const NetworkClient& connection, String&& body) {
  return hand_over(connection, &body, nullptr, body.length());
}

bool start(const NetworkClient& connection, const uint8_t* flash, size_t size) {
  return hand_over(connection, nullptr, flash, size);
}

bool take_packed(String&& body) {
  if (g_ready || !body.length() || !room_for(true)) return false;
  void* memory = heap_caps_malloc(sizeof(Packing), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!memory) return false;
  Answer* answer = new (std::nothrow) Answer();
  if (!answer) {
    heap_caps_free(memory);
    return false;
  }
  answer->packing = new (memory) Packing;
  answer->body = std::move(body);
  answer->packing->packer.begin(reinterpret_cast<const uint8_t*>(answer->body.c_str()), answer->body.length(),
                                answer->packing->places);
  answer->progress.size = SIZE_MAX;  // Until its last piece is packed.
  g_ready = answer;
  return true;
}

void go_packed(const NetworkClient& connection, bool chunked) {
  Answer* answer = g_ready;
  g_ready = nullptr;
  if (!answer) return;
  if (connection.fd() < 0) {
    delete answer;
    return;
  }
  answer->packing->chunked = chunked;
  go(answer, connection);
}

void stop() {
  if (!g_task) return;
  g_stop.store(true);
  xTaskNotifyGive(g_task);
}

}  // namespace web_background_send
