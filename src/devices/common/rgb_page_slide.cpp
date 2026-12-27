#include "src/devices/common/rgb_page_slide.h"

#if defined(DEVICE_PAGE_SLIDE) && (defined(CONFIG_IDF_TARGET_ESP32S3) || defined(CONFIG_IDF_TARGET_ESP32S31))

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

#include "src/core/firmware/firmware_version.h"
#include "src/devices/common/interrupt_time.h"
#include "src/devices/common/rgb_panel_dma.h"
#include "src/devices/common/rgb_slide_lists.h"
#include "src/ui/navigation/page_slide_motion.h"

namespace rgb_page_slide {
namespace {

// The next picture's list is made this long before the one that is being sent
// ends: the later, the newer the finger's place. Nothing is changed in the
// last 3 ms, there the DMA already reads where the list leads.
constexpr uint32_t kPrepareBeforeEndUs = 6500;
constexpr uint32_t kHandsOffUs = 3000;
constexpr UBaseType_t kTaskPriority = 20;
constexpr uint32_t kTaskStack = 3072;
#if defined(CONFIG_IDF_TARGET_ESP32S31)
#define RGB_SLIDE_LOG "[Slide/S31] "
#else
#define RGB_SLIDE_LOG "[Slide/S3] "
#endif

Config g_config;
bool g_ready = false;
int g_channel = -1;
uint32_t g_frame_bytes = 0;
rgb_slide::Lists g_lists;
rgb_slide::Panel g_panel;
rgb_slide::Picture g_picture;
page_slide::Motion g_motion;
bool g_opened = false;
bool g_forward = false;
card_grow::Card g_card;
card_grow::Run g_run;
rgb_place::Trace g_trace;
rgb_slide::List g_list;            // wanted
bool g_list_new = false;           // no picture was put together of it yet
bool g_list_shown = false;         // since begin_list()
portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
SemaphoreHandle_t g_list_lock = nullptr;

// The interrupt's.
DRAM_ATTR TaskHandle_t g_task = nullptr;
DRAM_ATTR volatile bool g_active = false;
DRAM_ATTR volatile bool g_fresh = false;
DRAM_ATTR volatile uint32_t g_frame_us = 0;
DRAM_ATTR volatile uint32_t g_pictures = 0;
DRAM_ATTR volatile uint32_t g_longest_us = 0;
DRAM_ATTR volatile uint32_t g_late = 0;

static_assert(sizeof(void*) != 4 || sizeof(rgb_slide::Item) == (rgb_slide::kItemAlign == 8 ? 16 : 12), "the DMA's descriptor");

uint32_t now_us() { return static_cast<uint32_t>(esp_timer_get_time()); }

bool valid(const rgb_slide::Item* item) { return esp_ptr_dma_capable(item) && reinterpret_cast<uintptr_t>(item) % alignof(rgb_slide::Item) == 0; }

// The descriptor the panel's DMA works on.
rgb_slide::Item* current() { return reinterpret_cast<rgb_slide::Item*>(rgb_panel_dma::descriptor(g_channel)); }

const uint8_t* frame(uint8_t index) { return reinterpret_cast<const uint8_t*>(g_config.framebuffers[index & 1U]); }

const card_grow::Sizes& card_sizes() { return card_grow::sizes_for(g_config.period_us); }

// A part of the card, or the whole screen with it or without it.
void set_card(int32_t picture) {
  if (picture == card_grow::Run::kWhole || picture == card_grow::Run::kWithout) {
    g_picture.at = {0, 0, g_panel.width, picture == card_grow::Run::kWhole ? g_panel.rows : 0};
    g_picture.rounding = card_grow::Rounding();
    return;
  }
  // Out of the middle only up and down: a row has two pieces.
  card_grow::Rect card = g_card.rect;
  if (g_card.from == card_grow::From::Middle) {
    card.x = 0;
    card.w = g_panel.width;
  }
  g_picture.at = card_grow::window(card, g_card.from, card_sizes().of16[picture], rgb_slide::kStep, 1);
  if (g_card.from == card_grow::From::Middle) {
    g_picture.at.x = 0;
    g_picture.at.w = g_panel.width;
  }
  g_picture.rounding = card_grow::rounding_of(g_card.radius, g_picture.at, rgb_slide::kStep);
}

// With g_list_lock held.
void prepare() {
  if (g_picture.is_list) {
    portENTER_CRITICAL(&g_lock);
    const bool fresh = g_list_new;
    g_list_new = false;
    if (fresh) g_picture.list = g_list;
    portEXIT_CRITICAL(&g_lock);
    // Without a new place the picture goes out again by itself.
    if (fresh) g_lists.prepare(current(), g_panel, g_picture);
    g_fresh = true;
    return;
  }
  portENTER_CRITICAL(&g_lock);
  const int32_t place = g_picture.is_card ? g_run.next() : g_motion.next(now_us());
  portEXIT_CRITICAL(&g_lock);
  if (g_picture.is_card) {
    set_card(place);
    g_lists.prepare(current(), g_panel, g_picture);
    g_fresh = true;
    return;
  }
  g_picture.moved = place;
  // The head turns to the new page's when that one will stay, or is mostly in.
  const bool new_head = g_opened && (g_forward || place * 2 > rgb_slide::way_length(g_panel, g_picture.way));
  g_picture.head = new_head ? g_picture.to : g_picture.from;
  g_lists.prepare(current(), g_panel, g_picture);
  g_fresh = true;
}

#if defined(CONFIG_IDF_TARGET_ESP32S3) && (defined(HOMETILES_BETA_BUILD) || defined(HOMETILES_TEST_BUILD))
// Behind every picture, once the panel has its last pixels.
void look() {
  while (since_us(g_frame_us) < rgb_place::kFromUs) delayMicroseconds(10);
  const uint32_t bytes = rgb_panel_dma::waiting(g_channel);
  if (g_active && since_us(g_frame_us) < 2 * rgb_place::kFromUs) g_trace.add(g_pictures, bytes);
}
#else
void look() {}
#endif

void task(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    look();
    const uint32_t wait_us = g_config.period_us - kPrepareBeforeEndUs;
    const uint32_t gone_us = since_us(g_frame_us);
    if (gone_us < wait_us) vTaskDelay(pdMS_TO_TICKS((wait_us - gone_us) / 1000U));
    xSemaphoreTake(g_list_lock, portMAX_DELAY);
    if (g_active && since_us(g_frame_us) < g_config.period_us - kHandsOffUs) prepare();
    xSemaphoreGive(g_list_lock);
  }
}

bool refuse(const char* what) {
  Serial.printf(RGB_SLIDE_LOG "Off: %s\n", what);
  return false;
}

// With g_list_lock held: past the end of a picture, where it is clear which of
// the lists the DMA goes on with.
void wait_past_the_end() {
  for (const uint32_t started = now_us(); now_us() - started < 2 * kHandsOffUs;) {
    if (since_us(g_frame_us) < g_config.period_us - kHandsOffUs) break;
    delayMicroseconds(50);
  }
}

}  // namespace

