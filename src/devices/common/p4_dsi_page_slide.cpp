#include "src/devices/common/p4_dsi_page_slide.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <Arduino.h>
#include <Preferences.h>
#include <driver/gptimer.h>
#include <esp_attr.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_memory_utils.h>
#include <esp_private/cache_utils.h>
#include <esp_private/esp_cache_private.h>
#include <esp_private/dw_gdma.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <hal/cache_ll.h>
#include <hal/dw_gdma_ll.h>
#include <soc/mipi_dsi_bridge_struct.h>

#include <cstring>

#include "src/core/firmware/firmware_version.h"
#include "src/devices/common/p4_card_zoom.h"
#include "src/devices/common/p4_dsi_readout.h"
#include "src/devices/common/p4_dsi_slide_frame.h"
#include "src/devices/common/p4_dsi_slide_rows.h"
#include "src/devices/common/p4_frame_copier.h"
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
constexpr uint32_t kTestPictures = 16;

// How the DMA hands a row's pieces to the panel's bridge. The driver's way is
// 2048 bytes for each of the bridge's requests, more than such a piece has.
// Which of these a panel takes is measured, the first that works is used.
struct Kind {
  dw_gdma_burst_items_t items;  // 8 bytes each, for one request
  uint8_t step;                 // pieces are whole numbers of so many pixels
  bool calm;                    // without the bridge's pause after each piece
  const char* name;
};
constexpr Kind kKinds[] = {
    {DW_GDMA_BURST_ITEMS_256, 4, false, "2048"}, {DW_GDMA_BURST_ITEMS_8, 32, false, "64"},
    {DW_GDMA_BURST_ITEMS_4, 16, false, "32"},    {DW_GDMA_BURST_ITEMS_256, 4, true, "2048 calm"},
};
constexpr int kKindCount = sizeof(kKinds) / sizeof(kKinds[0]);
// Up and down a page moves by the kind's step: 32 pixels would jerk.
constexpr int kUprightStep = 16;

// What the channel says about the ring: a piece that was to be told of is
// done, and the DMA waits at a piece without its mark.
constexpr uint32_t kWaits = DW_GDMA_LL_CHANNEL_EVENT_SHADOWREG_OR_LLI_INVALID_ERR;
constexpr uint32_t kRingEvents = DW_GDMA_LL_CHANNEL_EVENT_BLOCK_TFR_DONE | kWaits;
// Where they do not reach the CPU (V2 b16) a timer looks after the ring.
constexpr uint32_t kTickUs = 150;

using AllDone = dw_gdma_trans_done_event_callback_t;
using Invalid = dw_gdma_break_event_callback_t;
using Item = dw_gdma_link_list_item_t;

template <typename T>
T& field(void* object, size_t offset) {
  return *reinterpret_cast<T*>(static_cast<uint8_t*>(object) + offset);
}

Config g_config;
bool g_ready = false;
// Row by row, sideways (two pieces a row) and upright (three): the kind that
// works, -1: none.
int g_sideways_kind = -1;
int g_upright_kind = -1;
int g_card_kind = -1;
bool g_copies = false;  // copies made during a slide do not starve the panel
bool g_beside = false;  // nor does the picture engine that scales a card
int g_ring_kind = -1;
uint32_t g_ring_control = 0;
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
DRAM_ATTR volatile uint32_t g_halves = 0;
DRAM_ATTR volatile uint32_t g_ticks = 0;
DRAM_ATTR portMUX_TYPE g_ring_lock = portMUX_INITIALIZER_UNLOCKED;
DRAM_ATTR volatile bool g_ring_on = false;
DRAM_ATTR volatile bool g_timer_on = false;
bool g_by_timer = false;
gptimer_handle_t g_timer = nullptr;
DRAM_ATTR bool g_plain = false;  // a test of the ring alone: whole bursts
DRAM_ATTR volatile uint32_t g_last_us = 0;
DRAM_ATTR bool (*g_refresh_done)(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void*) = nullptr;
// Row by row only: the geometry and the way.
DRAM_ATTR p4_dsi_slide::Panel g_panel;
DRAM_ATTR PageWay g_way = PageWay::FromRight;
// The old page once more, one to three pixels further on (Moving::at): what
// goes up or down moves by single pixels. Made while the slide already runs,
// two pixels first; until then it goes in steps.
DRAM_ATTR p4_dsi_slide::Moving g_moving;
constexpr uint32_t kShifts[p4_frame_copier::kMostJobs] = {2, 1, 3};
constexpr uint32_t kCopyGuard = 64;  // in front of a copy, a cache line
uint8_t* g_copy[p4_frame_copier::kMostJobs] = {nullptr, nullptr, nullptr};
uint32_t g_copies_seen = 0;
// A card instead of a page: the pictures in which it is smaller.
struct Size {
  card_grow::Rect at;        // on the panel
  uintptr_t picture = 0;     // laid out like a framebuffer, only that place is there
};
DRAM_ATTR bool g_is_card = false;
DRAM_ATTR card_grow::Run g_run;
DRAM_ATTR Size g_sizes[card_grow::kMostSizes];
DRAM_ATTR volatile uint32_t g_sizes_ready = 0;  // a bit for each
uint8_t* g_size_memory[card_grow::kMostSizes] = {nullptr, nullptr, nullptr};
uint32_t g_size_us[card_grow::kMostSizes] = {0, 0, 0};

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

