#include "src/devices/common/rgb_bounce_slide.h"

#if defined(DEVICE_PAGE_SLIDE) && defined(CONFIG_IDF_TARGET_ESP32S3)

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_memory_utils.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <string.h>

#include "src/devices/common/interrupt_time.h"
#include "src/devices/common/p4_dsi_slide_rows.h"
#include "src/devices/common/rgb_bounce_driver.h"
#include "src/devices/common/rgb_bounce_list.h"
#include "src/devices/common/slide_start.h"
#include "src/ui/navigation/page_slide_motion.h"

namespace rgb_bounce_slide {
namespace {

// The task has the time one bounce buffer lasts, about a millisecond, between
// the end of a picture's copy and the next one's first rows.
constexpr UBaseType_t kTaskPriority = 20;
constexpr uint32_t kTaskStack = 3072;
// Side to side a page moves by whole words, which the CPU copies fastest.
constexpr int32_t kStep = 2;

Config g_config;
bool g_ready = false;
rgb_bounce_driver::Place g_driver;
p4_dsi_slide::Panel g_panel;
PageWay g_way = PageWay::FromRight;
const uint16_t* g_from = nullptr;
const uint16_t* g_to = nullptr;
page_slide::Motion g_motion;
int32_t g_length = 0;
bool g_opened = false;
bool g_forward = false;
portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;

// The interrupt's: the picture it copies and the one the task makes.
DRAM_ATTR p4_dsi_slide::RowFrame g_frames[2];
DRAM_ATTR volatile uint8_t g_in_use = 0;
DRAM_ATTR volatile bool g_fresh = false;
DRAM_ATTR volatile bool g_active = false;
DRAM_ATTR volatile bool g_giving_back = false;
DRAM_ATTR bool (*g_list)(p4_dsi_slide::RowFrame& next) = nullptr;  // a list instead of a page
DRAM_ATTR volatile uint32_t* g_count = nullptr;
DRAM_ATTR TaskHandle_t g_task = nullptr;
DRAM_ATTR uint32_t g_width = 0;
DRAM_ATTR uint32_t g_row_bytes = 0;
DRAM_ATTR volatile uint32_t g_frame_us = 0;
DRAM_ATTR volatile uint32_t g_pictures = 0;
DRAM_ATTR volatile uint32_t g_longest_us = 0;
DRAM_ATTR volatile uint32_t g_late = 0;

uint32_t now_us() { return static_cast<uint32_t>(esp_timer_get_time()); }

void compose(p4_dsi_slide::RowFrame& frame, int32_t place) {
  // The head turns to the new page's when that one will stay, or is mostly in.
  const bool new_head = g_opened && (g_forward || place * 2 > g_length);
  p4_dsi_slide::compose_rows(frame, g_panel, g_way, place, g_from, g_to, new_head ? g_to : g_from, p4_dsi_slide::Moving());
}

void task(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    if (!g_active || g_fresh) continue;
    if (g_list) {
      if (!g_list(g_frames[g_in_use ^ 1U])) continue;
      __sync_synchronize();
      g_fresh = true;
      continue;
    }
    portENTER_CRITICAL(&g_lock);
    const int32_t place = g_motion.next(now_us());
    portEXIT_CRITICAL(&g_lock);
    compose(g_frames[g_in_use ^ 1U], place);
    __sync_synchronize();
    g_fresh = true;
  }
}

void report(uint32_t& pictures, uint32_t& longest_us, uint32_t& late) {
  pictures = g_pictures;
  longest_us = g_longest_us;
  late = g_late;
}

}  // namespace

