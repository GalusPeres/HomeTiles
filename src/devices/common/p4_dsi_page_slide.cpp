#include "src/devices/common/p4_dsi_page_slide.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <Arduino.h>
#include <Preferences.h>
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
#include <soc/mipi_dsi_bridge_struct.h>

#include <cstring>

#include "src/core/firmware/firmware_version.h"
#include "src/devices/common/p4_dsi_readout.h"
#include "src/devices/common/p4_dsi_slide_frame.h"
#include "src/devices/common/p4_dsi_slide_rows.h"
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

// Row by row: the ring's pieces, 64 bytes each. Half of it lasts 43 rows of
// three pieces, 480 us on the V2; filling a half takes some 10 us.
constexpr uint32_t kRing = 256;
constexpr uint32_t kTestPictures = 24;

using AllDone = dw_gdma_trans_done_event_callback_t;
using Invalid = dw_gdma_break_event_callback_t;
using Item = dw_gdma_link_list_item_t;

template <typename T>
T& field(void* object, size_t offset) {
  return *reinterpret_cast<T*>(static_cast<uint8_t*>(object) + offset);
}

Config g_config;
bool g_ready = false;
// Row by row, sideways (two pieces a row) and upright (three).
bool g_rows_sideways = false;
bool g_rows_upright = false;
dw_gdma_channel_handle_t g_channel = nullptr;
DRAM_ATTR AllDone g_driver_done = nullptr;
dw_gdma_link_list_handle_t g_list = nullptr;

// Seen by the interrupt.
DRAM_ATTR int g_channel_id = 0;
DRAM_ATTR dw_gdma_lli_handle_t g_items[kPieces] = {};
// The seam's buffer, past the cache for the CPU as the DMA sees it.
uint8_t* g_seam = nullptr;
DRAM_ATTR uint8_t* g_seam_uncached = nullptr;
// The ring, as the DMA sees it and past the cache for the CPU.
DRAM_ATTR Item* g_ring = nullptr;
DRAM_ATTR volatile Item* g_ring_uncached = nullptr;
DRAM_ATTR uint32_t g_ring_marks = 0;   // of a piece that may be sent
DRAM_ATTR p4_dsi_slide::RingFeed<kRing> g_feed;  // the picture that is being sent
DRAM_ATTR bool g_row_by_row = false;
DRAM_ATTR volatile bool g_ending = false;

DRAM_ATTR portMUX_TYPE g_lock = portMUX_INITIALIZER_UNLOCKED;
DRAM_ATTR page_slide::Motion g_motion;
DRAM_ATTR const uint8_t* g_from = nullptr;
DRAM_ATTR const uint8_t* g_to = nullptr;
DRAM_ATTR bool g_after = true;
DRAM_ATTR volatile int32_t g_length = 0;
DRAM_ATTR volatile bool g_active = false;
DRAM_ATTR volatile bool g_opened = false;
DRAM_ATTR volatile bool g_forward = false;
DRAM_ATTR uint32_t g_row_bytes = 0;
DRAM_ATTR uint32_t g_frame_bytes = 0;
DRAM_ATTR uint32_t g_rows = 0;
DRAM_ATTR uint32_t g_used = 0;  // pieces of the short list in use
DRAM_ATTR volatile uint32_t g_pictures = 0;
DRAM_ATTR volatile uint32_t g_longest_us = 0;
DRAM_ATTR volatile uint32_t g_late = 0;
DRAM_ATTR volatile uint32_t g_last_us = 0;
DRAM_ATTR bool (*g_refresh_done)(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void*) = nullptr;
// Row by row only: the geometry and the way.
DRAM_ATTR p4_dsi_slide::Panel g_panel;
DRAM_ATTR PageWay g_way = PageWay::FromRight;

