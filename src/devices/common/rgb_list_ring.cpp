#include "src/devices/common/rgb_list_ring.h"

#if defined(DEVICE_PAGE_SLIDE) && (defined(CONFIG_IDF_TARGET_ESP32S3) || defined(CONFIG_IDF_TARGET_ESP32S31))

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string.h>
#if defined(CONFIG_IDF_TARGET_ESP32S3)
#include <rom/cache.h>
#else
#include <esp_cache.h>
#endif

#include "src/core/firmware/firmware_version.h"
#include "src/devices/common/list_ring.h"
#include "src/devices/common/rgb_page_slide.h"
#include "src/devices/common/turned_copy.h"

namespace rgb_list_ring {
namespace {

constexpr size_t kAlign = 64;
// What stays free of the PSRAM: 2 to 3 MB are free on an S3 with 8, and the
// screensaver and pictures take some hundred KB at a time.
constexpr size_t kReserve = 1024 * 1024;
// The next list mostly comes soon after the last.
constexpr uint32_t kKeepMs = 3000;

Place g_place;
display_slide::ListWindow g_window;
uint16_t* g_memory = nullptr;
size_t g_bytes = 0;
int32_t g_length = 0;
uint32_t g_over_ms = 0;
bool g_ran = false;  // since the last report

bool on() { return g_memory && rgb_page_slide::active(); }

// What the CPU wrote, for the panel's DMA.
void write_back(const uint16_t* first, size_t bytes) {
#if defined(CONFIG_IDF_TARGET_ESP32S3)
  Cache_WriteBack_Addr(reinterpret_cast<uint32_t>(first), static_cast<uint32_t>(bytes));
#else
  esp_cache_msync(const_cast<uint16_t*>(first), bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
#endif
}

bool write(int32_t x, int32_t row, int32_t w, int32_t h, const uint16_t* pixels) {
  if (!on() || x < 0 || w <= 0 || h <= 0 || x + w > g_window.w || h > g_length) return false;
  const int32_t width = g_place.width;
  list_ring::stretches(row, h, g_length, [&](int32_t to, int32_t first, int32_t rows) {
    const uint16_t* data = pixels + static_cast<size_t>(first) * w;
    // The memory lies as the panel does: turned by 180 degrees its last row is
    // the list's first.
    uint16_t* const top = g_memory + static_cast<size_t>(g_place.flipped ? g_length - to - rows : to) * width;
    if (g_place.flipped) {
      turned_copy::copy_180(top + static_cast<size_t>(rows) * width - 1 - (g_window.x + x), width, data, w, rows);
    } else {
      for (int32_t r = 0; r < rows; ++r, data += w) memcpy(top + static_cast<size_t>(r) * width + g_window.x + x, data, static_cast<size_t>(w) * sizeof(uint16_t));
    }
    write_back(top, static_cast<size_t>(rows) * width * sizeof(uint16_t));
  });
  return true;
}

void free_memory() {
  heap_caps_free(g_memory);
  g_memory = nullptr;
  g_bytes = 0;
}

}  // namespace

bool begin(const Place& place, const display_slide::ListWindow& wanted) {
  // The panel's lists of the last slide may still read its memory.
  for (const uint32_t since = millis(); !rgb_page_slide::left();) {
    if (millis() - since > 60) return false;
    delay(1);
  }
  g_window = wanted;
  // Whole rows: some of them are one piece for the panel.
  if (g_window.alone) {
    g_window.x = 0;
    g_window.w = place.width;
  }
  g_place = place;
  // With fewer rows a quick flick waits for the panel now and then.
  const int32_t lengths[] = {list_ring::rows_for(g_window.h), (g_window.h + 72) / 8 * 8};
  for (const int32_t length : lengths) {
    const size_t bytes = (static_cast<size_t>(place.width) * length * sizeof(uint16_t) + kAlign - 1) / kAlign * kAlign;
    if (g_bytes != bytes) {
      free_memory();
      if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < bytes + kReserve) continue;
      g_memory = static_cast<uint16_t*>(heap_caps_aligned_alloc(kAlign, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
      if (!g_memory) continue;
      g_bytes = bytes;
    }
    g_length = length;
    break;
  }
  if (!g_memory) return false;
  rgb_page_slide::ListStart start;
  start.from = place.from;
  start.flipped = place.flipped;
  start.memory = reinterpret_cast<const uint8_t*>(g_memory);
  start.length = g_length;
  start.x = g_window.x;
  start.y = g_window.y;
  start.w = g_window.w;
  start.h = g_window.h;
  if (!rgb_page_slide::begin_list(start)) return false;
  display_slide::ListRing ring;
  ring.window = g_window;
  ring.rows = g_length;
  ring.write = write;
  ring.show = rgb_page_slide::show_list;
  ring.taken = rgb_page_slide::list_taken;
  ring.early_us = [] { return rgb_page_slide::kPreparedUs; };
  display_slide::hold(ring);
  g_over_ms = 0;
  g_ran = true;
  return true;
}

void service() {
  if (!g_memory) return;
  if (rgb_page_slide::active() || !rgb_page_slide::left()) {
    g_over_ms = 0;
    return;
  }
  if (!g_over_ms) {
    g_over_ms = millis() | 1U;
#if defined(HOMETILES_BETA_BUILD) || defined(HOMETILES_TEST_BUILD)
    const rgb_page_slide::Report panel = rgb_page_slide::report();
    if (g_ran && panel.pictures > 8) {
      Serial.printf("[List/RGB] %lu pictures, longest %lu us, late %lu, memory of %ld rows, %u KB free\n",
                    static_cast<unsigned long>(panel.pictures), static_cast<unsigned long>(panel.longest_us), static_cast<unsigned long>(panel.late),
                    static_cast<long>(g_length), static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
    }
#endif
    g_ran = false;
    return;
  }
  if (millis() - g_over_ms >= kKeepMs) free_memory();
}

}  // namespace rgb_list_ring

#endif  // DEVICE_PAGE_SLIDE on an S3 or S31