const uint32_t kPreparedUs = kPrepareBeforeEndUs;

bool init(const Config& config, uint8_t shown) {
  g_config = config;
  g_ready = false;
  if (!config.framebuffers[0] || !config.framebuffers[1] || config.width <= 0 || config.height <= 0 ||
      config.period_us <= 2 * kPrepareBeforeEndUs) {
    return false;
  }
  g_frame_bytes = static_cast<uint32_t>(config.width * config.height * rgb_slide::kPixelBytes);
  g_channel = -1;
  for (int i = 0; i < rgb_panel_dma::kChannels; ++i) {
    if (rgb_panel_dma::sends_to_panel(i)) g_channel = i;
  }
  if (g_channel < 0) return refuse("no DMA channel sends to the panel");
  // Lists that change behind the DMA need one that writes nothing into them.
  if (rgb_panel_dma::writes_back(g_channel)) return refuse("the DMA writes into its lists");
  rgb_slide::Loop loop;
  if (!rgb_slide::find_loop(current(), frame(shown), g_frame_bytes, valid, loop)) return refuse("the driver's list looks different");

  const uint32_t places = rgb_slide::most_items(config.height);
  rgb_slide::Item* items[2];
  for (auto*& list : items) {
    list = static_cast<rgb_slide::Item*>(
        heap_caps_aligned_alloc(alignof(rgb_slide::Item), places * sizeof(rgb_slide::Item), MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA));
  }
  if (!g_list_lock) g_list_lock = xSemaphoreCreateMutex();
  if (items[0] && items[1] && g_list_lock && !g_task) {
    xTaskCreatePinnedToCore(task, "page_slide", kTaskStack, nullptr, kTaskPriority, &g_task, 0);
  }
  if (!items[0] || !items[1] || !g_list_lock || !g_task) {
    heap_caps_free(items[0]);
    heap_caps_free(items[1]);
    return refuse("no internal memory for its lists");
  }
  g_lists.use(items[0], items[1], places);
  g_ready = true;
  Serial.printf(RGB_SLIDE_LOG "Ready: DMA channel %d, the driver's list has %ld pieces, own lists 2 x %lu bytes, picture every %lu us\n",
                g_channel, static_cast<long>(loop.tail - loop.head + 1),
                static_cast<unsigned long>(places * sizeof(rgb_slide::Item)), static_cast<unsigned long>(config.period_us));
  return true;
}