// Four bytes at a time; both ends are aligned to them.
__attribute__((always_inline)) inline void copy_words(uint8_t* to, const uint8_t* from, uint32_t bytes) {
  auto* out = reinterpret_cast<volatile uint32_t*>(to);
  auto* in = reinterpret_cast<const uint32_t*>(from);
  for (uint32_t i = 0; i < bytes / 4; ++i) out[i] = in[i];
}

// The short list for a picture of whole rows, the head moving along.
__attribute__((always_inline)) inline void set_short_list(int32_t place) {
  const uint32_t moved = place <= 0 ? 0 : static_cast<uint32_t>(place) > g_rows ? g_rows : static_cast<uint32_t>(place);
  const bool all_new = moved == g_rows;
  // The new page after the old one: start `moved` rows into the old one.
  // Before it: start that many rows from the new one's end.
  const uint8_t* first = all_new ? g_to : g_after || moved == 0 ? g_from : g_to;
  const uint8_t* second = first == g_from ? g_to : g_from;
  const uint32_t rows = all_new || moved == 0 ? 0 : g_after ? moved : g_rows - moved;
  const p4_dsi_slide::Frame frame = p4_dsi_slide::compose(first, second, rows, g_row_bytes, g_frame_bytes,
                                                          g_seam_uncached, copy_words);
  for (uint32_t i = 0; i < frame.count; ++i) {
    const uint8_t* from = frame.pieces[i].from == g_seam_uncached ? g_seam : frame.pieces[i].from;
    g_items[i]->sar_lo.sar0 = reinterpret_cast<uint32_t>(from);
    g_items[i]->block_ts_lo.block_ts = frame.pieces[i].bytes / 8 - 1;
  }
  g_used = frame.count;
}

__attribute__((always_inline)) inline void put_piece(uint32_t place, uintptr_t from, uint32_t bytes, bool tell, bool last) {
  constexpr uint32_t kLastMark = 1U << 30;   // shadowreg_or_lli_last
  constexpr uint32_t kTellMark = 1U << 26;   // ioc_blktfr
  volatile Item& item = g_ring_uncached[place];
  item.sar_lo.val = static_cast<uint32_t>(from);
  item.block_ts_lo.val = bytes / 8 - 1;
  __sync_synchronize();
  item.ctrl_hi.val = g_ring_marks | (tell ? kTellMark : 0) | (last ? kLastMark : 0);
}

__attribute__((always_inline)) inline void refill() {
  constexpr uint32_t kValidMark = 1U << 31;  // shadowreg_or_lli_valid
  g_feed.refill([](uint32_t place) __attribute__((always_inline)) { return (g_ring_uncached[place].ctrl_hi.val & kValidMark) != 0; },
                [](uint32_t place, uintptr_t from, uint32_t bytes, bool tell, bool last) __attribute__((always_inline)) {
                  put_piece(place, from, bytes, tell, last);
                });
  __sync_synchronize();
}

bool IRAM_ATTR half_done(dw_gdma_channel_handle_t, const dw_gdma_trans_done_event_data_t*, void*) {
  refill();
  return false;
}

// The DMA came to a piece without its mark and waits there.
bool IRAM_ATTR ring_empty(dw_gdma_channel_handle_t, const dw_gdma_break_event_data_t*, void*) {
  g_late = g_late + 1;
  refill();
  DW_GDMA.ch[g_channel_id].blk_tfr_resumereq0.val = 1;
  return false;
}

// One aligned word each: the interrupt sees the old one or the new one.
__attribute__((always_inline)) inline void hook_ring(bool on) {
  field<volatile AllDone>(g_channel, kChannelBlockDone) = on ? half_done : nullptr;
  field<volatile Invalid>(g_channel, kChannelInvalid) = on ? ring_empty : nullptr;
}