// With g_ring_lock held: the DMA goes on where it waited.
__attribute__((always_inline)) inline void go_on() {
  refill();
  DW_GDMA.ch[g_channel_id].blk_tfr_resumereq0.val = 1;
}

bool IRAM_ATTR half_done(dw_gdma_channel_handle_t, const dw_gdma_trans_done_event_data_t*, void*) {
  g_halves = g_halves + 1;
  portENTER_CRITICAL_ISR(&g_ring_lock);
  refill();
  portEXIT_CRITICAL_ISR(&g_ring_lock);
  return false;
}

// The DMA came to a piece without its mark and waits there.
bool IRAM_ATTR ring_empty(dw_gdma_channel_handle_t, const dw_gdma_break_event_data_t*, void*) {
  g_late = g_late + 1;
  portENTER_CRITICAL_ISR(&g_ring_lock);
  go_on();
  portEXIT_CRITICAL_ISR(&g_ring_lock);
  return false;
}

// The other way to look after the ring, while a slide runs.
bool IRAM_ATTR timer_tick(gptimer_handle_t timer, const gptimer_alarm_event_data_t*, void*) {
  if (!g_ring_on) {
    g_timer_on = false;
    gptimer_stop(timer);
    return false;
  }
  g_ticks = g_ticks + 1;
  portENTER_CRITICAL_ISR(&g_ring_lock);
  if (DW_GDMA.ch[g_channel_id].int_st0.val & kWaits) {
    DW_GDMA.ch[g_channel_id].int_clr0.val = kWaits;
    g_late = g_late + 1;
    go_on();
  } else {
    refill();
  }
  portEXIT_CRITICAL_ISR(&g_ring_lock);
  return false;
}

bool make_timer() {
  if (g_timer) return true;
  gptimer_config_t config = {};
  config.clk_src = GPTIMER_CLK_SRC_DEFAULT;
  config.direction = GPTIMER_COUNT_UP;
  config.resolution_hz = 1000000;
  gptimer_alarm_config_t alarm = {};
  alarm.alarm_count = kTickUs;
  alarm.flags.auto_reload_on_alarm = true;
  gptimer_event_callbacks_t callbacks = {};
  callbacks.on_alarm = timer_tick;
  if (gptimer_new_timer(&config, &g_timer) != ESP_OK) {
    g_timer = nullptr;
    return false;
  }
  return gptimer_register_event_callbacks(g_timer, &callbacks, nullptr) == ESP_OK &&
         gptimer_set_alarm_action(g_timer, &alarm) == ESP_OK && gptimer_enable(g_timer) == ESP_OK;
}

// One aligned word each: the interrupt sees the old one or the new one.
__attribute__((always_inline)) inline void hook_ring(bool on) {
  field<volatile AllDone>(g_channel, kChannelBlockDone) = on ? half_done : nullptr;
  field<volatile Invalid>(g_channel, kChannelInvalid) = on ? ring_empty : nullptr;
}

// The card in one of its sizes, or the whole screen with it or without it.
__attribute__((always_inline)) inline p4_dsi_slide::RowFrame card_frame(int32_t picture) {
  if (picture == card_grow::Run::kWhole) return p4_dsi_slide::compose_whole(g_panel, g_to);
  if (picture == card_grow::Run::kWithout) return p4_dsi_slide::compose_whole(g_panel, g_from);
  return p4_dsi_slide::compose_card(g_panel, g_sizes[picture].at, g_sizes[picture].picture, g_from);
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
      g_ring_on = false;
      return g_driver_done(channel, event, user);
    }
    portENTER_CRITICAL_ISR(&g_lock);
    const int32_t place = g_is_card ? g_run.next(g_sizes_ready) : g_motion.next(now);
    portEXIT_CRITICAL_ISR(&g_lock);
    // The head turns to the new page's when that one will stay, or is mostly in.
    const bool new_head = g_opened && (g_forward || place * 2 > g_length);
    if (g_is_card) {
      g_feed.frame = card_frame(place);
    } else if (!g_plain) {
      g_feed.frame = p4_dsi_slide::compose_rows(g_panel, g_way, place, g_from, g_to, new_head ? g_to : g_from, g_moving);
    }
    portENTER_CRITICAL_ISR(&g_ring_lock);
    g_feed.start([](uint32_t at, uintptr_t from, uint32_t bytes, bool tell, bool last) __attribute__((always_inline)) {
      put_piece(at, from, bytes, tell, last);
    });
    portEXIT_CRITICAL_ISR(&g_ring_lock);
    __sync_synchronize();
    // Here the channel rests. Switched on while it ran, its events never
    // reached the CPU (V2 b16).
    DW_GDMA.ch[g_channel_id].int_clr0.val = kRingEvents;
    DW_GDMA.ch[g_channel_id].int_sig_ena0.val = DW_GDMA.ch[g_channel_id].int_sig_ena0.val | kRingEvents;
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
    dw_gdma_ll_lli_set_next_item_addr(&ring[i], reinterpret_cast<uint32_t>(&g_ring[(i + 1) % kRing]));
    dw_gdma_ll_lli_set_link_list_master_port(&ring[i], DW_GDMA_LL_MASTER_PORT_MEMORY);
  }
  g_ring_control = driver_item.ctrl_lo.val;
  g_ring_kind = -1;
  dmac_chn_ctl1_reg_t marks;
  marks.val = driver_item.ctrl_hi.val;
  marks.ioc_blktfr = 0;
  marks.shadowreg_or_lli_last = 0;
  marks.shadowreg_or_lli_valid = 1;
  g_ring_marks = marks.val;
  return true;
}