bool ready() { return g_ready && !g_active; }
bool active() { return g_active; }

bool begin(const Start& start) {
  if (!ready() || start.head < 0 || start.head >= g_config.height) return false;
  xSemaphoreTake(g_list_lock, portMAX_DELAY);
  // Near a picture's end the DMA may already hold the way into the list that
  // would be written.
  wait_past_the_end();
  rgb_slide::Loop loop;
  if (!rgb_slide::find_loop(current(), frame(start.from), g_frame_bytes, valid, loop)) {
    g_ready = false;
    xSemaphoreGive(g_list_lock);
    return refuse("the driver's list was not found again");
  }
  g_panel.width = g_config.width;
  g_panel.rows = g_config.height;
  g_panel.head = start.head;
  g_panel.flipped = start.flipped;
  g_picture.way = start.way;
  g_picture.moved = 0;
  const bool closing = start.is_card && !start.card.opening;
  g_picture.from = frame(closing ? start.from ^ 1U : start.from);
  g_picture.to = frame(closing ? start.from : start.from ^ 1U);
  g_picture.head = g_picture.from;
  g_picture.is_card = start.is_card;
  g_picture.is_list = false;
  g_card = start.card;
  // The next picture already uncovers a part of the card.
  if (start.is_card) {
    g_picture.grow = start.card.from;
    g_run.begin(start.card.opening, card_sizes().count);
    set_card(g_run.next());
  }
  g_opened = false;
  g_forward = false;
  portENTER_CRITICAL(&g_lock);
  if (!start.is_card) g_motion.begin(rgb_slide::way_length(g_panel, start.way), start.strip, page_slide::kAtTheFinger);
  portEXIT_CRITICAL(&g_lock);
  g_pictures = 0;
  g_trace = rgb_place::Trace();
  g_longest_us = 0;
  g_late = 0;
  g_fresh = true;
  rgb_panel_dma::forget_dry(g_channel);
  g_lists.begin(loop, current(), g_panel, g_picture);
  g_active = true;
  xSemaphoreGive(g_list_lock);
  return true;
}