// The end of a picture: the DMA rests until it gets the next one.
bool IRAM_ATTR picture_done(dw_gdma_channel_handle_t channel, const dw_gdma_trans_done_event_data_t* event, void* user) {
  const uint32_t now = static_cast<uint32_t>(esp_timer_get_time());
  if (g_row_by_row) {
    if (g_ending) {
      // The ring's last picture is out: the driver goes on.
      hook_ring(false);
      field<volatile AllDone>(g_channel, kChannelAllDone) = g_driver_done;
      g_ending = false;
      return g_driver_done(channel, event, user);
    }
    portENTER_CRITICAL_ISR(&g_lock);
    const int32_t place = g_motion.next(now);
    portEXIT_CRITICAL_ISR(&g_lock);
    // The head turns to the new page's when that one will stay, or is mostly in.
    const bool new_head = g_opened && (g_forward || place * 2 > g_length);
    g_feed.frame = p4_dsi_slide::compose_rows(g_panel, g_way, place, g_from, g_to, new_head ? g_to : g_from);
    g_feed.start([](uint32_t at, uintptr_t from, uint32_t bytes, bool tell, bool last) __attribute__((always_inline)) {
      put_piece(at, from, bytes, tell, last);
    });
    __sync_synchronize();
    dw_gdma_ll_channel_set_link_list_master_port(DW_GDMA_LL_GET_HW(0), static_cast<uint8_t>(g_channel_id),
                                                 DW_GDMA_LL_MASTER_PORT_MEMORY);
    dw_gdma_ll_channel_set_link_list_head_addr(DW_GDMA_LL_GET_HW(0), static_cast<uint8_t>(g_channel_id),
                                               reinterpret_cast<uint32_t>(g_ring));
  } else {
    // A flash write has the cache off: PSRAM cannot be read, the last short
    // list is shown once more.
    if (spi_flash_cache_enabled()) {
      portENTER_CRITICAL_ISR(&g_lock);
      const int32_t place = g_motion.next(now);
      portEXIT_CRITICAL_ISR(&g_lock);
      set_short_list(place);
    }
    // The DMA takes the marks away as it goes: set for every picture.
    for (uint32_t i = 0; i < g_used; ++i) {
      dw_gdma_block_markers_t marks = {};
      marks.is_valid = 1;
      marks.is_last = i + 1 == g_used;
      dw_gdma_lli_set_block_markers(g_items[i], marks);
    }
    dw_gdma_channel_use_link_list(channel, g_list);
  }
  dw_gdma_channel_enable_ctrl(channel, true);

  if (g_pictures && now - g_last_us > g_longest_us) g_longest_us = now - g_last_us;
  g_last_us = now;
  g_pictures = g_pictures + 1;
  return g_refresh_done ? g_refresh_done(static_cast<esp_lcd_panel_handle_t>(user), nullptr, nullptr) : false;
}

void hook(bool on) {
  __sync_synchronize();
  field<volatile AllDone>(g_channel, kChannelAllDone) = on ? picture_done : g_driver_done;
  __sync_synchronize();
}

