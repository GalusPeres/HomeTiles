#include "src/devices/common/p4_work_slide.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_private/async_memcpy_dma2d.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include <new>

#include "src/core/display/dma2d_arbiter.h"

namespace p4_work_slide {
namespace {

using namespace p4_work_pages;

constexpr uint32_t kBacklog = 8;
constexpr uint32_t kCopyTimeoutMs = 60;
constexpr uint32_t kTaskStack = 4096;
// Above the loop, which draws the new page meanwhile.
constexpr UBaseType_t kTaskPriority = 6;
// The finger's place is taken as late as the copies allow, this much early.
constexpr int32_t kEarlyUs = 3500;
// So many pixels, some 2 ms, and the engine goes round: the loop's bands of the
// new page wait for it meanwhile, and the page came 100 ms later on the V2
// (2026-12-26, 128 of its 179 ms were this wait).
constexpr int32_t kTurnPixels = 80000;
// What stays free beside the work pages.
constexpr size_t kReserve = 1024 * 1024;

// What the task needs for a plan, some 25 KB: in PSRAM.
struct Room {
  WorkPage holds[2];
  Parts picture, placed, rest;
  Plan plan;
  p4_dsi_slide::RowFrame frame;
};

Shape g_shape;
uint32_t g_period_us = 0;
const char* g_name = "P4";
Room* g_room = nullptr;
uint8_t* g_memory[2] = {nullptr, nullptr};
async_memcpy_dma2d_handle_t g_dma = nullptr;
SemaphoreHandle_t g_slots = nullptr;
DRAM_ATTR TaskHandle_t g_task = nullptr;
volatile bool g_broken = false;

const uint8_t* g_pages[2] = {nullptr, nullptr};
Compose g_compose = nullptr;
volatile bool g_on = false;
volatile bool g_making = false;
volatile bool g_again = false;  // a picture was composed and not made
uint32_t g_made = 0;
uint64_t g_made_us = 0;
uint32_t g_longest_us = 0;
uint32_t g_usual_us = 0;

// Between the task and the interrupt.
DRAM_ATTR portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
DRAM_ATTR Shown g_waiting;
DRAM_ATTR volatile int32_t g_waiting_page = -1;  // ready, not shown yet
DRAM_ATTR volatile int32_t g_shown_page = -1;
DRAM_ATTR volatile uint32_t g_started_us = 0;    // the picture on show
DRAM_ATTR volatile bool g_wanted = false;        // one is being made
DRAM_ATTR volatile uint32_t g_repeated = 0;

bool IRAM_ATTR copied(async_memcpy_dma2d_handle_t, async_memcpy_dma2d_event_data_t*, void*) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(g_slots, &woken);
  return woken == pdTRUE;
}

// `rows` rows of a part, from its row `first` on.
bool submit(const Part& part, int32_t first, int32_t rows, uint8_t* to) {
  async_memcpy_dma2d_trans_desc_t job = {};
  job.src_buffer = g_pages[part.page];
  job.src_stride = job.dst_stride = static_cast<uint32_t>(g_shape.width);
  job.src_height = static_cast<uint32_t>(g_shape.rows_of(part.page));
  job.src_x = static_cast<uint32_t>(part.from_x);
  job.src_y = static_cast<uint32_t>(part.from_y + first);
  job.dst_buffer = to;
  job.dst_height = static_cast<uint32_t>(g_shape.all_rows());
  job.dst_x = static_cast<uint32_t>(part.x);
  job.dst_y = static_cast<uint32_t>(part.y + first);
  job.copy_width = static_cast<uint32_t>(part.w);
  job.copy_height = static_cast<uint32_t>(rows);
  job.pixel_format = ESP_COLOR_FOURCC_RGB16;
  if (xSemaphoreTake(g_slots, pdMS_TO_TICKS(kCopyTimeoutMs)) != pdTRUE) return false;
  if (esp_async_memcpy_dma2d(g_dma, &job, copied, nullptr) == ESP_OK) return true;
  xSemaphoreGive(g_slots);
  return false;
}

// All of them are back when every slot is free again.
bool all_back() {
  uint32_t taken = 0;
  while (taken < kBacklog && xSemaphoreTake(g_slots, pdMS_TO_TICKS(kCopyTimeoutMs)) == pdTRUE) ++taken;
  if (taken < kBacklog) {
    // One never came back and may still write: the engine stays taken, too.
    g_broken = true;
    return false;
  }
  for (uint32_t i = 0; i < kBacklog; ++i) xSemaphoreGive(g_slots);
  return true;
}

// One engine for the PPA, the JPEG decoder and this (dma2d_arbiter.h).
bool copy(const Plan& plan, uint8_t* to) {
  if (!plan.count) return true;
  if (!dma2d_arbiter::lock(kCopyTimeoutMs)) return false;
  int32_t left = kTurnPixels;
  bool ok = true;
  for (uint32_t i = 0; i < plan.count && ok; ++i) {
    const Part& part = plan.copies[i];
    for (int32_t first = 0; first < part.h && ok;) {
      if (left < part.w) {
        if (!all_back()) return false;
        dma2d_arbiter::hand_over();
        if (!dma2d_arbiter::lock(kCopyTimeoutMs)) return false;
        left = kTurnPixels;
      }
      int32_t rows = left / part.w;
      if (rows > part.h - first) rows = part.h - first;
      ok = submit(part, first, rows, to);
      first += rows;
      left -= rows * part.w;
    }
  }
  if (!all_back()) return false;
  dma2d_arbiter::unlock();
  return ok;
}

// The next picture into the work page that is not on show. False: none.
bool make() {
  Next next;
  next.frame = &g_room->frame;
  next.again = g_again;
  const int32_t page = g_shown_page == 0 ? 1 : 0;
  next.work_page = static_cast<uint32_t>(page);
  if (!g_compose(next)) return false;
  g_again = true;
  const uint32_t started = static_cast<uint32_t>(esp_timer_get_time());
  g_wanted = true;
  if (next.redrawn) {
    for (WorkPage& holds : g_room->holds) holds.changed(1);
  }
  if (next.all) {
    for (WorkPage& holds : g_room->holds) holds.begin();
  }
  for (uint32_t i = 0; i < next.changed_count; ++i) {
    const Next::Changed& part = next.changed[i];
    for (WorkPage& holds : g_room->holds) holds.changed(part.page, part.x, part.y, part.w, part.h, g_room->rest);
  }
  WorkPage& holds = g_room->holds[page];
  if (next.at) holds.begin();
  Plan& plan = g_room->plan;
  if (!parts_of(g_room->frame, g_shape, g_pages[0], g_pages[1], g_room->picture) ||
      !holds.plan(g_shape, g_room->picture, plan, g_room->placed, g_room->rest, next.at)) {
    g_broken = true;
    return false;
  }
  if (!copy(plan, g_memory[page])) {
    // What it holds now is not known.
    holds.begin();
    return false;
  }
  holds.done(g_shape, g_room->picture, plan.layout);
  Shown shown;
  shown.count = plan.piece_count;
  for (uint32_t i = 0; i < plan.piece_count; ++i) {
    shown.from[i] = reinterpret_cast<uint32_t>(g_memory[page]) + plan.pieces[i].at;
    shown.bytes[i] = plan.pieces[i].bytes;
  }
  const uint32_t took = static_cast<uint32_t>(esp_timer_get_time()) - started;
  g_again = false;
  ++g_made;
  g_made_us += took;
  if (took > g_longest_us) g_longest_us = took;
  // Rises at once and falls slowly.
  g_usual_us = took > g_usual_us ? took : (g_usual_us * 3 + took) / 4;
  portENTER_CRITICAL(&g_lock);
  g_waiting = shown;
  g_waiting_page = page;
  g_wanted = false;
  portEXIT_CRITICAL(&g_lock);
  return true;
}

void task(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (!g_on || g_waiting_page >= 0) continue;
    g_making = true;
    if (g_on && !g_broken) {
      // The first two hold nothing yet: at once.
      const int32_t gone = static_cast<int32_t>(static_cast<uint32_t>(esp_timer_get_time()) - g_started_us);
      const int32_t left = static_cast<int32_t>(g_period_us) - gone - static_cast<int32_t>(g_usual_us) - kEarlyUs;
      if (g_made >= 2 && left >= 1000 && left < static_cast<int32_t>(g_period_us)) vTaskDelay(pdMS_TO_TICKS(left / 1000));
      if (g_on) make();
    }
    g_wanted = false;
    g_making = false;
  }
}