bool begin_list(const ListStart& start) {
  // Two pieces in a row at most, and one more in the window's first.
  if (!ready() || !start.memory || start.length < start.h || start.x < 0 || start.y < 0 || start.w <= 0 || start.h <= 0 ||
      start.x + start.w > g_config.width || start.y + start.h > g_config.height || start.x % rgb_slide::kStep || start.w % rgb_slide::kStep ||
      (start.w < g_config.width && start.h > g_config.height - 4)) {
    return false;
  }
  xSemaphoreTake(g_list_lock, portMAX_DELAY);
  wait_past_the_end();
  rgb_slide::Loop loop;
  if (!rgb_slide::find_loop(current(), frame(start.from), g_frame_bytes, valid, loop)) {
    g_ready = false;
    xSemaphoreGive(g_list_lock);
    return refuse("the driver's list was not found again");
  }
  g_panel = rgb_slide::Panel();
  g_panel.width = g_config.width;
  g_panel.rows = g_config.height;
  g_panel.flipped = start.flipped;
  g_picture = rgb_slide::Picture();
  g_picture.from = g_picture.to = g_picture.head = frame(start.from);
  g_picture.is_list = true;
  g_list = rgb_slide::List();
  g_list.memory = start.memory;
  g_list.length = start.length;
  g_list.x = start.x;
  g_list.y = start.y;
  g_list.w = start.w;
  g_list.h = start.h;
  g_list_new = false;
  g_list_shown = false;
  g_opened = false;
  g_forward = false;
  g_pictures = 0;
  g_trace = rgb_place::Trace();
  g_longest_us = 0;
  g_late = 0;
  g_fresh = true;
  rgb_panel_dma::forget_dry(g_channel);
  // Without rows of the list yet: the screen as it is.
  g_lists.begin(loop, current(), g_panel, g_picture);
  g_active = true;
  xSemaphoreGive(g_list_lock);
  return true;
}

void show_list(int32_t top) {
  // What changed in it lies in the memory the panel reads.
  if (g_list_shown && g_list.top == top) return;
  portENTER_CRITICAL(&g_lock);
  g_list.top = top;
  g_list_new = true;
  g_list_shown = true;
  portEXIT_CRITICAL(&g_lock);
}

bool list_taken() {
  if (!g_active || g_list_new) return !g_active;
  xSemaphoreTake(g_list_lock, portMAX_DELAY);
  const bool there = !g_list_new && g_lists.index_of(current()) == g_lists.newest();
  xSemaphoreGive(g_list_lock);
  return there;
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
  const bool done = g_picture.is_card ? g_run.done() : g_motion.settled();
  portEXIT_CRITICAL(&g_lock);
  return done;
}

bool arrived() {
  if (!settled()) return false;
  if (!g_active || !g_forward || g_picture.is_card || since_us(g_frame_us) > 200000U) return true;
  xSemaphoreTake(g_list_lock, portMAX_DELAY);
  const bool whole = g_picture.head == g_picture.to && g_picture.moved >= rgb_slide::way_length(g_panel, g_picture.way) &&
                     g_lists.index_of(current()) == g_lists.newest();
  xSemaphoreGive(g_list_lock);
  return whole;
}

void end(bool forward) {
  if (!g_active) return;
  xSemaphoreTake(g_list_lock, portMAX_DELAY);
  g_active = false;
  // The driver points the end of its list at the framebuffer it shows next.
  if (!forward || g_lists.index_of(g_lists.driver_next()) >= 0) g_lists.restore();
  g_lists.finish(g_lists.driver_next());
  const bool dry = rgb_panel_dma::ran_dry(g_channel);
  xSemaphoreGive(g_list_lock);
  if (dry) Serial.println(RGB_SLIDE_LOG "The panel's DMA ran dry");
}

bool left() { return !g_ready || g_active || g_lists.index_of(current()) < 0; }

bool IRAM_ATTR frame_done() {
  const uint32_t now = static_cast<uint32_t>(esp_timer_get_time());
  const uint32_t period_us = now - g_frame_us;
  g_frame_us = now;
  if (!g_active) return false;
  if (g_pictures && period_us > g_longest_us) g_longest_us = period_us;
  g_pictures = g_pictures + 1;
  if (!g_fresh) g_late = g_late + 1;
  g_fresh = false;
  BaseType_t woken = pdFALSE;
  if (g_task) vTaskNotifyGiveFromISR(g_task, &woken);
  return woken == pdTRUE;
}

Report report() { return {g_pictures, g_longest_us, g_late}; }
const rgb_place::Trace& trace() { return g_trace; }

}  // namespace rgb_page_slide

#endif  // DEVICE_PAGE_SLIDE on an S3 or S31