bool make_ring(const Item& driver_item) {
  if (!g_ring) {
    g_ring = static_cast<Item*>(heap_caps_aligned_calloc(64, kRing, sizeof(Item),
                                                         MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT));
  }
  // From here on the CPU goes past the cache, like the DMA.
  if (!g_ring || esp_cache_msync(g_ring, kRing * sizeof(Item), ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE) != ESP_OK) {
    return false;
  }
  auto* ring = reinterpret_cast<Item*>(CACHE_LL_L2MEM_NON_CACHE_ADDR(g_ring));
  g_ring_uncached = ring;
  for (uint32_t i = 0; i < kRing; ++i) {
    // Every piece goes the way the driver's own picture goes.
    ring[i].sar_hi.val = driver_item.sar_hi.val;
    ring[i].dar_lo.val = driver_item.dar_lo.val;
    ring[i].dar_hi.val = driver_item.dar_hi.val;
    ring[i].ctrl_lo.val = driver_item.ctrl_lo.val;
    dw_gdma_ll_lli_set_next_item_addr(&ring[i], reinterpret_cast<uint32_t>(&g_ring[(i + 1) % kRing]));
    dw_gdma_ll_lli_set_link_list_master_port(&ring[i], DW_GDMA_LL_MASTER_PORT_MEMORY);
  }
  dmac_chn_ctl1_reg_t marks;
  marks.val = driver_item.ctrl_hi.val;
  marks.ioc_blktfr = 0;
  marks.shadowreg_or_lli_last = 0;
  marks.shadowreg_or_lli_valid = 1;
  g_ring_marks = marks.val;
  // The driver's own lists never ask for these; without a callback they do
  // nothing.
  constexpr uint32_t kEvents = DW_GDMA_LL_CHANNEL_EVENT_BLOCK_TFR_DONE | DW_GDMA_LL_CHANNEL_EVENT_SHADOWREG_OR_LLI_INVALID_ERR;
  dw_gdma_ll_channel_enable_intr_generation(DW_GDMA_LL_GET_HW(0), static_cast<uint8_t>(g_channel_id), kEvents, true);
  dw_gdma_ll_channel_enable_intr_propagation(DW_GDMA_LL_GET_HW(0), static_cast<uint8_t>(g_channel_id), kEvents, true);
  return true;
}

// The panel stopped asking for pictures: the driver takes over again and the
// slide stays off until the next start.
void give_back() {
  const uint32_t shown = field<uint8_t>(static_cast<void*>(g_config.panel), kPanelShownIndex);
  hook(false);
  hook_ring(false);
  g_ending = false;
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
}

// After end() the ring's last picture is still going out.
bool wait_for_driver() {
  for (const uint32_t started = millis(); g_ending && millis() - started < 60;) delay(1);
  if (!g_ending) return true;
  give_back();
  return false;
}

bool start(const Start& start, bool row_by_row, int32_t strip) {
  if (!wait_for_driver()) return false;
  if (field<AllDone>(g_channel, kChannelAllDone) != g_driver_done) return false;  // somebody else has it
  g_from = reinterpret_cast<const uint8_t*>(start.from);
  g_to = reinterpret_cast<const uint8_t*>(start.to);
  g_way = start.way;
  g_after = (start.way == PageWay::FromRight) != start.flipped;
  g_panel.width = static_cast<int32_t>(g_row_bytes / p4_dsi_slide::kPixelBytes);
  g_panel.rows = static_cast<int32_t>(g_rows);
  g_panel.head = row_by_row ? start.head : 0;
  g_panel.flipped = start.flipped;
  g_length = p4_dsi_slide::way_length(g_panel, start.way);
  g_feed.rows = g_panel.rows;
  g_feed.row_bytes = g_row_bytes;
  g_row_by_row = row_by_row;
  g_opened = false;
  g_forward = false;
  g_pictures = 0;
  g_longest_us = 0;
  g_late = 0;
  portENTER_CRITICAL(&g_lock);
  g_motion.begin(g_length, strip);
  portEXIT_CRITICAL(&g_lock);
  // A first picture for an interrupt that finds the cache off.
  g_items[0]->sar_lo.sar0 = reinterpret_cast<uint32_t>(start.from);
  g_items[0]->block_ts_lo.block_ts = g_frame_bytes / 8 - 1;
  g_used = 1;
  if (row_by_row) hook_ring(true);
  g_last_us = static_cast<uint32_t>(esp_timer_get_time());
  g_active = true;
  hook(true);
  return true;
}

struct Measured {
  uint32_t longest_us = 0;
  uint32_t late = 0;
  uint32_t dry = 0;
  uint32_t ok = 0;
};