size_t page_bytes() { return (g_shape.bytes() + 127) / 128 * 128; }
bool room_for_pages() { return heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >= 2 * page_bytes() + kReserve; }

void free_pages() {
  for (uint8_t*& memory : g_memory) {
    heap_caps_free(memory);
    memory = nullptr;
  }
}

// Only for as long as a page slides: 4 MB on the V2, and an update that is sent
// to the panel needs 6 of the 9 that are free there. Held all the time they left
// 5, and the panel took no update any more (b6, 2026-12-26).
bool take_pages() {
  if (g_memory[0]) return true;
  if (!room_for_pages()) return false;
  bool ok = true;
  for (uint8_t*& memory : g_memory) {
    memory = static_cast<uint8_t*>(heap_caps_aligned_alloc(128, page_bytes(), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    // Never touched by the CPU: nothing of them may come out of its cache.
    ok = ok && memory && esp_cache_msync(memory, page_bytes(), ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE) == ESP_OK;
  }
  if (!ok) free_pages();
  return ok;
}

}  // namespace

bool init(int32_t width, int32_t rows, uint32_t period_us, const char* name) {
  if (g_task) return usable();
  g_shape = {width, rows};
  g_period_us = period_us;
  g_name = name;
  if (!room_for_pages()) return false;
  void* room = heap_caps_calloc(1, sizeof(Room), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  g_slots = xSemaphoreCreateCounting(kBacklog, kBacklog);
  async_memcpy_dma2d_config_t config = {};
  config.backlog = kBacklog;
  config.dma_burst_size = 128;
  bool ok = room && g_slots && esp_async_memcpy_install_dma2d(&config, &g_dma) == ESP_OK;
  if (ok) {
    g_room = new (room) Room();
    ok = xTaskCreatePinnedToCore(task, "work_slide", kTaskStack, nullptr, kTaskPriority, &g_task, 0) == pdPASS;
  }
  if (ok) return true;
  if (g_dma) esp_async_memcpy_uninstall_dma2d(g_dma);
  g_dma = nullptr;
  heap_caps_free(room);
  g_room = nullptr;
  if (g_slots) vSemaphoreDelete(g_slots);
  g_slots = nullptr;
  g_task = nullptr;
  return false;
}

bool usable() { return g_task && !g_broken; }

bool begin(const uint8_t* old_page, const uint8_t* new_page, Compose compose, int32_t new_rows, bool goes_on) {
  if (!usable()) return false;
  // The last slide's picture that nobody waited for.
  for (const uint32_t started = millis(); g_making && millis() - started < 2 * kCopyTimeoutMs;) delay(1);
  if (g_making || !take_pages()) return false;
  g_shape.new_rows = new_rows;
  g_shape.goes_on = goes_on;
  g_pages[0] = old_page;
  g_pages[1] = new_page;
  g_compose = compose;
  for (WorkPage& holds : g_room->holds) holds.begin();
  g_waiting_page = g_shown_page = -1;
  g_made = g_longest_us = g_usual_us = g_repeated = 0;
  g_made_us = 0;
  g_again = false;
  g_wanted = false;
  g_started_us = static_cast<uint32_t>(esp_timer_get_time());
  g_on = true;
  xTaskNotifyGive(g_task);
  return true;
}

void end() { g_on = false; }

void drop() {
  // A copy that never came back may still write into them.
  if (g_memory[0] && !g_on && !g_making && !g_broken) free_pages();
}

bool room() { return g_memory[0] || room_for_pages(); }
bool busy() { return g_making; }
uint32_t early_us() {
  const uint32_t early = g_usual_us + kEarlyUs;
  return early < g_period_us ? early : g_period_us;
}

bool idle() { return g_waiting_page < 0 && !g_making && !g_again; }

bool IRAM_ATTR next_picture(uint32_t now_us, Shown& shown, bool& woken) {
  bool fresh = false;
  portENTER_CRITICAL_ISR(&g_lock);
  g_started_us = now_us;
  if (g_waiting_page >= 0) {
    shown = g_waiting;
    g_shown_page = g_waiting_page;
    g_waiting_page = -1;
    fresh = true;
  } else if (g_wanted) {
    g_repeated = g_repeated + 1;
  }
  portEXIT_CRITICAL_ISR(&g_lock);
  BaseType_t higher = pdFALSE;
  if (g_task) vTaskNotifyGiveFromISR(g_task, &higher);
  woken = higher == pdTRUE;
  return fresh;
}

Report report() {
  Report report;
  report.made = g_made;
  report.average_us = g_made ? static_cast<uint32_t>(g_made_us / g_made) : 0;
  report.longest_us = g_longest_us;
  report.repeated = g_repeated;
  return report;
}

}  // namespace p4_work_slide

#endif  // CONFIG_IDF_TARGET_ESP32P4