// While the DMA is not on the ring.
void use_kind(int kind) {
  if (kind == g_ring_kind) return;
  g_ring_kind = kind;
  dmac_chn_ctl0_reg_t control;
  control.val = g_ring_control;
  control.dst_msize = kKinds[kind].items;
  for (uint32_t i = 0; i < kRing; ++i) g_ring_uncached[i].ctrl_lo.val = control.val;
  MIPI_DSI_BRIDGE.dma_frame_interval.dma_frame_interval_en = kKinds[kind].calm ? 0 : 1;
}

// The driver sends pictures again.
bool panel_runs() {
  const uint32_t before = p4_dsi_readout::g_last_refresh_us;
  delay(80);
  return p4_dsi_readout::g_last_refresh_us != before;
}

// What a trial tests, and what is given up when the panel stops at it.
enum class What : uint8_t { Ring, Sideways, Upright, Card, Copies };
void start_over(What broken);

// The panel stopped asking for pictures: the driver takes over again and the
// slide stays off until the next start.
void give_back(bool announce = true) {
  const uint32_t shown = field<uint8_t>(static_cast<void*>(g_config.panel), kPanelShownIndex);
  g_ring_on = false;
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
  if (!announce) return;
  Serial.printf("[Slide/%s] The panel stopped after %lu pictures, slide off until the restart\n",
                g_config.device_name, static_cast<unsigned long>(g_pictures));
  if (!panel_runs()) start_over(g_is_card ? What::Card : g_copy[0] ? What::Copies : What::Ring);
}

// After end() the ring's last picture is still going out.
bool wait_for_driver() {
  for (const uint32_t started = millis(); g_ending && millis() - started < 60;) delay(1);
  if (!g_ending) return true;
  give_back();
  return false;
}

// After a slide nothing reads its copies any more.
void drop_copies() {
  if (!g_copy[0] && !g_copy[1] && !g_copy[2]) return;
  p4_frame_copier::cancel();
  Serial.printf("[Slide/%s] Copies of the page: %lu of 3 ready in %lu us\n", g_config.device_name,
                static_cast<unsigned long>(p4_frame_copier::done()), static_cast<unsigned long>(p4_frame_copier::took_us()));
  for (uint8_t*& copy : g_copy) {
    heap_caps_free(copy);
    copy = nullptr;
  }
}