// Lets the DMA show black pictures row by row while the CPU keeps the memory
// busy. ok: it kept the panel's pace, and the panel never ran dry.
Measured test_rows(PageWay way, uint32_t period_us) {
  Measured result;
  constexpr size_t kLoad = 128 * 1024;
  uint8_t* load = static_cast<uint8_t*>(heap_caps_malloc(2 * kLoad, MALLOC_CAP_SPIRAM));
  Start black;
  black.from = g_config.framebuffers[0];
  black.to = g_config.framebuffers[1];
  black.way = way;
  black.head = static_cast<int32_t>(g_row_bytes / p4_dsi_slide::kPixelBytes) / 6 / 4 * 4;
  const bool reported = MIPI_DSI_BRIDGE.int_ena.underrun_int_ena;
  MIPI_DSI_BRIDGE.int_ena.underrun_int_ena = 0;
  MIPI_DSI_BRIDGE.int_clr.underrun_int_clr = 1;
  bool ran = start(black, true, 0);
  if (ran) {
    open();
    follow(g_length / 2 + 4);
    const uint32_t started = millis();
    while (g_pictures < kTestPictures && millis() - started < 1000) {
      if (load) memcpy(load, load + kLoad, kLoad);
    }
    ran = g_pictures >= kTestPictures;
    result.longest_us = g_longest_us;
    result.late = g_late;
    end();
    ran = wait_for_driver() && ran;
    delay(2 * period_us / 1000 + 5);
  }
  result.dry = MIPI_DSI_BRIDGE.int_raw.underrun_int_raw;
  MIPI_DSI_BRIDGE.int_clr.underrun_int_clr = 1;
  MIPI_DSI_BRIDGE.int_ena.underrun_int_ena = reported;
  heap_caps_free(load);
  result.ok = ran && !result.dry && result.late <= 2 && result.longest_us <= period_us + period_us / 20;
  return result;
}

// The test runs once for a firmware, at its first start: a panel that ran dry
// may show its picture beside its place until the next start, which then finds
// the answer here. A test that never came to its end counts as failed.
struct Tested {
  uint32_t firmware = 0;
  uint32_t stage = 1;  // what is being tested: 1 sideways, 2 upright, 3 finished
  uint32_t period_us = 0;
  Measured sideways;
  Measured upright;
};
constexpr char kTestedSpace[] = "page_slide";
constexpr char kTestedKey[] = "rows";

uint32_t firmware_mark() {
  uint32_t mark = 2166136261U;
  for (const char* c = FW_VERSION; *c; ++c) mark = (mark ^ static_cast<uint8_t>(*c)) * 16777619U;
  return mark;
}

void test_once(uint32_t period_us, Tested& tested, bool& kept) {
  Preferences store;
  const bool open = store.begin(kTestedSpace, false);
  Tested found;
  kept = open && store.getBytesLength(kTestedKey) == sizeof(found) &&
         store.getBytes(kTestedKey, &found, sizeof(found)) == sizeof(found) && found.firmware == firmware_mark();
  if (kept) {
    tested = found;
    if (tested.stage != 3) tested.sideways.ok = tested.upright.ok = 0;
  } else {
    tested = Tested();
    tested.firmware = firmware_mark();
    tested.period_us = period_us;
    if (open) store.putBytes(kTestedKey, &tested, sizeof(tested));
    tested.sideways = test_rows(PageWay::FromRight, period_us);
    tested.stage = 2;
    if (open && tested.sideways.ok) store.putBytes(kTestedKey, &tested, sizeof(tested));
    if (tested.sideways.ok) tested.upright = test_rows(PageWay::FromBelow, period_us);
    tested.stage = 3;
    if (open) store.putBytes(kTestedKey, &tested, sizeof(tested));
  }
  if (open) store.end();
}

bool refuse(const char* what) {
  Serial.printf("[Slide/%s] Off: %s is not where this ESP-IDF keeps it\n", g_config.device_name, what);
  return false;
}

}  // namespace

