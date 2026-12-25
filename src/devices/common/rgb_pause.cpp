#include "src/devices/common/rgb_pause.h"

#if defined(CONFIG_IDF_TARGET_ESP32S3)

#include <esp_attr.h>
#include <esp_flash.h>
#include <esp_flash_chips/esp_flash_types.h>

// ESP-IDF's flash driver asks its environment before it writes or erases
// anything whether that place is allowed (esp_flash_types.h, region_protected;
// not before it reads), and tells it after every operation that the caches are
// back (end). Both are taken over here for the main flash, and do nothing but
// what they did as long as no paced write is under way.
namespace rgb_pause {
namespace {

// A few pieces go into one pause: 512 bytes of a file take about a
// millisecond, a whole frame between each of them 24. An erase takes as long as
// it takes (about 45 ms) and ends its pause.
constexpr uint32_t kMostUs = 8000;

DRAM_ATTR esp_flash_os_functions_t g_own;       // the driver's
DRAM_ATTR esp_flash_os_functions_t g_instead;   // with these two
bool g_taken_over = false;
volatile TaskHandle_t g_writer = nullptr;       // whose writes are paced
bool g_went = false;                            // a pause is not checked yet
bool g_failed = false;
uint32_t g_started_us = 0;
Paced g_paced;

void go_on() {
  const uint32_t stood_us = go();
  g_went = true;
  ++g_paced.pauses;
  g_paced.stood_us += stood_us;
  if (stood_us > g_paced.longest_us) g_paced.longest_us = stood_us;
}

void piece_begins() {
  if (g_failed) return;
  if (g_standing) {
    if (now_us() - g_since_us < kMostUs) return;
    go_on();
  }
  bool seen = false;
  if (g_went) {
    g_went = false;
    if (!went_well(seen)) {
      g_failed = true;
      return;
    }
  }
  if (!stand(seen)) g_failed = true;
}

void operation_ended() {
  if (g_standing && now_us() - g_since_us >= kMostUs) go_on();
}

esp_err_t before_write(void* arg, size_t start, size_t size) {
  if (g_writer == xTaskGetCurrentTaskHandle()) piece_begins();
  return g_own.region_protected ? g_own.region_protected(arg, start, size) : ESP_OK;
}

// Called with the caches still off.
esp_err_t IRAM_ATTR after_operation(void* arg) {
  const esp_err_t result = g_own.end(arg);
  if (g_writer == xTaskGetCurrentTaskHandle()) operation_ended();
  return result;
}

bool take_over() {
  if (g_taken_over) return true;
  if (!esp_flash_default_chip || !esp_flash_default_chip->os_func || !esp_flash_default_chip->os_func->end) return false;
  g_own = *esp_flash_default_chip->os_func;
  g_instead = g_own;
  g_instead.region_protected = before_write;
  g_instead.end = after_operation;
  esp_flash_default_chip->os_func = &g_instead;
  g_taken_over = true;
  return true;
}

}  // namespace

bool pace_begin() {
  if (g_writer || !possible() || !take_over()) return false;
  g_paced = Paced();
  g_went = false;
  g_failed = false;
  g_started_us = now_us();
  g_writer = xTaskGetCurrentTaskHandle();
  return true;
}

bool pace_end(Paced& paced) {
  g_writer = nullptr;
  if (g_standing) go_on();
  bool seen = false;
  const bool well = !g_failed && (!g_went || went_well(seen));
  g_went = false;
  if (!well) give_up();
  g_paced.took_ms = (now_us() - g_started_us) / 1000U;
  paced = g_paced;
  return well;
}

}  // namespace rgb_pause

#endif  // CONFIG_IDF_TARGET_ESP32S3