// Of the page that will move. No memory for one: it goes in larger steps.
void make_copies() {
  p4_frame_copier::Job jobs[p4_frame_copier::kMostJobs];
  uint32_t count = 0;
  g_copies_seen = 0;
  for (uint32_t i = 0; i < p4_frame_copier::kMostJobs; ++i) {
    g_copy[i] = static_cast<uint8_t*>(heap_caps_aligned_alloc(64, g_frame_bytes + kCopyGuard, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!g_copy[i]) break;
    memset(g_copy[i], 0, kCopyGuard);
    esp_cache_msync(g_copy[i], kCopyGuard, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
    jobs[count].to = g_copy[i] + kCopyGuard;
    jobs[count].from = g_from + kShifts[i] * p4_dsi_slide::kPixelBytes;
    jobs[count].bytes = g_frame_bytes;
    ++count;
  }
  if (!count || !p4_frame_copier::start(jobs, count)) drop_copies();
}

// Those that are complete take part from the next picture on.
void take_copies() {
  if (!g_copy[0]) return;
  for (const uint32_t ready = p4_frame_copier::done(); g_copies_seen < ready; ++g_copies_seen) {
    g_moving.at[kShifts[g_copies_seen]] = reinterpret_cast<uintptr_t>(g_copy[g_copies_seen] + kCopyGuard);
  }
}

void set_panel(const Start& start, int kind) {
  g_panel.width = static_cast<int32_t>(g_row_bytes / p4_dsi_slide::kPixelBytes);
  g_panel.rows = static_cast<int32_t>(g_rows);
  g_panel.head = kind >= 0 ? start.head : 0;
  g_panel.flipped = start.flipped;
  g_panel.step = kind >= 0 ? kKinds[kind].step : p4_dsi_slide::kStep;
}

// The longest cache line this chip can be set to, and the one it has.
constexpr size_t kPictureAlign = 128;
size_t cache_line() {
  static size_t line = 0;
  if (!line && esp_cache_get_alignment(MALLOC_CAP_SPIRAM, &line) != ESP_OK) line = 64;
  return line ? line : 64;
}

const card_grow::Sizes& sizes_of(const card_grow::Card& card) {
  return card_grow::sizes_for(p4_dsi_readout::g_refresh_period_us, card.rect.w * card.rect.h);
}

void drop_sizes() {
  uint32_t made = 0;
  for (uint32_t i = 0; i < card_grow::kMostSizes; ++i) {
    if (g_size_memory[i]) ++made;
  }
  if (!made) return;
  g_sizes_ready = 0;
  Serial.printf("[Slide/%s] Card scaled %lu times: %lu, %lu, %lu us\n", g_config.device_name, static_cast<unsigned long>(made),
                static_cast<unsigned long>(g_size_us[0]), static_cast<unsigned long>(g_size_us[1]),
                static_cast<unsigned long>(g_size_us[2]));
  for (uint32_t i = 0; i < card_grow::kMostSizes; ++i) {
    heap_caps_free(g_size_memory[i]);
    g_size_memory[i] = nullptr;
    g_size_us[i] = 0;
  }
}

// What the DMA wrote there, not what the cache still holds.
void read_anew(const void* at, size_t bytes) {
  const uintptr_t line = cache_line();
  const uintptr_t from = reinterpret_cast<uintptr_t>(at) & ~(line - 1);
  const uintptr_t end = (reinterpret_cast<uintptr_t>(at) + bytes + line - 1) & ~(line - 1);
  esp_cache_msync(reinterpret_cast<void*>(from), end - from, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
}

// The whole card once more in one of its sizes, its round corners over the
// screen without it. Waits for the engine.
bool make_size(const Start& start, uint32_t index) {
  const int32_t of16 = sizes_of(start.card).of16[index];
  const card_grow::Rect small = card_grow::shrunk(start.card.rect, start.card.from, of16, p4_dsi_slide::kStep, false);
  const card_grow::Rect at = p4_dsi_slide::panel_rect(g_panel, small);
  const size_t bytes = (static_cast<size_t>(at.h) * g_row_bytes + kPictureAlign - 1) & ~(kPictureAlign - 1);
  uint8_t* const memory = static_cast<uint8_t*>(heap_caps_aligned_alloc(kPictureAlign, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!memory) return false;
  p4_card_zoom::Job job;
  job.from = start.to;
  job.width = g_panel.width;
  job.rows = g_panel.rows;
  job.source = p4_dsi_slide::panel_rect(g_panel, start.card.rect);
  job.to = reinterpret_cast<uint16_t*>(memory);
  job.first_row = at.y;
  job.to_rows = at.h;
  job.to_bytes = bytes;
  job.at = at;
  job.of16 = of16;
  if (!p4_card_zoom::start(job, g_config.ppa())) {
    heap_caps_free(memory);
    return false;
  }
  if (p4_card_zoom::wait() == p4_card_zoom::State::Hung) start_over(What::Card);
  g_size_memory[index] = memory;
  g_size_us[index] = p4_card_zoom::took_us();
  // Unsigned: the picture's rows before the first one are not there.
  const uintptr_t picture = reinterpret_cast<uintptr_t>(memory) - static_cast<uintptr_t>(at.y) * g_row_bytes;
  const int32_t radius = start.card.radius * of16 / 16;
  if (radius > 0) {
    const size_t rim = static_cast<size_t>(radius < at.h ? radius : at.h) * g_row_bytes;
    const uintptr_t under = reinterpret_cast<uintptr_t>(start.from);
    for (const int32_t row : {at.y, at.y + at.h - static_cast<int32_t>(rim / g_row_bytes)}) {
      const uintptr_t offset = static_cast<uintptr_t>(row) * g_row_bytes;
      read_anew(reinterpret_cast<const void*>(under + offset), rim);
      read_anew(reinterpret_cast<const void*>(picture + offset), rim);
    }
    p4_dsi_slide::round_corners(reinterpret_cast<uint16_t*>(picture), reinterpret_cast<const uint16_t*>(under), g_panel.width, at, radius);
    for (const int32_t row : {at.y, at.y + at.h - static_cast<int32_t>(rim / g_row_bytes)}) {
      esp_cache_msync(reinterpret_cast<void*>(picture + static_cast<uintptr_t>(row) * g_row_bytes), rim,
                      ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_UNALIGNED);
    }
  }
  g_sizes[index].at = at;
  g_sizes[index].picture = picture;
  __sync_synchronize();
  g_sizes_ready = g_sizes_ready | 1U << index;
  return true;
}

// For a test: the cards of this panel in all their sizes, one after the other.
bool scale_black(uint32_t& next, uint8_t* to, uint32_t& longest_us) {
  const p4_card_zoom::State state = p4_card_zoom::state();
  if (state == p4_card_zoom::State::Hung) return false;
  if (state == p4_card_zoom::State::Busy) return true;
  if (next && p4_card_zoom::took_us() > longest_us) longest_us = p4_card_zoom::took_us();
  const int32_t w = g_panel.rows, h = g_panel.width;
  const int32_t side = (w < h ? w : h) / 4 * 4;
  const card_grow::Card cards[] = {
      {{(w - side) / 2, 0, side, side}, {}, card_grow::From::Middle, 0, true},
      {{w / 2, 64, w / 2 - 16, h * 2 / 3 / 4 * 4}, {}, card_grow::From::TopRight, 0, true},
      {{16, 64, w / 2 + 8, h * 4 / 9 / 4 * 4}, {}, card_grow::From::TopLeft, 0, true},
      {{0, 0, w, h}, {}, card_grow::From::Middle, 0, true},
  };
  const card_grow::Card& card = cards[next / card_grow::kMostSizes % 4];
  const card_grow::Sizes& sizes = sizes_of(card);
  const int32_t of16 = sizes.of16[next % card_grow::kMostSizes % sizes.count];
  p4_card_zoom::Job job;
  job.from = g_config.framebuffers[0];
  job.width = h;
  job.rows = w;
  job.source = p4_dsi_slide::panel_rect(g_panel, card.rect);
  job.to = reinterpret_cast<uint16_t*>(to);
  job.to_rows = w;
  job.to_bytes = g_frame_bytes;
  job.at = p4_dsi_slide::panel_rect(g_panel, card_grow::shrunk(card.rect, card.from, of16, p4_dsi_slide::kStep, false));
  job.of16 = of16;
  if (p4_card_zoom::start(job, g_config.ppa())) ++next;
  return true;
}

bool start(const Start& start, int kind, int32_t strip) {
  const bool row_by_row = kind >= 0;
  if (!wait_for_driver()) return false;
  if (field<AllDone>(g_channel, kChannelAllDone) != g_driver_done) return false;  // somebody else has it
  g_from = reinterpret_cast<const uint8_t*>(start.from);
  g_to = reinterpret_cast<const uint8_t*>(start.to);
  g_way = start.way;
  g_after = (start.way == PageWay::FromRight) != start.flipped;
  set_panel(start, kind);
  // Nothing reads the last slide's copies: its ring has ended.
  g_moving = p4_dsi_slide::Moving();
  drop_copies();
  if (!start.is_card) drop_sizes();
  g_is_card = start.is_card;
  g_length = p4_dsi_slide::way_length(g_panel, start.way);
  // The ring alone sends the same picture in whole bursts.
  g_feed.rows = g_plain ? static_cast<int32_t>(g_frame_bytes / p4_dsi_slide::kBurstBytes) : g_panel.rows;
  g_feed.row_bytes = g_plain ? p4_dsi_slide::kBurstBytes : g_row_bytes;
  g_row_by_row = row_by_row;
  g_opened = false;
  g_forward = false;
  g_pictures = 0;
  g_longest_us = 0;
  g_late = 0;
  g_halves = 0;
  if (row_by_row) use_kind(kind);
  portENTER_CRITICAL(&g_lock);
  if (start.is_card) g_run.begin(start.card.opening, sizes_of(start.card).count);
  else g_motion.begin(g_length, strip);
  portEXIT_CRITICAL(&g_lock);
  // A first picture for an interrupt that finds the cache off.
  g_items[0]->sar_lo.sar0 = reinterpret_cast<uint32_t>(start.from);
  g_items[0]->block_ts_lo.block_ts = g_frame_bytes / 8 - 1;
  g_used = 1;
  g_ticks = 0;
  if (row_by_row) {
    hook_ring(true);
    g_ring_on = true;
    if (g_by_timer && !g_timer_on) {
      g_timer_on = true;
      gptimer_start(g_timer);
    }
  }
  g_last_us = static_cast<uint32_t>(esp_timer_get_time());
  g_active = true;
  hook(true);
  return true;
}

constexpr const char* kWhat[] = {"ring alone", "sideways", "up and down", "cards scaled beside it", "copies beside it"};
constexpr uint8_t kWhatCount = sizeof(kWhat) / sizeof(kWhat[0]);

// One test, as it is kept and logged. The second half says where the DMA
// stood when no picture came any more.
struct Trial {
  uint8_t what = 0;
  uint8_t kind = 0;
  uint8_t ok = 0;
  uint8_t dry = 0;
  uint8_t by_timer = 0;
  uint16_t lowest = 0;    // what the bridge still had at least, in 8 bytes
  uint32_t copy_us = 0;   // for one framebuffer, or the longest card
  uint16_t pictures = 0;
  uint16_t waits = 0;
  uint32_t longest_us = 0;
  uint32_t halves = 0;    // the channel's messages
  uint32_t ticks = 0;     // the timer's
  uint32_t signals = 0;   // the channel's events that may interrupt
  uint16_t rescued = 0;   // how often the test itself had to help the DMA on
  uint8_t stopped = 0;
  uint8_t channels_on = 0;
  uint16_t piece = 0;     // in the ring; 65535: elsewhere
  uint16_t marked = 0;    // pieces of the ring that may still be sent
  uint16_t row = 0;       // the next one for the ring
  uint16_t sent = 0;      // of the piece, in 8 bytes
  uint16_t left = 0;      // in the DMA's FIFO
  uint16_t bridge = 0;    // in the bridge's
  uint32_t events = 0;    // the channel's that nobody took
};

void note_stop(Trial& trial) {
  constexpr uint32_t kValidMark = 1U << 31;
  const auto& channel = DW_GDMA.ch[g_channel_id];
  const uint32_t at = channel.llp0.val & ~63U;
  const uint32_t ring = reinterpret_cast<uint32_t>(g_ring);
  trial.stopped = 1;
  trial.piece = at >= ring && at < ring + kRing * sizeof(Item) ? (at - ring) / sizeof(Item) : 65535;
  trial.sent = channel.status0.cmpltd_blk_tfr_size;
  trial.left = channel.status1.data_left_in_fifo;
  trial.events = channel.int_st0.val;
  trial.channels_on = DW_GDMA.chen0.val & 0x0FU;
  trial.bridge = MIPI_DSI_BRIDGE.fifo_flow_status.raw_buf_depth;
  trial.row = g_feed.row;
  for (uint32_t i = 0; i < kRing; ++i) {
    if (g_ring_uncached[i].ctrl_hi.val & kValidMark) ++trial.marked;
  }
}

// The DMA waits and nobody came.
bool help_on() {
  bool helped = false;
  portENTER_CRITICAL(&g_ring_lock);
  if (DW_GDMA.ch[g_channel_id].int_st0.val & kWaits) {
    DW_GDMA.ch[g_channel_id].int_clr0.val = kWaits;
    go_on();
    helped = true;
  }
  portEXIT_CRITICAL(&g_ring_lock);
  return helped;
}

// Lets the DMA show black pictures from the ring while the CPU keeps the
// memory busy. ok: it kept the panel's pace, and the panel never ran dry.
Trial try_ring(What what, int kind, uint32_t period_us) {
  Trial trial;
  trial.what = static_cast<uint8_t>(what);
  trial.kind = static_cast<uint8_t>(kind);
  trial.by_timer = g_by_timer;
  trial.lowest = 65535;
  constexpr size_t kLoad = 128 * 1024;
  uint8_t* load = static_cast<uint8_t*>(heap_caps_malloc(2 * kLoad, MALLOC_CAP_SPIRAM));
  const bool copies = what == What::Copies, cards = what == What::Card;
  uint8_t* copy = copies || cards ? static_cast<uint8_t*>(heap_caps_aligned_alloc(kPictureAlign, g_frame_bytes, MALLOC_CAP_SPIRAM)) : nullptr;
  if ((copies || cards) && !copy) {
    heap_caps_free(load);
    return trial;
  }
  Start black;
  black.from = g_config.framebuffers[0];
  black.to = g_config.framebuffers[1];
  black.way = what == What::Upright || copies || cards ? PageWay::FromBelow : PageWay::FromRight;
  black.head = static_cast<int32_t>(g_row_bytes / p4_dsi_slide::kPixelBytes) / 6 / 32 * 32;
  const bool reported = MIPI_DSI_BRIDGE.int_ena.underrun_int_ena;
  MIPI_DSI_BRIDGE.int_ena.underrun_int_ena = 0;
  MIPI_DSI_BRIDGE.int_clr.underrun_int_clr = 1;
  g_plain = what == What::Ring;
  if (g_plain) {
    // Pieces as long as the driver's bursts: only the ring is new.
    g_feed.frame = p4_dsi_slide::RowFrame();
    g_feed.frame.count = 1;
    g_feed.frame.bands[0].end = 1 << 30;
    g_feed.frame.bands[0].count = 1;
    g_feed.frame.bands[0].pieces[0].base = reinterpret_cast<uintptr_t>(black.from);
    g_feed.frame.bands[0].pieces[0].bytes = p4_dsi_slide::kBurstBytes;
  }
  bool ran = start(black, kind, 0);
  if (ran) {
    open();
    follow(g_length / 2 + 20, static_cast<uint32_t>(esp_timer_get_time()), true);
    uint32_t scaled = 0;
    // A DMA that waits for nobody is helped on: stopped in the middle of a
    // picture the panel may stay blue (V2 b16).
    size_t at = 0;
    while (g_pictures < kTestPictures && static_cast<uint32_t>(esp_timer_get_time()) - g_last_us < 6 * period_us) {
      constexpr size_t kPiece = 8 * 1024;
      if (load) memcpy(load + at, load + kLoad + at, kPiece);
      at = (at + kPiece) % kLoad;
      if (help_on()) ++trial.rescued;
      const uint16_t depth = MIPI_DSI_BRIDGE.fifo_flow_status.raw_buf_depth;
      if (g_pictures > 2 && depth < trial.lowest) trial.lowest = depth;
      if (cards && !scale_black(scaled, copy, trial.copy_us)) break;  // the engine hangs
      if (copies && !p4_frame_copier::busy()) {
        if (p4_frame_copier::done()) trial.copy_us = p4_frame_copier::took_us();
        const p4_frame_copier::Job job = {copy, reinterpret_cast<const uint8_t*>(black.from) + 2, g_frame_bytes};
        if (!p4_frame_copier::start(&job, 1)) break;
      }
    }
    trial.pictures = g_pictures;
    trial.longest_us = g_longest_us;
    trial.waits = g_late;
    trial.halves = g_halves;
    trial.ticks = g_ticks;
    trial.signals = DW_GDMA.ch[g_channel_id].int_sig_ena0.val;
    trial.dry = MIPI_DSI_BRIDGE.int_raw.underrun_int_raw;
    ran = g_pictures >= kTestPictures;
    if (ran) {
      end();
      for (const uint32_t started = millis(); g_ending && millis() - started < 60;) help_on();
      ran = !g_ending;
    }
    if (!ran) {
      note_stop(trial);
      give_back(false);
    }
    g_ready = true;
    delay(4 * period_us / 1000);
  }
  g_plain = false;
  MIPI_DSI_BRIDGE.int_clr.underrun_int_clr = 1;
  MIPI_DSI_BRIDGE.int_ena.underrun_int_ena = reported;
  if (copies) p4_frame_copier::cancel();
  // An engine that hangs keeps its memory.
  if (!cards || p4_card_zoom::wait() != p4_card_zoom::State::Hung) heap_caps_free(copy);
  heap_caps_free(load);
  trial.ok = ran && (!cards || trial.copy_us) && !trial.dry && !trial.rescued && trial.waits <= 2 && trial.longest_us <= period_us + period_us / 20;
  return trial;
}

// The tests run once for a firmware, at its first start: a panel that ran dry
// may show its picture beside its place until the next start, which then finds
// the answers here. A test that never came to its end (`count` without
// `finished`) leaves everything off, one of the last two only its own part.
constexpr uint32_t kMostTrials = 14;
constexpr uint32_t kRowsTested = 1;
constexpr uint32_t kAllTested = 2;
struct Tested {
  uint32_t firmware = 0;
  uint32_t finished = 0;
  uint32_t period_us = 0;
  uint32_t count = 0;
  int32_t sideways = -1;
  int32_t upright = -1;
  int32_t card = -1;
  uint32_t copies = 0;
  uint32_t pace = 0;       // of the copies (p4_frame_copier.h)
  uint32_t card_tried = 0;
  uint32_t beside = 0;     // cards are scaled while the panel shows them
  uint32_t paces_tried = 0;
  uint32_t by_timer = 0;
  Trial trials[kMostTrials];
};
constexpr char kTestedSpace[] = "page_slide";
constexpr char kTestedKey[] = "ways";
Tested g_tested;

uint32_t firmware_mark() {
  uint32_t mark = 2166136261U;
  for (const char* c = FW_VERSION; *c; ++c) mark = (mark ^ static_cast<uint8_t>(*c)) * 16777619U;
  return mark;
}

void test_once(uint32_t period_us, Tested& tested, bool& kept) {
  Preferences store;
  const bool open = store.begin(kTestedSpace, false);
  kept = open && store.getBytesLength(kTestedKey) == sizeof(tested) &&
         store.getBytes(kTestedKey, &tested, sizeof(tested)) == sizeof(tested) && tested.firmware == firmware_mark() &&
         tested.count <= kMostTrials;
  const auto keep = [&] {
    if (open) store.putBytes(kTestedKey, &tested, sizeof(tested));
  };
  const auto run = [&](What what, int kind) {
    if (tested.count >= kMostTrials) return false;
    Trial& trial = tested.trials[tested.count++];
    trial.what = static_cast<uint8_t>(what);
    trial.kind = static_cast<uint8_t>(kind);
    keep();
    trial = try_ring(what, kind, period_us);
    return trial.ok != 0;
  };
  if (!kept) {
    tested = Tested();
    tested.firmware = firmware_mark();
    tested.period_us = period_us;
    // The ring alone, looked after by the channel's own messages or, where
    // they do not come, by a timer.
    g_by_timer = false;
    bool looked_after = run(What::Ring, 0);
    if (!looked_after && make_timer()) {
      g_by_timer = true;
      looked_after = run(What::Ring, 0);
    }
    tested.by_timer = g_by_timer;
    for (int kind = 0; kind < kKindCount && looked_after && tested.sideways < 0; ++kind) {
      if (run(What::Sideways, kind)) tested.sideways = kind;
    }
    for (int kind = 0; kind < kKindCount && tested.sideways >= 0 && tested.upright < 0; ++kind) {
      if (kKinds[kind].step <= kUprightStep && run(What::Upright, kind)) tested.upright = kind;
    }
    if (!panel_runs()) start_over(What::Ring);
    // What works is kept before the rest is tried.
    tested.finished = kRowsTested;
    keep();
  }
  g_by_timer = tested.by_timer != 0;
  if (!tested.finished) tested.sideways = tested.upright = tested.card = -1;
  if (kept && tested.sideways >= 0 && g_by_timer && !make_timer()) tested.sideways = tested.upright = tested.card = -1;

  // The rest, each noted before it runs: where the panel or the start ends at
  // one, the next start goes on with the one after it.
  const bool rows = tested.upright >= 0 && kKinds[tested.upright].step == p4_dsi_slide::kStep;
  const auto go_on = [&] {
    keep();
    if (panel_runs() && p4_card_zoom::state() != p4_card_zoom::State::Hung) return;
    Serial.printf("[Slide/%s] The panel stopped at a test: restart, the tests go on after it\n", g_config.device_name);
    delay(100);
    esp_restart();
  };
  if (tested.finished == kRowsTested && rows && !tested.card_tried && g_config.ppa) {
    tested.card_tried = 1;
    tested.beside = run(What::Card, tested.upright);
    // A panel that ran dry beside the engine gets the pictures made before.
    if (p4_card_zoom::state() != p4_card_zoom::State::Hung) tested.card = tested.upright;
    go_on();
  }
  while (tested.finished == kRowsTested && rows && !tested.copies && tested.paces_tried < p4_frame_copier::kPaces &&
         p4_frame_copier::init()) {
    tested.pace = tested.paces_tried++;
    p4_frame_copier::set_pace(tested.pace);
    tested.copies = run(What::Copies, tested.upright);
    go_on();
  }
  if (tested.finished) tested.finished = kAllTested;
  keep();
  if (open) store.end();
  if (tested.copies) {
    if (p4_frame_copier::init()) p4_frame_copier::set_pace(tested.pace);
    else tested.copies = 0;
  }
}

// Nothing but a restart brings the panel's picture back. It finds the rows
// switched off, so there is only one.
void start_over(What broken) {
  g_tested.finished = kAllTested;
  if (broken == What::Copies) g_tested.copies = 0;
  else g_tested.card = -1;
  if (broken < What::Card) g_tested.sideways = g_tested.upright = -1;
  Preferences store;
  if (store.begin(kTestedSpace, false)) {
    store.putBytes(kTestedKey, &g_tested, sizeof(g_tested));
    store.end();
  }
  Serial.printf("[Slide/%s] The panel shows nothing any more: restart, %s from now on\n", g_config.device_name,
                broken == What::Copies ? "up and down in steps" : broken == What::Card ? "cards without their movement" : "the head moves along");
  delay(100);
  esp_restart();
}

// Slowly: the start's log loses lines that come at once.
void log_trials(const Tested& tested) {
  for (uint32_t i = 0; i < tested.count; ++i) {
    const Trial& t = tested.trials[i];
    const char* what = kWhat[t.what < kWhatCount ? t.what : 0];
    const char* kind = kKinds[t.kind < kKindCount ? t.kind : 0].name;
    if (tested.finished < kAllTested && i + 1 == tested.count && !t.pictures) {
      Serial.printf("[Slide/%s] Test %s, %s bytes: the start ended here\n", g_config.device_name, what, kind);
      break;
    }
    Serial.printf("[Slide/%s] Test %s, %s bytes, by %s: %s, %u pictures, longest %lu us, messages %lu, ticks %lu, waits %u, "
                  "helped %u, dry %u, bridge at least %u, a picture %lu us, signals 0x%lx\n",
                  g_config.device_name, what, kind, t.by_timer ? "a timer" : "messages",
                  t.ok ? "ok" : t.stopped ? "stopped" : "no", t.pictures, static_cast<unsigned long>(t.longest_us),
                  static_cast<unsigned long>(t.halves), static_cast<unsigned long>(t.ticks), t.waits, t.rescued, t.dry,
                  t.lowest, static_cast<unsigned long>(t.copy_us), static_cast<unsigned long>(t.signals));
    delay(12);
    if (!t.stopped) continue;
    Serial.printf("[Slide/%s]   piece %u, %u marked, next row %u, sent %u, left %u, bridge %u, channels 0x%x, events 0x%08lx\n",
                  g_config.device_name, t.piece, t.marked, t.row, t.sent, t.left, t.bridge, t.channels_on,
                  static_cast<unsigned long>(t.events));
    delay(12);
  }
}

bool refuse(const char* what) {
  Serial.printf("[Slide/%s] Off: %s is not where this ESP-IDF keeps it\n", g_config.device_name, what);
  return false;
}

}  // namespace

bool init(const Config& config) {
  g_config = config;
  g_ready = false;
  g_sideways_kind = g_upright_kind = g_card_kind = -1;
  g_copies = false;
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
  Tested& tested = g_tested;
  bool kept = false;
  if (period_us && make_ring(*driver_item)) {
    test_once(period_us, tested, kept);
    log_trials(tested);
    // The bridge as the driver left it, until a slide needs its kind.
    MIPI_DSI_BRIDGE.dma_frame_interval.dma_frame_interval_en = 1;
    g_ring_kind = -1;
    g_sideways_kind = tested.sideways;
    g_upright_kind = tested.upright;
    g_card_kind = tested.card;
    g_copies = tested.copies != 0;
    g_beside = tested.beside != 0;
  }
  if (g_sideways_kind < 0 && g_ring) {
    heap_caps_free(g_ring);
    g_ring = nullptr;
    g_ring_uncached = nullptr;
  }
  Serial.printf("[Slide/%s] Ready (%s, by %s): picture every %lu us, head %s%s, up and down %s%s%s, cards %s%s\n", config.device_name,
                kept ? "known" : "tested", g_by_timer ? "a timer" : "messages", static_cast<unsigned long>(period_us), g_sideways_kind >= 0 ? "stays, bytes " : "moves along",
                g_sideways_kind >= 0 ? kKinds[g_sideways_kind].name : "", g_upright_kind >= 0 ? "yes, bytes " : "no",
                g_upright_kind >= 0 ? kKinds[g_upright_kind].name : "",
                g_upright_kind < 0 ? "" : g_copies ? ", by one pixel" : ", in steps", g_card_kind >= 0 ? "yes" : "no",
                g_card_kind < 0 || g_beside ? "" : ", scaled before");
  return true;
}

bool ready(PageWay way) { return g_ready && (!way_is_upright(way) || g_upright_kind >= 0); }
bool cards_ready() { return g_ready && g_card_kind >= 0 && g_copies; }
bool active() { return g_active; }

bool begin(const Start& wanted) {
  if (!ready(wanted.way) || g_active || !wanted.from || !wanted.to) return false;
  // A head that is no whole number of the kind's steps moves along with its page.
  const bool upright = way_is_upright(wanted.way);
  int kind = upright ? g_upright_kind : wanted.head > 0 ? g_sideways_kind : -1;
  if (kind >= 0 && (wanted.head < 0 || wanted.head % kKinds[kind].step ||
                    wanted.head >= static_cast<int32_t>(g_row_bytes / p4_dsi_slide::kPixelBytes))) {
    kind = -1;
  }
  if (upright && kind < 0) return false;
  if (!start(wanted, kind, wanted.strip)) return false;
  if (upright && g_copies) make_copies();
  return true;
}

bool begin_card(const Start& wanted) {
  if (!cards_ready() || g_active || !wanted.from || !wanted.to || !wanted.is_card || !wait_for_driver()) return false;
  drop_sizes();
  set_panel(wanted, g_card_kind);
  const card_grow::Card& card = wanted.card;
  const uint32_t count = sizes_of(card).count;
  // In the order they are shown.
  const auto nth = [&](uint32_t i) { return card.opening ? i : count - 1 - i; };
  const uint32_t first = g_beside ? 1 : count;
  for (uint32_t i = 0; i < first; ++i) {
    if (make_size(wanted, nth(i))) continue;
    drop_sizes();
    return false;
  }
  if (!start(wanted, g_card_kind, 0)) return false;
  for (uint32_t i = first; i < count; ++i) {
    if (make_size(wanted, nth(i))) continue;
    portENTER_CRITICAL(&g_lock);
    g_run.jump();
    portEXIT_CRITICAL(&g_lock);
    break;
  }
  return true;
}

void service() {
  if (g_active) {
    take_copies();
  } else if (!g_ending && !g_ring_on) {
    drop_copies();
    drop_sizes();
  }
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
  take_copies();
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
  const bool done = g_is_card ? g_run.done() : g_motion.settled();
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