bool init(const Config& config) {
  g_config = config;
  g_ready = false;
  const size_t row_bytes = static_cast<size_t>(config.width) * sizeof(uint16_t);
  if (!config.panel || !row_bytes || config.height <= 0 || !config.bounce_bytes || config.bounce_bytes % row_bytes) return false;
  rgb_bounce_driver::Known known;
  known.framebuffers[0] = reinterpret_cast<uintptr_t>(config.framebuffers[0]);
  known.framebuffers[1] = reinterpret_cast<uintptr_t>(config.framebuffers[1]);
  known.frame_bytes = row_bytes * static_cast<size_t>(config.height);
  known.bounce_bytes = config.bounce_bytes;
  known.burst_bytes = config.burst_bytes;
  const auto internal = [](uint32_t word) { return esp_ptr_internal(reinterpret_cast<const void*>(word)); };
  if (!rgb_bounce_driver::find(config.panel, known, internal, g_driver)) {
    Serial.println("[Slide/S3] Off: the driver's framebuffers are not where this ESP-IDF keeps them");
    return false;
  }
  if (!g_task) xTaskCreatePinnedToCore(task, "page_slide", kTaskStack, nullptr, kTaskPriority, &g_task, 0);
  if (!g_task) return false;
  g_count = g_driver.count;
  g_width = static_cast<uint32_t>(config.width);
  g_row_bytes = static_cast<uint32_t>(row_bytes);
  g_ready = true;
  Serial.printf("[Slide/S3] Ready: the rows of two pages through the bounce buffers, %u rows each\n",
                static_cast<unsigned>(config.bounce_bytes / row_bytes));
  return true;
}

bool ready() { return g_ready && !g_active; }

namespace {
void run() {
  g_pictures = 0;
  g_longest_us = 0;
  g_late = 0;
  g_giving_back = false;
  g_fresh = false;
  __sync_synchronize();
  g_active = true;
  *g_count = 0;
}
}  // namespace

bool begin_list(const p4_dsi_slide::RowFrame& first, bool (*compose)(p4_dsi_slide::RowFrame& next)) {
  if (!ready() || !compose || !first.count) return false;
  g_list = compose;
  g_opened = false;
  g_forward = false;
  g_frames[g_in_use] = first;
  run();
  return true;
}
bool list_taken() { return !g_fresh; }
bool active() { return g_active; }

bool begin(const Start& start) {
  if (!ready()) return false;
  if (const display_slide::ListWindow* window = display_slide::list_window()) {
    rgb_bounce_list::Place place;
    place.screen = g_config.framebuffers[start.from & 1U];
    place.width = g_config.width;
    place.rows = g_config.height;
    place.lies = start.lies;
    place.flipped = start.flipped;
    return rgb_bounce_list::begin(place, *window);
  }
  g_list = nullptr;
  g_panel = p4_dsi_slide::Panel();
  g_panel.width = g_config.width;
  g_panel.rows = g_config.height;
  g_panel.lies = start.lies;
  g_panel.flipped = start.flipped;
  g_panel.step = kStep;
  g_panel.head = slide_start::head_of(start.lies, start.head);
  uint16_t* const shown = g_config.framebuffers[start.from & 1U];
  uint16_t* const incoming = g_config.framebuffers[(start.from ^ 1U) & 1U];
  // The CPU reads what it wrote through the same cache: nothing to hand over.
  if (!slide_start::paint(g_panel, start.way, g_panel.head, start.strip, start.background, start.edge, incoming, shown,
                          [](const uint16_t*, const card_grow::Rect&) { return true; })) {
    return false;
  }
  g_from = shown;
  g_to = incoming;
  g_way = start.way;
  g_length = p4_dsi_slide::way_length(g_panel, start.way);
  g_opened = false;
  g_forward = false;
  portENTER_CRITICAL(&g_lock);
  g_motion.begin(g_length, start.strip, page_slide::kAtTheFinger);
  portEXIT_CRITICAL(&g_lock);
  // The rest of the picture under way is the old page, wherever it is.
  compose(g_frames[g_in_use], 0);
  run();
  return true;
}

void open() {
  portENTER_CRITICAL(&g_lock);
  g_motion.open();
  portEXIT_CRITICAL(&g_lock);
  g_opened = true;
}