bool init(const Config& config) {
  g_config = config;
  g_ready = g_rows_sideways = g_rows_upright = false;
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
  if (dw_gdma_channel_get_id(channel, &g_channel_id) != ESP_OK) return false;
  g_channel = channel;
  g_driver_done = field<AllDone>(channel, kChannelAllDone);
  g_refresh_done = config.refresh_done;
  g_row_bytes = config.row_bytes;
  g_frame_bytes = static_cast<uint32_t>(config.frame_bytes);
  g_rows = g_frame_bytes / g_row_bytes;
  g_ready = true;

  // The panel's own pace, from the driver's pictures.
  for (int i = 0; i < 20 && p4_dsi_readout::g_refresh_period_us == 0; ++i) delay(10);
  const uint32_t period_us = p4_dsi_readout::g_refresh_period_us;
  Tested tested;
  bool kept = false;
  if (period_us && make_ring(*driver_item)) {
    test_once(period_us, tested, kept);
    g_ready = true;  // also after a test that had to be stopped
    g_rows_sideways = tested.sideways.ok;
    g_rows_upright = tested.sideways.ok && tested.upright.ok;
  }
  if (!g_rows_sideways && g_ring) {
    heap_caps_free(g_ring);
    g_ring = nullptr;
    g_ring_uncached = nullptr;
  }
  Serial.printf("[Slide/%s] Ready: picture every %lu us; row by row (%s) longest %lu us, late %lu, dry %lu; upright "
                "longest %lu us, late %lu, dry %lu -> head %s, up and down %s\n",
                config.device_name, static_cast<unsigned long>(tested.period_us ? tested.period_us : period_us),
                !kept ? "tested" : tested.stage == 3 ? "known" : tested.stage == 2 ? "stopped upright" : "stopped sideways", static_cast<unsigned long>(tested.sideways.longest_us),
                static_cast<unsigned long>(tested.sideways.late), static_cast<unsigned long>(tested.sideways.dry),
                static_cast<unsigned long>(tested.upright.longest_us), static_cast<unsigned long>(tested.upright.late),
                static_cast<unsigned long>(tested.upright.dry), g_rows_sideways ? "stays" : "moves along",
                g_rows_upright ? "yes" : "no");
  return true;
}

bool ready(PageWay way) { return g_ready && (!way_is_upright(way) || g_rows_upright); }
bool active() { return g_active; }

bool begin(const Start& wanted) {
  if (!ready(wanted.way) || g_active || !wanted.from || !wanted.to) return false;
  // A head that is no whole number of DMA words moves along with its page.
  const bool head_fits = wanted.head >= 0 && wanted.head % p4_dsi_slide::kStep == 0 &&
                         wanted.head < static_cast<int32_t>(g_row_bytes / p4_dsi_slide::kPixelBytes);
  const bool row_by_row = way_is_upright(wanted.way) || (g_rows_sideways && wanted.head > 0 && head_fits);
  if (way_is_upright(wanted.way) && !head_fits) return false;
  return start(wanted, row_by_row, wanted.strip);
}

void open() {
  portENTER_CRITICAL(&g_lock);
  g_motion.open();
  portEXIT_CRITICAL(&g_lock);
  g_opened = true;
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
  g_forward = forward;
}

void jump() {
  portENTER_CRITICAL(&g_lock);
  g_motion.jump();
  portEXIT_CRITICAL(&g_lock);
}

bool settled() {
  if (!g_active) return true;
  if (static_cast<uint32_t>(esp_timer_get_time()) - g_last_us > 200000U) {
    give_back();
    return true;
  }
  portENTER_CRITICAL(&g_lock);
  const bool done = g_motion.settled();
  portEXIT_CRITICAL(&g_lock);
  return done;
}

void end() {
  if (!g_active) return;
  g_active = false;
  // The ring has to be filled until its picture is out; then the interrupt
  // hands over by itself.
  if (g_row_by_row) {
    g_ending = true;
  } else {
    hook(false);
  }
}

Report report() { return {g_pictures, g_longest_us, g_late, g_row_by_row}; }

}  // namespace p4_dsi_page_slide

#endif  // CONFIG_IDF_TARGET_ESP32P4
