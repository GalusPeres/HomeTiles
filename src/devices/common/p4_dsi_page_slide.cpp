#include "src/devices/common/p4_dsi_page_slide.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <esp_private/cache_utils.h>
#include <esp_private/dw_gdma.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <hal/cache_ll.h>
#include <hal/dw_gdma_ll.h>

#include "src/devices/common/p4_dsi_slide_frame.h"
#include "src/ui/navigation/page_slide_motion.h"

namespace p4_dsi_page_slide {
namespace {

// ESP-IDF 6.1, esp_lcd_panel_dpi.c (esp_lcd_dpi_panel_t) and dw_gdma.c
// (dw_gdma_channel_t): where the fields lie. Every one is checked in init().
constexpr size_t kPanelShownIndex = 57;
constexpr size_t kPanelBufferCount = 58;
constexpr size_t kPanelBuffers = 60;
constexpr size_t kPanelChannel = 100;
constexpr size_t kPanelLists = 108;
constexpr size_t kChannelUser = 24;
constexpr size_t kChannelBlockDone = 28;
constexpr size_t kChannelAllDone = 32;
constexpr size_t kChannelInvalid = 36;
constexpr uint32_t kPieces = 3;

using AllDone = dw_gdma_trans_done_event_callback_t;

template <typename T>
T& field(void* object, size_t offset) {
  return *reinterpret_cast<T*>(static_cast<uint8_t*>(object) + offset);
}

Config g_config;
bool g_ready = false;
dw_gdma_channel_handle_t g_channel = nullptr;
AllDone g_driver_done = nullptr;
dw_gdma_link_list_handle_t g_list = nullptr;
// Seen by the interrupt.
DRAM_ATTR dw_gdma_lli_handle_t g_items[kPieces] = {};
// The seam's buffer, past the cache for the CPU as the DMA sees it.
uint8_t* g_seam = nullptr;
DRAM_ATTR uint8_t* g_seam_uncached = nullptr;

DRAM_ATTR portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
DRAM_ATTR page_slide::Motion g_motion;
DRAM_ATTR const uint8_t* g_shown = nullptr;
DRAM_ATTR const uint8_t* g_other = nullptr;
DRAM_ATTR bool g_after = true;
DRAM_ATTR volatile bool g_active = false;
DRAM_ATTR uint32_t g_row_bytes = 0;
DRAM_ATTR uint32_t g_frame_bytes = 0;
DRAM_ATTR uint32_t g_rows = 0;
DRAM_ATTR uint32_t g_used = 0;  // pieces of the list in use
DRAM_ATTR volatile uint32_t g_pictures = 0;
DRAM_ATTR volatile uint32_t g_longest_us = 0;
DRAM_ATTR volatile uint32_t g_last_us = 0;
DRAM_ATTR bool (*g_refresh_done)(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void*) = nullptr;

// Eight bytes at a time; both ends are aligned to them.
__attribute__((always_inline)) inline void copy_words(uint8_t* to, const uint8_t* from, uint32_t bytes) {
  auto* out = reinterpret_cast<volatile uint32_t*>(to);
  auto* in = reinterpret_cast<const uint32_t*>(from);
  for (uint32_t i = 0; i < bytes / 4; ++i) out[i] = in[i];
}

// The end of a picture: the DMA rests until it gets the next one.
bool IRAM_ATTR picture_done(dw_gdma_channel_handle_t channel, const dw_gdma_trans_done_event_data_t*, void* user) {
  const uint32_t now = static_cast<uint32_t>(esp_timer_get_time());
  // A flash write has the cache off: PSRAM cannot be read, the last picture
  // is shown once more.
  if (spi_flash_cache_enabled()) {
    portENTER_CRITICAL_ISR(&g_lock);
    const int32_t place = g_motion.next(now);
    portEXIT_CRITICAL_ISR(&g_lock);
    const uint32_t moved = place <= 0 ? 0 : static_cast<uint32_t>(place) > g_rows ? g_rows : static_cast<uint32_t>(place);
    const bool all_other = moved == g_rows;
    // The other page after the shown one: start `moved` rows into the shown.
    // Before it: start that many rows from the other's end.
    const uint8_t* first = all_other ? g_other : g_after || moved == 0 ? g_shown : g_other;
    const uint8_t* second = first == g_shown ? g_other : g_shown;
    const uint32_t rows = all_other || moved == 0 ? 0 : g_after ? moved : g_rows - moved;
    const p4_dsi_slide::Frame frame = p4_dsi_slide::compose(first, second, rows, g_row_bytes, g_frame_bytes,
                                                            g_seam_uncached, copy_words);
    for (uint32_t i = 0; i < frame.count; ++i) {
      const uint8_t* from = frame.pieces[i].from == g_seam_uncached ? g_seam : frame.pieces[i].from;
      g_items[i]->sar_lo.sar0 = reinterpret_cast<uint32_t>(from);
      g_items[i]->block_ts_lo.block_ts = frame.pieces[i].bytes / 8 - 1;
    }
    g_used = frame.count;
  }
  // The DMA takes the marks away as it goes: set for every picture.
  for (uint32_t i = 0; i < g_used; ++i) {
    dw_gdma_block_markers_t marks = {};
    marks.is_valid = 1;
    marks.is_last = i + 1 == g_used;
    dw_gdma_lli_set_block_markers(g_items[i], marks);
  }
  dw_gdma_channel_use_link_list(channel, g_list);
  dw_gdma_channel_enable_ctrl(channel, true);

  if (g_pictures && now - g_last_us > g_longest_us) g_longest_us = now - g_last_us;
  g_last_us = now;
  g_pictures = g_pictures + 1;
  return g_refresh_done ? g_refresh_done(static_cast<esp_lcd_panel_handle_t>(user), nullptr, nullptr) : false;
}

bool refuse(const char* what) {
  Serial.printf("[Slide/%s] Off: %s is not where this ESP-IDF keeps it\n", g_config.device_name, what);
  return false;
}

}  // namespace

bool init(const Config& config) {
  g_config = config;
  g_ready = false;
  if (!config.panel || !config.framebuffers[0] || !config.framebuffers[1] || !config.refresh_done ||
      !config.row_bytes || config.frame_bytes % p4_dsi_slide::kBurstBytes || config.frame_bytes % config.row_bytes ||
      config.row_bytes % 64) {
    return false;
  }
  void* panel = config.panel;
  if (field<uint8_t>(panel, kPanelBufferCount) != 2 || field<uint8_t>(panel, kPanelShownIndex) > 1) {
    return refuse("the number of framebuffers");
  }
  for (size_t i = 0; i < 2; ++i) {
    if (field<uint16_t*>(panel, kPanelBuffers + 4 * i) != config.framebuffers[i]) return refuse("a framebuffer");
  }
  auto* channel = field<dw_gdma_channel_handle_t>(panel, kPanelChannel);
  if (!esp_ptr_internal(channel) || field<void*>(channel, kChannelUser) != panel ||
      field<void*>(channel, kChannelBlockDone) || field<void*>(channel, kChannelInvalid) ||
      !esp_ptr_executable(field<void*>(channel, kChannelAllDone))) {
    return refuse("the DMA callback");
  }
  auto* driver_list = field<dw_gdma_link_list_handle_t>(panel, kPanelLists);
  if (!esp_ptr_internal(driver_list)) return refuse("the DMA list");
  dw_gdma_lli_handle_t driver_item = dw_gdma_link_list_get_item(driver_list, 0);
  if (!driver_item || driver_item->sar_lo.sar0 != reinterpret_cast<uint32_t>(config.framebuffers[0]) ||
      driver_item->block_ts_lo.block_ts != config.frame_bytes / 8 - 1) {
    return refuse("the DMA list's picture");
  }

  dw_gdma_link_list_config_t list_config = {};
  list_config.num_items = kPieces;
  list_config.link_type = DW_GDMA_LINKED_LIST_TYPE_SINGLY;
  if (!g_list && dw_gdma_new_link_list(&list_config, &g_list) != ESP_OK) {
    g_list = nullptr;
    return false;
  }
  if (!g_seam) {
    g_seam = static_cast<uint8_t*>(heap_caps_aligned_calloc(64, 1, p4_dsi_slide::kBurstBytes,
                                                            MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT));
  }
  if (!g_seam || esp_cache_msync(g_seam, p4_dsi_slide::kBurstBytes,
                                 ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE) != ESP_OK) {
    return false;
  }
  g_seam_uncached = reinterpret_cast<uint8_t*>(CACHE_LL_L2MEM_NON_CACHE_ADDR(g_seam));
  // Every piece goes the way the driver's own picture goes: widths, bursts,
  // ports and the panel's address are its.
  for (uint32_t i = 0; i < kPieces; ++i) {
    g_items[i] = dw_gdma_link_list_get_item(g_list, static_cast<int>(i));
    if (!g_items[i]) return false;
    g_items[i]->sar_hi.val = driver_item->sar_hi.val;
    g_items[i]->dar_lo.val = driver_item->dar_lo.val;
    g_items[i]->dar_hi.val = driver_item->dar_hi.val;
    g_items[i]->ctrl_lo.val = driver_item->ctrl_lo.val;
    g_items[i]->ctrl_hi.val = driver_item->ctrl_hi.val;
  }
  g_channel = channel;
  g_driver_done = field<AllDone>(channel, kChannelAllDone);
  g_refresh_done = config.refresh_done;
  g_row_bytes = config.row_bytes;
  g_frame_bytes = static_cast<uint32_t>(config.frame_bytes);
  g_rows = g_frame_bytes / g_row_bytes;
  g_ready = true;
  Serial.printf("[Slide/%s] Ready: %lu rows of %lu bytes\n", config.device_name, static_cast<unsigned long>(g_rows),
                static_cast<unsigned long>(g_row_bytes));
  return true;
}

bool ready() { return g_ready; }
bool active() { return g_active; }

bool begin(const uint16_t* shown, const uint16_t* other, bool after, int32_t width, int32_t strip) {
  if (!g_ready || g_active || !shown || !other || width != static_cast<int32_t>(g_rows)) return false;
  // Nobody else exchanged it in the meantime.
  if (field<AllDone>(g_channel, kChannelAllDone) != g_driver_done) return false;
  portENTER_CRITICAL(&g_lock);
  g_motion.begin(width, strip);
  portEXIT_CRITICAL(&g_lock);
  g_shown = reinterpret_cast<const uint8_t*>(shown);
  g_other = reinterpret_cast<const uint8_t*>(other);
  g_after = after;
  g_pictures = 0;
  g_longest_us = 0;
  g_used = 0;
  // A first picture for an interrupt that finds the cache off.
  g_items[0]->sar_lo.sar0 = reinterpret_cast<uint32_t>(shown);
  g_items[0]->block_ts_lo.block_ts = g_frame_bytes / 8 - 1;
  g_used = 1;
  g_last_us = static_cast<uint32_t>(esp_timer_get_time());
  g_active = true;
  __sync_synchronize();
  // One aligned word: the interrupt sees the old one or the new one.
  field<volatile AllDone>(g_channel, kChannelAllDone) = picture_done;
  return true;
}

void open() {
  portENTER_CRITICAL(&g_lock);
  g_motion.open();
  portEXIT_CRITICAL(&g_lock);
}

void follow(int32_t distance) {
  portENTER_CRITICAL(&g_lock);
  g_motion.follow(distance);
  portEXIT_CRITICAL(&g_lock);
}

void settle(bool forward, int32_t speed) {
  portENTER_CRITICAL(&g_lock);
  g_motion.settle(forward, speed, static_cast<uint32_t>(esp_timer_get_time()));
  portEXIT_CRITICAL(&g_lock);
}

void jump() {
  portENTER_CRITICAL(&g_lock);
  g_motion.jump();
  portEXIT_CRITICAL(&g_lock);
}

bool settled() {
  if (!g_active) return true;
  // The panel stopped asking for pictures: the driver takes over again and
  // the slide stays off until the next start.
  if (static_cast<uint32_t>(esp_timer_get_time()) - g_last_us > 200000U) {
    const uint32_t shown = field<uint8_t>(static_cast<void*>(g_config.panel), kPanelShownIndex);
    field<volatile AllDone>(g_channel, kChannelAllDone) = g_driver_done;
    g_active = false;
    g_ready = false;
    auto* list = field<dw_gdma_link_list_handle_t>(static_cast<void*>(g_config.panel), kPanelLists + 4 * shown);
    dw_gdma_block_markers_t marks = {};
    marks.is_valid = 1;
    marks.is_last = 1;
    dw_gdma_channel_abort(g_channel);
    dw_gdma_lli_set_block_markers(dw_gdma_link_list_get_item(list, 0), marks);
    dw_gdma_channel_use_link_list(g_channel, list);
    dw_gdma_channel_enable_ctrl(g_channel, true);
    Serial.printf("[Slide/%s] The panel stopped after %lu pictures, slide off until the restart\n",
                  g_config.device_name, static_cast<unsigned long>(g_pictures));
    return true;
  }
  portENTER_CRITICAL(&g_lock);
  const bool done = g_motion.settled();
  portEXIT_CRITICAL(&g_lock);
  return done;
}

void end() {
  if (!g_active) return;
  field<volatile AllDone>(g_channel, kChannelAllDone) = g_driver_done;
  __sync_synchronize();
  g_active = false;
}

Report report() { return {g_pictures, g_longest_us}; }

}  // namespace p4_dsi_page_slide

#endif  // CONFIG_IDF_TARGET_ESP32P4