void follow(int32_t distance, uint32_t us, bool alone) {
  portENTER_CRITICAL(&g_lock);
  if (alone) g_motion.go(distance, us);
  else g_motion.follow(distance, us);
  portEXIT_CRITICAL(&g_lock);
}

void settle(bool forward, int32_t speed) {
  portENTER_CRITICAL(&g_lock);
  g_motion.settle(forward, speed, now_us());
  portEXIT_CRITICAL(&g_lock);
  g_forward = forward;
}

bool settled() {
  if (!g_active || since_us(g_frame_us) > 200000U) return true;
  portENTER_CRITICAL(&g_lock);
  const bool done = g_motion.settled();
  portEXIT_CRITICAL(&g_lock);
  return done;
}

void end(uint8_t shown) {
  if (!g_active) return;
  // The driver takes the framebuffer over where a picture ends, and only then
  // copies by itself again: earlier it would show the rest of the old one.
  *g_driver.shown = shown & 1U;
  __sync_synchronize();
  g_giving_back = true;
  for (const uint32_t started = millis(); g_giving_back && millis() - started < 100;) delay(1);
  if (g_giving_back) {
    g_giving_back = false;
    *g_count = rgb_bounce_driver::kFramebuffers;
    g_active = false;
    Serial.println("[Slide/S3] The panel's pictures stopped, the driver goes on by itself");
  }
}

bool IRAM_ATTR fill(void* buffer, int first_pixel, int bytes) {
  if (first_pixel == 0) {
    if (g_fresh) {
      g_in_use = g_in_use ^ 1U;
      __sync_synchronize();
      g_fresh = false;
    } else if (g_pictures > 1 && !g_list) {  // a list may well stand still
      g_late = g_late + 1;
    }
  }
  const p4_dsi_slide::RowFrame& frame = g_frames[g_in_use];
  auto* out = static_cast<uint8_t*>(buffer);
  int32_t row = static_cast<int32_t>(static_cast<uint32_t>(first_pixel) / g_width);
  const int32_t end = row + static_cast<int32_t>(static_cast<uint32_t>(bytes) / g_row_bytes);
  uint32_t band = 0;
  for (; row < end; ++row) {
    while (band + 1 < frame.count && row >= frame.bands[band].end) ++band;
    const p4_dsi_slide::Band& pieces = frame.bands[band];
    for (uint32_t i = 0; i < pieces.count; ++i) {
      memcpy(out, reinterpret_cast<const void*>(pieces.pieces[i].base + static_cast<uintptr_t>(row) * g_row_bytes), pieces.pieces[i].bytes);
      out += pieces.pieces[i].bytes;
    }
  }
  return false;
}

bool IRAM_ATTR frame_done() {
  const uint32_t now = static_cast<uint32_t>(esp_timer_get_time());
  const uint32_t period_us = now - g_frame_us;
  g_frame_us = now;
  if (!g_active) return false;
  if (g_pictures && period_us > g_longest_us) g_longest_us = period_us;
  g_pictures = g_pictures + 1;
  if (g_giving_back) {
    // The driver has just taken the framebuffer it shows from here on.
    *g_count = rgb_bounce_driver::kFramebuffers;
    g_active = false;
    g_giving_back = false;
    return false;
  }
  BaseType_t woken = pdFALSE;
  if (g_task) vTaskNotifyGiveFromISR(g_task, &woken);
  return woken == pdTRUE;
}

display_slide::Engine engine(bool (*ready)(PageWay),
                             bool (*begin)(PageWay, int32_t head, int32_t strip, uint16_t background, uint16_t edge),
                             void (*end)(bool forward), bool (*active)()) {
  return {ready, begin, follow, open, settle, settled, end, active, report, rgb_bounce_list::service, nullptr, true};
}

}  // namespace rgb_bounce_slide

#endif  // DEVICE_PAGE_SLIDE && CONFIG_IDF_TARGET_ESP32S3
