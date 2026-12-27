#include "src/devices/common/rgb_bounce_list.h"

#if defined(DEVICE_PAGE_SLIDE) && defined(CONFIG_IDF_TARGET_ESP32S3)

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>

#include "src/core/firmware/firmware_version.h"
#include "src/devices/common/p4_dsi_cpu_rotate.h"
#include "src/devices/common/p4_list_rows.h"
#include "src/devices/common/rgb_bounce_slide.h"

namespace rgb_bounce_list {
namespace {

using namespace p4_dsi_slide;

constexpr size_t kAlign = 64;
// As on the other S3 panels (rgb_list_ring.cpp).
constexpr size_t kReserve = 1024 * 1024;
constexpr uint32_t kKeepMs = 3000;
// From the moment the task is woken until the first rows are asked for.
constexpr uint32_t kEarlyUs = 1500;

ListShape g_shape;
Panel g_mine;  // the memory: a small panel of its own that lies as the panel does
display_slide::ListWindow g_window;
const uint16_t* g_screen = nullptr;
uint16_t* g_memory = nullptr;
size_t g_bytes = 0;
uint32_t g_over_ms = 0;
bool g_ran = false;  // since the last report

portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
int32_t g_top = 0;        // wanted
bool g_wanted = false;    // and not composed yet
bool g_list_shown = false;

bool on() { return g_memory && rgb_bounce_slide::active(); }

// The CPU reads what it wrote through the same cache: nothing to hand over.
bool write(int32_t x, int32_t row, int32_t w, int32_t h, const uint16_t* pixels) {
  if (!on() || x < 0 || w <= 0 || h <= 0 || x + w > g_window.w || h > g_shape.length) return false;
  const int32_t at_x = g_mine.lies ? g_window.x + x : x;
  place_rows(g_shape, row, h, [&](int32_t to, int32_t first, int32_t rows) {
    const uint16_t* const data = pixels + static_cast<size_t>(first) * w;
    if (g_mine.lies) {
      p4_dsi_cpu_rotate::copy_into(g_memory, g_mine.width, g_mine.width, g_mine.rows, at_x, to, w, rows, data, g_mine.flipped);
      return;
    }
    const card_grow::Rect at = panel_rect(g_mine, {at_x, to, w, rows});
    p4_dsi_cpu_rotate::rotate_into(g_memory, g_mine.width, at.x, at.y, w, rows, data, g_mine.flipped);
  });
  return true;
}

// In the panel's task.
bool compose(RowFrame& next) {
  portENTER_CRITICAL(&g_lock);
  const int32_t top = g_top;
  const bool wanted = g_wanted;
  g_wanted = false;
  portEXIT_CRITICAL(&g_lock);
  if (!wanted) return false;
  compose_list_exactly(next, g_shape, g_screen, g_memory, top);
  return true;
}

void show(int32_t top) {
  // What changed in it lies in the memory the rows are copied from.
  if (g_list_shown && g_top == top) return;
  portENTER_CRITICAL(&g_lock);
  g_top = top;
  g_wanted = true;
  g_list_shown = true;
  portEXIT_CRITICAL(&g_lock);
}

bool taken() { return !g_wanted && rgb_bounce_slide::list_taken(); }

void free_memory() {
  heap_caps_free(g_memory);
  g_memory = nullptr;
  g_bytes = 0;
}

}  // namespace

bool begin(const Place& place, const display_slide::ListWindow& wanted) {
  if (!place.screen) return false;
  g_window = wanted;
  // Whole rows: one place to copy them from.
  if (place.lies && g_window.alone) {
    g_window.x = 0;
    g_window.w = place.width;
  }
  ListShape shape;
  shape.panel.width = place.width;
  shape.panel.rows = place.rows;
  shape.panel.lies = place.lies;
  shape.panel.flipped = place.flipped;
  const card_grow::Rect at = panel_rect(shape.panel, {g_window.x, g_window.y, g_window.w, g_window.h});
  shape.first_row = at.y;
  shape.rows = at.h;
  shape.from = at.x;
  shape.pixels = at.w;
  if (at.x < 0 || at.y < 0 || at.x + at.w > place.width || at.y + at.h > place.rows) return false;
  // Along the panel's rows it holds what fits into one. Otherwise with fewer
  // rows, where memory is short, a quick flick waits for the panel now and then.
  const int32_t lengths[] = {place.lies ? list_ring::rows_for(g_window.h) : length_along(place.width),
                             place.lies ? (g_window.h + 72) / 8 * 8 : 0};
  shape.length = 0;
  for (const int32_t length : lengths) {
    if (length < g_window.h + 32) continue;
    const int32_t rows = place.lies ? length : g_window.w;
    const size_t bytes = (static_cast<size_t>(place.width) * rows * sizeof(uint16_t) + kAlign - 1) / kAlign * kAlign;
    if (g_bytes != bytes) {
      free_memory();
      if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < bytes + kReserve) continue;
      g_memory = static_cast<uint16_t*>(heap_caps_aligned_alloc(kAlign, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      if (!g_memory) continue;
      g_bytes = bytes;
    }
    shape.length = length;
    g_mine = shape.panel;
    g_mine.rows = rows;
    break;
  }
  if (!shape.length) return false;
  g_shape = shape;
  g_screen = place.screen;
  g_top = 0;
  g_wanted = g_list_shown = false;
  RowFrame screen;
  compose_whole(screen, shape.panel, place.screen);
  if (!rgb_bounce_slide::begin_list(screen, compose)) return false;
  display_slide::ListRing ring;
  ring.window = g_window;
  ring.rows = shape.length;
  ring.write = write;
  ring.show = show;
  ring.taken = taken;
  ring.alive = rgb_bounce_slide::active;
  ring.early_us = [] { return kEarlyUs; };
  display_slide::hold(ring);
  g_over_ms = 0;
  g_ran = true;
  return true;
}

void service() {
  if (!g_memory) return;
  // After end() nothing of it is copied any more: that waits for the picture's end.
  if (rgb_bounce_slide::active()) {
    g_over_ms = 0;
    return;
  }
  if (!g_over_ms) {
    g_over_ms = millis() | 1U;
#if defined(HOMETILES_BETA_BUILD) || defined(HOMETILES_TEST_BUILD)
    if (g_ran) {
      Serial.printf("[List/RGB] Behind bounce buffers, memory of %ld rows, %u KB free\n", static_cast<long>(g_shape.length),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    }
#endif
    g_ran = false;
    return;
  }
  if (millis() - g_over_ms >= kKeepMs) free_memory();
}

}  // namespace rgb_bounce_list

#endif  // DEVICE_PAGE_SLIDE && CONFIG_IDF_TARGET_ESP32S3
