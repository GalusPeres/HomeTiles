#include "src/devices/common/p4_list_ring.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <Arduino.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_private/async_memcpy_dma2d.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>
#include <lvgl.h>

#include "src/core/display/dma2d_arbiter.h"
#include "src/core/firmware/firmware_version.h"
#include "src/devices/common/p4_dsi_cpu_rotate.h"
#include "src/devices/common/p4_dsi_page_slide.h"
#include "src/devices/common/p4_dsi_ui_ppa.h"
#include "src/devices/common/p4_dsi_writeback.h"
#include "src/devices/common/p4_list_rows.h"
#include "src/devices/common/p4_work_slide.h"

namespace p4_list_ring {
namespace {

using namespace p4_dsi_slide;

constexpr uintptr_t kLine = 64;       // of the CPU's cache
constexpr size_t kAlign = 128;
// What stays free of the PSRAM: an update that is sent to the panel, a camera.
constexpr size_t kReserve = 2 * 1024 * 1024;
// The next list mostly comes soon after the last.
constexpr uint32_t kKeepMs = 3000;
// One turn of the 2D-DMA, about a millisecond: LVGL's bands need it, too.
constexpr int32_t kTurnPixels = 40000;
constexpr int32_t kMostAlong = 160;   // pixels of a row in one stretch
constexpr uint32_t kBacklog = 4;
constexpr uint32_t kCopyTimeoutMs = 60;
constexpr uint32_t kTaskStack = 3072;
// Below the panel's own work, above the loop's core neighbours that idle.
constexpr UBaseType_t kTaskPriority = 4;
// The PPA turns the bands of a whole list, as it always did. The strips of a
// step are of every height, some of a few rows: with those it has stopped for
// good (issue #190), and the CPU has them ready in about a millisecond.
constexpr int32_t kPpaRows = 16;

p4_dsi_ui_ppa::Client g_ppa("List");
bool g_ppa_ready = false;

Place g_place;
ListShape g_shape;
display_slide::ListWindow g_window;
bool g_swap = false;              // LVGL's bytes are turned round (Tab5)
int32_t g_base = 0;               // the first row shown begins on a whole step
uint16_t* g_memory[kStep] = {nullptr, nullptr, nullptr, nullptr};
size_t g_bytes = 0;               // each of them
int32_t g_height = 0;             // rows of the panel's width in one
uint32_t g_over_ms = 0;
bool g_list_shown = false;

// Between the loop and the copier's task.
SemaphoreHandle_t g_lock = nullptr;
TaskHandle_t g_task = nullptr;
async_memcpy_dma2d_handle_t g_dma = nullptr;
SemaphoreHandle_t g_slots = nullptr;
volatile bool g_broken = false;
volatile bool g_copying = false;
ListPhases g_phases;
DrawnRows g_drawn;
RowFrame g_picture;
int32_t g_top = 0;                // wanted
int32_t g_stands = 0;             // on the panel, or with its next picture

// Pictures out of work pages: what changed since the last one was composed, and
// how many in a row the list was wanted at the same place.
bool g_copied = false;
p4_work_slide::Next::Changed g_changed[p4_work_slide::Next::kMostChanged];
uint32_t g_changed_count = 0;
bool g_changed_all = false;
int32_t g_asked = 0;
uint32_t g_rests = 0;
bool g_composed = false;

struct Count {
  uint32_t exact = 0, near = 0, copied = 0, ppa = 0, cpu = 0;
} g_count;

bool on() { return p4_dsi_page_slide::list_held() && g_memory[0]; }

struct Locked {
  Locked() { xSemaphoreTake(g_lock, portMAX_DELAY); }
  ~Locked() { xSemaphoreGive(g_lock); }
};

void sync(const uint16_t* first, size_t bytes, int flags) {
  const uintptr_t start = reinterpret_cast<uintptr_t>(first) & ~(kLine - 1);
  const uintptr_t end = (reinterpret_cast<uintptr_t>(first) + bytes + kLine - 1) & ~(kLine - 1);
  esp_cache_msync(reinterpret_cast<void*>(start), end - start, flags);
}

// ---- What LVGL draws -------------------------------------------------------

// The memory's rows as the panel has them: a small panel of its own.
int32_t memory_rows() { return g_shape.panel.lies ? g_shape.length : g_window.w; }
uint8_t rotation() { return g_place.flipped ? 0x02 : 0x00; }

// The engine wrote the memory: no line the CPU holds of it may stand for it.
bool engine_wrote(int32_t x, int32_t y, int32_t w, int32_t h) {
  sync(g_memory[0] + static_cast<size_t>(y) * g_place.width + x, (static_cast<size_t>(h - 1) * g_place.width + w) * sizeof(uint16_t),
       ESP_CACHE_MSYNC_FLAG_DIR_M2C | ESP_CACHE_MSYNC_FLAG_INVALIDATE | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
  return true;
}

// With the lock held: a rectangle on the panel, or of the list's memory.
void note(uint8_t page, const p4_dsi_ui_ppa::Client::PanelRect& at) {
  if (g_changed_count == p4_work_slide::Next::kMostChanged) g_changed_all = true;
  else g_changed[g_changed_count++] = {page, at.x, at.y, at.w, at.h};
}

void changed(int32_t x, int32_t row, int32_t w, int32_t rows) {
  if (!g_copied && g_shape.panel.lies) return;
  Locked locked;
  if (g_copied) note(1, p4_dsi_ui_ppa::Client::panelRect(g_place.width, memory_rows(), x, row, w, rows, rotation(), g_shape.panel.lies));
  else g_phases.changed(pixels_from(g_shape, row, rows), rows);
}

// The screen beside the window.
void beside(int32_t x, int32_t y, int32_t w, int32_t h) {
  Locked locked;
  note(0, p4_dsi_ui_ppa::Client::panelRect(g_place.width, g_place.rows, x, y, w, h, rotation(), g_shape.panel.lies));
}

// `row`: of the memory's own screen.
void cpu_write(int32_t x, int32_t row, int32_t w, int32_t h, const uint16_t* data) {
  uint16_t* const memory = g_memory[0];
  const int32_t width = g_place.width;
  const bool lies = g_shape.panel.lies;
  const auto at = p4_dsi_ui_ppa::Client::panelRect(width, memory_rows(), x, row, w, h, rotation(), lies);
  if (lies) p4_dsi_cpu_rotate::copy_into(memory, width, width, memory_rows(), x, row, w, h, data, g_place.flipped, g_swap);
  else p4_dsi_cpu_rotate::rotate_into(memory, width, at.x, at.y, w, h, data, g_place.flipped, g_swap);
  // Out of the cache altogether: the PPA and the copies' DMA work beside it.
  p4_dsi_writeback::rect(memory, width, at.x, at.y, at.w, at.h, [](const uint16_t* first, size_t bytes) {
    sync(first, bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
  });
  ++g_count.cpu;
}

bool ppa_begin(int32_t x, int32_t row, int32_t w, int32_t h, const uint16_t* data) {
  if (!g_ppa_ready || h < kPpaRows || (static_cast<size_t>(g_place.width) * memory_rows() * sizeof(uint16_t)) % kAlign) return false;
  return g_ppa.rotateBeginInto(g_memory[0], g_place.width, memory_rows(), x, row, w, h, data, rotation(), g_shape.panel.lies, g_swap) ==
         p4_dsi_ui_ppa::Result::Drawn;
}

// The window's own left edge in the memory: whole rows of the panel, or the
// window's alone.
int32_t memory_x(int32_t x) { return g_shape.panel.lies ? g_window.x + x : x; }

bool write(int32_t x, int32_t row, int32_t w, int32_t h, const uint16_t* pixels) {
  if (!on() || x < 0 || w <= 0 || h <= 0 || x + w > g_window.w || h > g_shape.length) return false;
  place_rows(g_shape, row + g_base, h, [&](int32_t to, int32_t first, int32_t rows) {
    const uint16_t* const data = pixels + static_cast<size_t>(first) * w;
    if (ppa_begin(memory_x(x), to, w, rows, data)) {
      g_ppa.rotateFinishInto(engine_wrote);
      ++g_count.ppa;
    } else {
      cpu_write(memory_x(x), to, w, rows, data);
    }
    changed(memory_x(x), to, w, rows);
  });
  return true;
}

// A band of the list's first picture runs on while LVGL draws the next one.
struct Beside {
  int32_t x = 0, row = 0, w = 0, rows = 0;
} g_beside;
bool write_beside(int32_t x, int32_t row, int32_t w, int32_t h, const uint16_t* pixels) {
  if (!on() || x < 0 || w <= 0 || h <= 0 || x + w > g_window.w || h > g_shape.length) return false;
  uint32_t parts = 0;
  int32_t to = 0;
  place_rows(g_shape, row + g_base, h, [&](int32_t at, int32_t, int32_t) {
    if (!parts++) to = at;
  });
  if (parts != 1 || !ppa_begin(memory_x(x), to, w, h, pixels)) return false;
  g_beside = {memory_x(x), to, w, h};
  ++g_count.ppa;
  return true;
}
bool written() { return g_ppa.rotateDone(); }
void finish() {
  g_ppa.rotateFinishInto(engine_wrote);
  changed(g_beside.x, g_beside.row, g_beside.w, g_beside.rows);
}

// ---- What the panel shows ----------------------------------------------------

// With the lock held: the list at its place, or as near as the copies allow.
void stand() {
  const int32_t at = nearest_top(g_shape, g_phases, g_top, g_drawn);
  if (at == INT32_MIN || (g_list_shown && at == g_stands)) return;
  const uintptr_t bases[kStep] = {reinterpret_cast<uintptr_t>(g_memory[0]), reinterpret_cast<uintptr_t>(g_memory[1]),
                                  reinterpret_cast<uintptr_t>(g_memory[2]), reinterpret_cast<uintptr_t>(g_memory[3])};
  if (!compose_list(g_picture, g_shape, g_place.screen, bases, at)) return;
  p4_dsi_page_slide::show_list(g_picture);
  g_stands = at;
  g_list_shown = true;
}

void show(int32_t top) {
  if (!on()) return;
  if (g_copied) {
    {
      Locked locked;
      g_top = top + g_base;
      if (!g_list_shown) g_stands = g_top;
      g_list_shown = true;
    }
    p4_dsi_page_slide::copy_list();
    return;
  }
  {
    Locked locked;
    // Where it stands already only the copies have to follow.
    if (!g_list_shown || g_top != top + g_base || g_stands != g_top) {
      g_top = top + g_base;
      g_drawn.show(g_top, g_shape.window(), g_shape.length);
      stand();
      g_stands == g_top ? ++g_count.exact : ++g_count.near;
    }
  }
  if (g_task && !g_shape.panel.lies) xTaskNotifyGive(g_task);
}

// The next picture for the work pages, in their task.
bool compose(p4_work_slide::Next& next) {
  if (!on()) return false;
  Locked locked;
  if (!g_list_shown) return false;
  g_rests = g_top == g_asked ? g_rests + 1 : 0;
  g_asked = g_top;
  int32_t at = g_top;
  if (!g_shape.panel.lies && g_composed && g_rests < 2) at = p4_work_pages::place_in(next.work_page, g_top, g_stands, INT32_MAX);
  if (g_composed && at == g_stands && !g_changed_count && !g_changed_all && !next.again) return false;
  compose_list_exactly(*next.frame, g_shape, g_place.screen, g_memory[0], at);
  if (g_changed_all) next.all = true;
  for (uint32_t i = 0; i < g_changed_count; ++i) next.changed[i] = g_changed[i];
  next.changed_count = g_changed_count;
  g_changed_count = 0;
  g_changed_all = false;
  g_stands = at;
  g_composed = true;
  at == g_top ? ++g_count.exact : ++g_count.near;
  return true;
}

// Nothing is copied any more of the rows an older picture had.
bool copies_taken() {
  Locked locked;
  return g_composed && g_asked == g_top && !p4_work_slide::busy();
}

// ---- The copies ----------------------------------------------------------------

bool IRAM_ATTR copied(async_memcpy_dma2d_handle_t, async_memcpy_dma2d_event_data_t*, void*) {
  BaseType_t woken = pdFALSE;
  xSemaphoreGiveFromISR(g_slots, &woken);
  return woken == pdTRUE;
}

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

// Some pixels of every row of the memory, as many pixels further to the front
// as the copy is further on.
bool copy(const ListPhases::Stretch& stretch) {
  const int32_t most = kTurnPixels / stretch.pixels;
  for (int32_t row = 0; row < g_window.w; row += most) {
    if (!on()) return false;
    if (!dma2d_arbiter::lock(kCopyTimeoutMs)) return false;
    async_memcpy_dma2d_trans_desc_t job = {};
    job.src_buffer = g_memory[0];
    job.dst_buffer = g_memory[stretch.phase];
    job.src_stride = job.dst_stride = static_cast<uint32_t>(g_place.width);
    job.src_height = job.dst_height = static_cast<uint32_t>(g_height);
    job.src_x = static_cast<uint32_t>(stretch.from);
    job.dst_x = static_cast<uint32_t>(stretch.from - stretch.phase);
    job.src_y = job.dst_y = static_cast<uint32_t>(row);
    job.copy_width = static_cast<uint32_t>(stretch.pixels);
    job.copy_height = static_cast<uint32_t>(g_window.w - row < most ? g_window.w - row : most);
    job.pixel_format = ESP_COLOR_FOURCC_RGB16;
    bool started = xSemaphoreTake(g_slots, pdMS_TO_TICKS(kCopyTimeoutMs)) == pdTRUE;
    if (started && esp_async_memcpy_dma2d(g_dma, &job, copied, nullptr) != ESP_OK) {
      xSemaphoreGive(g_slots);
      started = false;
    }
    if (!all_back()) return false;
    dma2d_arbiter::hand_over();
    if (!started) return false;
  }
  return true;
}

void task(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    while (!g_broken && on()) {
      ListPhases::Stretch stretch;
      {
        Locked locked;
        if (!g_list_shown || !g_phases.next(g_shape, g_top, kMostAlong, stretch)) break;
        g_copying = true;
      }
      const bool well = copy(stretch);
      {
        Locked locked;
        g_phases.copied(well);
        ++g_count.copied;
        // The very place may be possible now.
        if (well && on() && g_stands != g_top) stand();
        g_copying = false;
      }
      if (!well) break;
    }
  }
}

bool make_copier() {
  if (g_task) return !g_broken;
  if (!g_slots) g_slots = xSemaphoreCreateCounting(kBacklog, kBacklog);
  async_memcpy_dma2d_config_t config = {};
  config.backlog = kBacklog;
  config.dma_burst_size = 128;
  if (!g_slots || (!g_dma && esp_async_memcpy_install_dma2d(&config, &g_dma) != ESP_OK)) {
    g_dma = nullptr;
    return false;
  }
  return xTaskCreatePinnedToCore(task, "list_copy", kTaskStack, nullptr, kTaskPriority, &g_task, 0) == pdPASS;
}

// ---- Its memory ----------------------------------------------------------------

void free_memory() {
  for (uint16_t*& memory : g_memory) {
    heap_caps_free(memory);
    memory = nullptr;
  }
  g_bytes = 0;
}

// Nothing of it is in the CPU's cache: the DMA and the CPU write it in turns.
uint16_t* take(size_t bytes) {
  if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < bytes + kReserve) return nullptr;
  auto* memory = static_cast<uint16_t*>(heap_caps_aligned_alloc(kAlign, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (memory) sync(memory, bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE | ESP_CACHE_MSYNC_FLAG_TYPE_DATA);
  return memory;
}

// The copy that lies two pixels further on first: with it alone every step is
// two pixels.
int32_t take_memory(size_t bytes, bool copies) {
  static constexpr int32_t kOrder[] = {2, 1, 3};
  if (g_bytes != bytes) free_memory();
  if (!g_memory[0]) g_memory[0] = take(bytes);
  if (!g_memory[0]) return -1;
  g_bytes = bytes;
  int32_t count = 0;
  for (const int32_t phase : kOrder) {
    if (!copies) break;
    if (!g_memory[phase]) g_memory[phase] = take(bytes);
    if (!g_memory[phase]) break;
    ++count;
  }
  return count;
}

}  // namespace

bool begin(const Place& place, const display_slide::ListWindow& wanted) {
  if (g_broken || !place.screen || !p4_dsi_page_slide::lists_ready(place.lies) || !p4_dsi_page_slide::idle()) return false;
  if (!g_lock) g_lock = xSemaphoreCreateMutex();
  if (!g_lock) return false;
  // The last list's copy that is still under way.
  for (const uint32_t since = millis(); g_copying && millis() - since < 2 * kCopyTimeoutMs;) delay(1);
  if (g_copying) return false;
  display_slide::ListWindow window = wanted;
  const int32_t screen_w = place.lies ? place.width : place.rows;
  // Whole rows are one piece each for the panel.
  if (place.lies && window.alone) {
    window.x = 0;
    window.w = screen_w;
  }
  ListShape shape;
  shape.panel.width = place.width;
  shape.panel.rows = place.rows;
  shape.panel.lies = place.lies;
  shape.panel.flipped = place.flipped;
  // The window on the panel.
  const auto at = p4_dsi_ui_ppa::Client::panelRect(place.width, place.rows, window.x, window.y, window.w, window.h, place.flipped ? 0x02 : 0x00,
                                                   place.lies);
  shape.first_row = at.y;
  shape.rows = at.h;
  shape.from = at.x;
  shape.pixels = at.w;
  shape.length = place.lies ? list_ring::rows_for(window.h) : length_along(place.width);
  const bool copied = p4_dsi_page_slide::lists_copied();
  if (at.x % kStep || at.w % kStep || at.x < 0 || at.y < 0 || at.x + at.w > place.width || at.y + at.h > place.rows ||
      shape.length < window.h + 32) {
    return false;
  }
  if (!g_ppa_ready) {
    g_ppa.init();
    g_ppa_ready = true;
  }
  const int32_t height = place.lies ? shape.length : window.w;
  const size_t bytes = (static_cast<size_t>(place.width) * height * sizeof(uint16_t) + kAlign - 1) / kAlign * kAlign;
  const int32_t copies = take_memory(bytes, !copied && !place.lies && make_copier());
  if (copies < 0) return false;
  {
    Locked locked;
    g_place = place;
    g_window = window;
    g_shape = shape;
    g_height = height;
    g_swap = lv_display_get_color_format(lv_display_get_default()) == LV_COLOR_FORMAT_RGB565_SWAPPED;
    g_phases.begin(shape.length, copies);
    // The first picture needs none of the copies.
    g_base = 0;
    while (!place.lies && phase_of(shape, g_base)) ++g_base;
    g_drawn = {g_base, g_base};
    g_top = g_stands = g_base;
    g_list_shown = false;
    g_copied = copied;
    g_changed_count = 0;
    g_changed_all = g_composed = false;
    g_asked = g_base;
    g_rests = 0;
    g_count = Count();
    g_picture.count = 0;
    add_piece(add_band(g_picture, place.rows), reinterpret_cast<uintptr_t>(place.screen), place.width);
  }
  if (!p4_dsi_page_slide::begin_list(place.screen, place.lies, g_picture, {g_memory[0], height, !place.lies, compose})) return false;
  display_slide::ListRing ring;
  ring.window = window;
  ring.rows = shape.length;
  ring.write = write;
  ring.write_beside = write_beside;
  ring.written = written;
  ring.finish = finish;
  ring.show = show;
  ring.taken = copied ? copies_taken : p4_dsi_page_slide::list_taken;
  ring.alive = p4_dsi_page_slide::list_held;
  if (copied) ring.beside = beside;
  // Otherwise the interrupt at a picture's end puts the next one together.
  if (copied) ring.early_us = p4_work_slide::early_us;
  display_slide::hold(ring);
  g_over_ms = 0;
  return true;
}

void service() {
  if (!g_memory[0]) return;
  if (!p4_dsi_page_slide::idle() || g_copying || g_broken) {
    g_over_ms = 0;
    return;
  }
  if (!g_over_ms) {
    g_over_ms = millis() | 1U;
#if defined(HOMETILES_BETA_BUILD) || defined(HOMETILES_TEST_BUILD)
    if (g_count.exact + g_count.near > 8) {
      const p4_dsi_page_slide::Report panel = p4_dsi_page_slide::report();
      if (g_copied) {
        const p4_work_slide::Report made = p4_work_slide::report();
        Serial.printf("[List/P4] Work pages: %lu pictures made, %lu us each, longest %lu us, %lu shown twice\n", static_cast<unsigned long>(made.made),
                      static_cast<unsigned long>(made.average_us), static_cast<unsigned long>(made.longest_us), static_cast<unsigned long>(made.repeated));
      }
      Serial.printf("[List/P4] %lu pictures, longest %lu us, late %lu; %lu frames in place, %lu beside it, %lu copies, %lu by the PPA, %lu by the CPU, "
                    "%u KB free\n",
                    static_cast<unsigned long>(panel.pictures), static_cast<unsigned long>(panel.longest_us), static_cast<unsigned long>(panel.late),
                    static_cast<unsigned long>(g_count.exact), static_cast<unsigned long>(g_count.near), static_cast<unsigned long>(g_count.copied),
                    static_cast<unsigned long>(g_count.ppa), static_cast<unsigned long>(g_count.cpu),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    }
#endif
    return;
  }
  if (millis() - g_over_ms >= kKeepMs) free_memory();
}

}  // namespace p4_list_ring

#endif  // CONFIG_IDF_TARGET_ESP32P4
