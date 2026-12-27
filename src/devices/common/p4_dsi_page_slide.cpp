#include "src/devices/common/p4_dsi_page_slide.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <Arduino.h>
#include <Preferences.h>
#include <driver/gptimer.h>
#include <esp_attr.h>
#include <esp_cache.h>
#include <esp_heap_caps.h>
#include <esp_idf_version.h>
#include <esp_memory_utils.h>
#include <esp_private/cache_utils.h>
#include <esp_private/dw_gdma.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <freertos/FreeRTOS.h>
#include <hal/cache_ll.h>
#include <hal/dw_gdma_ll.h>
#include <hal/efuse_hal.h>
#include <soc/mipi_dsi_bridge_struct.h>

#include <cstring>

#include "src/core/firmware/firmware_version.h"
#include "src/devices/common/display_slide.h"
#include "src/devices/common/interrupt_time.h"
#include "src/devices/common/p4_dsi_readout.h"
#include "src/devices/common/p4_dsi_slide_frame.h"
#include "src/devices/common/p4_dsi_slide_rows.h"
#include "src/devices/common/p4_slide_tests.h"
#include "src/devices/common/p4_frame_copier.h"
#include "src/devices/common/p4_work_slide.h"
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
  bool grouped;                 // the bridge is told that a picture has many
  const char* name;
};
// Their places are kept in NVS: new ones go to the end. An ESP32-P4 v3.2 stops
// asking after some six pieces sent the first way (Waveshare 5-inch,
// 2026-12-25). The chip's manual (1.0, 44.4.1) wants the bridge told that a
// picture has more than one: grouped. Which of them it takes is not known yet.
constexpr Kind kKinds[] = {
    {DW_GDMA_BURST_ITEMS_256, 4, false, false, "2048"}, {DW_GDMA_BURST_ITEMS_8, 32, false, false, "64"},
    {DW_GDMA_BURST_ITEMS_4, 16, false, false, "32"},    {DW_GDMA_BURST_ITEMS_256, 4, true, false, "2048 calm"},
    {DW_GDMA_BURST_ITEMS_256, 4, false, true, "2048 grouped"}, {DW_GDMA_BURST_ITEMS_256, 4, true, true, "2048 grouped calm"},
};
constexpr int kKindCount = sizeof(kKinds) / sizeof(kKinds[0]);
// Tried in this order: the manual's way first, and a page moves best in the
// smallest steps.
constexpr uint8_t kKindOrder[] = {0, 4, 5, 3, 1, 2};
static_assert(sizeof(kKindOrder) == kKindCount && kKinds[p4_slide_tests::kGrouped].grouped, "every kind has its turn");
// The bridge counts to 15 pieces and starts again. A picture has to have a
// whole number of such groups, or the panel stays on one color.
constexpr uint32_t kGroup = 15;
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
bool g_whole_bursts = false;   // a picture is a whole number of the bridge's requests
bool g_whole_rows = false;     // three pieces a picture are possible here
uint32_t g_plain_bytes = 0;    // a piece of the test of the ring alone
// Row by row, sideways (two pieces a row) and upright (three): the kind that
// works, -1: none.
int g_sideways_kind = -1;
int g_upright_kind = -1;
bool g_no_cards = false;  // the panel stopped at one before
bool g_copies = false;  // copies made during a slide do not starve the panel
int g_ring_kind = -1;
uint32_t g_ring_control = 0;
// The bridge's way with pieces: the driver's, and the one of the ring's kind.
// Changed only while the channel rests between two pictures.
struct BridgeWay {
  uint32_t block = 0;
  uint32_t interval = 0;
  uint32_t flow = 0;
};
DRAM_ATTR bool g_whole_grouped = false;  // the bridge is told of the short list's pieces
// Every picture put together in memory (p4_work_slide.h): the way of a panel
// that takes a few large pieces only, for all a slide can do.
bool g_work_ready = false;
DRAM_ATTR bool g_work = false;  // this slide
DRAM_ATTR p4_work_slide::Shown g_work_shown;
volatile bool g_work_behind = false;  // the last picture is not quite where the page is
bool g_work_trial = false;
DRAM_ATTR BridgeWay g_driver_way;
DRAM_ATTR BridgeWay g_ring_way;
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
DRAM_ATTR bool g_still = false;  // a test: the picture on show stays (stand_still())
DRAM_ATTR volatile uint32_t g_last_us = 0;
DRAM_ATTR bool (*g_refresh_done)(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void*) = nullptr;
// Row by row only: the geometry and the way.
DRAM_ATTR p4_dsi_slide::Panel g_panel;
DRAM_ATTR PageWay g_way = PageWay::FromRight;
// A page once more, one to three pixels further on (Moving::at): what goes
// along the panel's rows moves by single pixels. That is the old page where it
// goes up or down on a panel that stands inside, or off to the side on one that
// lies as the screen does, and there both pages where they go beside each other (Waveshare 4B: 4 and 8
// pixels in turn under a slow finger, video 2026-12-26). Made while the slide
// already runs, two pixels first, the new page's once it is drawn; until then
// it goes in steps.
DRAM_ATTR p4_dsi_slide::Moving g_moving;
DRAM_ATTR p4_dsi_slide::Moving g_coming;
constexpr uint32_t kShifts[p4_frame_copier::kMostJobs] = {2, 1, 3};
constexpr uint32_t kCopyGuard = 64;  // in front of a copy, a cache line
// What a slide leaves of the PSRAM while it has its copies.
constexpr size_t kCopyReserve = 2 * 1024 * 1024;
uint8_t* g_copy[2][p4_frame_copier::kMostJobs] = {};  // of the old page and of the new one
uint32_t g_copied = 0;  // the page whose copies are being made
uint32_t g_copies_seen = 0;
bool g_both = false;    // both pages move along the rows
// A card instead of a page: the parts of it that are uncovered, on the panel.
struct Window {
  card_grow::Rect at;
  card_grow::Rounding rounding;
};
DRAM_ATTR bool g_is_card = false;
DRAM_ATTR card_grow::Run g_run;
DRAM_ATTR Window g_windows[card_grow::kMostSizes];
// A list: the picture on show, or about to be, and room for the next one.
DRAM_ATTR bool g_is_list = false;
DRAM_ATTR p4_dsi_slide::RowFrame g_list_pictures[2];
DRAM_ATTR volatile uint8_t g_list_wanted = 0;
DRAM_ATTR volatile bool g_list_new = false;
bool g_list_held = false;
ListSide g_list_side;
const uint16_t* g_list_screen = nullptr;
bool g_list_lies = false;

__attribute__((always_inline)) inline void set_bridge(const BridgeWay& way) {
  if (MIPI_DSI_BRIDGE.dma_flow_ctrl.val != way.flow) MIPI_DSI_BRIDGE.dma_flow_ctrl.val = way.flow;
  if (MIPI_DSI_BRIDGE.dma_block_interval.val != way.block) MIPI_DSI_BRIDGE.dma_block_interval.val = way.block;
  if (MIPI_DSI_BRIDGE.dma_frame_interval.val != way.interval) MIPI_DSI_BRIDGE.dma_frame_interval.val = way.interval;
}

// The driver's way with `pieces` in a group; one is no group.
__attribute__((always_inline)) inline BridgeWay grouped_way(uint32_t pieces) {
  BridgeWay way = g_driver_way;
  if (pieces < 2) return way;
  dsi_brg_dma_frame_interval_reg_t interval;
  dsi_brg_dma_flow_ctrl_reg_t flow;
  interval.val = way.interval;
  flow.val = way.flow;
  interval.dma_multiblk_en = 1;
  flow.dma_flow_multiblk_num = pieces;
  way.interval = interval.val;
  way.flow = flow.val;
  return way;
}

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
  const p4_dsi_slide::Frame frame =
      way_uncovers(g_way) ? p4_dsi_slide::uncover(g_from, g_to, g_after, moved, g_row_bytes, g_frame_bytes, g_seam_uncached, copy_words)
                          : p4_dsi_slide::compose(first, second, rows, g_row_bytes, g_frame_bytes, g_seam_uncached, copy_words);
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

// A part of the card, or the whole screen with it or without it.
__attribute__((always_inline)) inline void compose_card(p4_dsi_slide::RowFrame& frame, int32_t picture) {
  if (picture == card_grow::Run::kWhole || picture == card_grow::Run::kWithout) {
    p4_dsi_slide::compose_whole(frame, g_panel, picture == card_grow::Run::kWhole ? g_to : g_from);
    return;
  }
  const Window& window = g_windows[picture];
  p4_dsi_slide::compose_window(frame, g_panel, window.at, window.rounding, g_to, g_from);
}

// Loops and no memcpy: also while a flash write has the cache off.
__attribute__((always_inline)) inline void copy_picture(p4_dsi_slide::RowFrame& to, const p4_dsi_slide::RowFrame& from) {
  for (uint32_t b = 0; b < from.count; ++b) {
    to.bands[b].end = from.bands[b].end;
    to.bands[b].count = from.bands[b].count;
    for (uint32_t i = 0; i < from.bands[b].count; ++i) {
      to.bands[b].pieces[i].base = from.bands[b].pieces[i].base;
      to.bands[b].pieces[i].bytes = from.bands[b].pieces[i].bytes;
    }
  }
  to.count = from.count;
}

// The next picture for the work pages, in their task.
struct Composed {
  int32_t place = INT32_MIN;
  bool new_head = false;
  bool opened = false;
  uint32_t turn = 0;
} g_composed;
bool compose_work(p4_work_slide::Next& next) {
  static p4_work_pages::Layout trial_at;
  portENTER_CRITICAL(&g_lock);
  const int32_t wanted = g_is_card ? g_run.next() : g_motion.next(static_cast<uint32_t>(esp_timer_get_time()));
  portEXIT_CRITICAL(&g_lock);
  // Along the panel's rows each work page has places of its own.
  const bool along_rows = !g_is_card && !g_work_trial && way_is_upright(g_way) != g_panel.lies;
  const int32_t last = g_composed.place == INT32_MIN ? 0 : g_composed.place;
  const int32_t place = along_rows ? p4_work_pages::place_in(next.work_page, wanted, last, g_length) : wanted;
  g_work_behind = place != wanted;
  Composed now = g_composed;
  now.place = place;
  now.opened = g_opened;
  // The head turns to the new page's when that one will stay, or is mostly in.
  now.new_head = now.opened && (g_forward || place * 2 > g_length);
  if (!next.again && !g_work_trial && now.place == g_composed.place && now.new_head == g_composed.new_head && now.opened == g_composed.opened) return false;
  next.redrawn = now.opened && !g_composed.opened;
  if (g_is_card) compose_card(*next.frame, place);
  else p4_dsi_slide::compose_rows(*next.frame, g_panel, g_way, place, g_from, g_to, now.new_head ? g_to : g_from, p4_dsi_slide::Moving());
  if (g_work_trial) {
    // Each piece in its place, from a memory that begins somewhere else every
    // time: the panel's work without anything to see.
    p4_dsi_slide::stand_still(*next.frame, g_from, g_to);
    trial_at.rows = static_cast<int32_t>((now.turn * 37 + 5) % g_rows);
    next.at = &trial_at;
  }
  ++now.turn;
  g_composed = now;
  return true;
}

// The end of a picture: the DMA rests until it gets the next one.
bool IRAM_ATTR picture_done(dw_gdma_channel_handle_t channel, const dw_gdma_trans_done_event_data_t* event, void* user) {
  const uint32_t now = static_cast<uint32_t>(esp_timer_get_time());
  bool yields = false;
  if (g_ending) {
    // The last picture is out: the driver goes on.
    hook_ring(false);
    field<volatile AllDone>(g_channel, kChannelAllDone) = g_driver_done;
    g_ending = false;
    g_ring_on = false;
    set_bridge(g_driver_way);
    return g_driver_done(channel, event, user);
  }
  if (g_row_by_row) {
    portENTER_CRITICAL_ISR(&g_lock);
    const int32_t place = g_is_card ? g_run.next() : g_is_list ? 0 : g_motion.next(now);
    if (g_is_list && g_list_new) {
      copy_picture(g_feed.frame, g_list_pictures[g_list_wanted]);
      g_list_new = false;
    }
    portEXIT_CRITICAL_ISR(&g_lock);
    // The head turns to the new page's when that one will stay, or is mostly in.
    const bool new_head = g_opened && (g_forward || place * 2 > g_length);
    if (g_is_list) {
      // As it was put together.
    } else if (g_is_card) {
      compose_card(g_feed.frame, place);
    } else if (!g_plain) {
      p4_dsi_slide::compose_rows(g_feed.frame, g_panel, g_way, place, g_from, g_to, new_head ? g_to : g_from, g_moving, g_coming);
      if (g_still) p4_dsi_slide::stand_still(g_feed.frame, g_from, g_to);
    }
    portENTER_CRITICAL_ISR(&g_ring_lock);
    g_feed.start([](uint32_t at, uintptr_t from, uint32_t bytes, bool tell, bool last) __attribute__((always_inline)) {
      put_piece(at, from, bytes, tell, last);
    });
    portEXIT_CRITICAL_ISR(&g_ring_lock);
    __sync_synchronize();
    set_bridge(g_ring_way);
    // Here the channel rests. Switched on while it ran, its events never
    // reached the CPU (V2 b16).
    DW_GDMA.ch[g_channel_id].int_clr0.val = kRingEvents;
    DW_GDMA.ch[g_channel_id].int_sig_ena0.val = DW_GDMA.ch[g_channel_id].int_sig_ena0.val | kRingEvents;
    dw_gdma_ll_channel_set_link_list_master_port(DW_GDMA_LL_GET_HW(0), static_cast<uint8_t>(g_channel_id),
                                                 DW_GDMA_LL_MASTER_PORT_MEMORY);
    dw_gdma_ll_channel_set_link_list_head_addr(DW_GDMA_LL_GET_HW(0), static_cast<uint8_t>(g_channel_id),
                                               reinterpret_cast<uint32_t>(g_ring));
  } else {
    if (g_work) {
      // What is ready, or the same once more.
      bool woken = false;
      if (p4_work_slide::next_picture(now, g_work_shown, woken)) {
        for (uint32_t i = 0; i < g_work_shown.count; ++i) {
          g_items[i]->sar_lo.sar0 = g_work_shown.from[i];
          g_items[i]->block_ts_lo.block_ts = g_work_shown.bytes[i] / 8 - 1;
        }
        g_used = g_work_shown.count;
      }
      yields = woken;
    } else if (spi_flash_cache_enabled()) {
      // A flash write has the cache off: PSRAM cannot be read, the last short
      // list is shown once more.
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
    set_bridge(grouped_way(g_whole_grouped ? g_used : 1));
    dw_gdma_channel_use_link_list(channel, g_list);
  }
  dw_gdma_channel_enable_ctrl(channel, true);

  if (g_pictures && now - g_last_us > g_longest_us) g_longest_us = now - g_last_us;
  g_last_us = now;
  g_pictures = g_pictures + 1;
  const bool told = g_refresh_done ? g_refresh_done(static_cast<esp_lcd_panel_handle_t>(user), nullptr, nullptr) : false;
  return told || yields;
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
  // Taken over with the ring's first picture.
  g_feed.group = kKinds[kind].grouped ? kGroup : 1;
  g_ring_way = grouped_way(g_feed.group);
  if (!kKinds[kind].calm) return;
  dsi_brg_dma_frame_interval_reg_t interval;
  dsi_brg_dma_block_interval_reg_t block;
  interval.val = g_ring_way.interval;
  block.val = g_ring_way.block;
  interval.dma_frame_interval_en = 0;
  block.dma_block_interval_en = 0;
  g_ring_way.interval = interval.val;
  g_ring_way.block = block.val;
}

// The driver sends pictures again.
bool panel_runs() {
  const uint32_t before = p4_dsi_readout::g_last_refresh_us;
  delay(80);
  return p4_dsi_readout::g_last_refresh_us != before;
}

using p4_slide_tests::Tested;
using p4_slide_tests::Trial;
using p4_slide_tests::What;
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
  g_list_held = false;
  p4_work_slide::end();
  auto* list = field<dw_gdma_link_list_handle_t>(static_cast<void*>(g_config.panel), kPanelLists + 4 * shown);
  dw_gdma_block_markers_t marks = {};
  marks.is_valid = 1;
  marks.is_last = 1;
  dw_gdma_channel_abort(g_channel);
  set_bridge(g_driver_way);
  dw_gdma_lli_set_block_markers(dw_gdma_link_list_get_item(list, 0), marks);
  dw_gdma_channel_use_link_list(g_channel, list);
  dw_gdma_channel_enable_ctrl(g_channel, true);
  if (!announce) return;
  Serial.printf("[Slide/%s] The panel stopped after %lu pictures, slide off until the restart\n",
                g_config.device_name, static_cast<unsigned long>(g_pictures));
  if (!panel_runs()) start_over(g_work ? What::Work : !g_row_by_row ? What::Whole : g_is_card ? What::Card : g_copy[0][0] ? What::Copies : What::Ring);
}

// After end() the ring's last picture is still going out.
bool wait_for_driver() {
  for (const uint32_t started = millis(); g_ending && millis() - started < 60;) delay(1);
  if (!g_ending) return true;
  give_back();
  return false;
}

void free_copies(uint32_t page) {
  for (uint8_t*& copy : g_copy[page]) {
    heap_caps_free(copy);
    copy = nullptr;
  }
}

// After a slide nothing reads its copies any more.
void drop_copies() {
  if (!g_copy[0][0]) return;
  p4_frame_copier::cancel();
  Serial.printf("[Slide/%s] Copies of the %s: %lu of 3 ready in %lu us\n", g_config.device_name, g_copied ? "new page" : "page",
                static_cast<unsigned long>(p4_frame_copier::done()), static_cast<unsigned long>(p4_frame_copier::took_us()));
  free_copies(0);
  free_copies(1);
}

// Of a page that moves: 0 the old one, 1 the new one. No memory for one: it
// goes in larger steps.
void make_copies(uint32_t page) {
  const uint8_t* const from = page ? g_to : g_from;
  p4_frame_copier::Job jobs[p4_frame_copier::kMostJobs];
  uint32_t count = 0;
  for (uint32_t i = 0; i < p4_frame_copier::kMostJobs; ++i) {
    if (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) < g_frame_bytes + kCopyReserve) break;
    uint8_t* const copy = static_cast<uint8_t*>(heap_caps_aligned_alloc(64, g_frame_bytes + kCopyGuard, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!copy) break;
    // In front of the page's first row stands more of its empty rim.
    const uint16_t rim = *reinterpret_cast<const uint16_t*>(from);
    for (uint32_t pixel = 0; pixel < kCopyGuard / sizeof(rim); ++pixel) reinterpret_cast<uint16_t*>(copy)[pixel] = rim;
    esp_cache_msync(copy, kCopyGuard, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE);
    g_copy[page][i] = copy;
    jobs[count].to = copy + kCopyGuard;
    jobs[count].from = from + kShifts[i] * p4_dsi_slide::kPixelBytes;
    jobs[count].bytes = g_frame_bytes;
    ++count;
  }
  if (count && p4_frame_copier::start(jobs, count)) {
    g_copied = page;
    g_copies_seen = 0;
    return;
  }
  // done() still speaks of the copies before these.
  free_copies(page);
  g_both = false;
}

// Those that are complete take part from the next picture on.
void take_copies() {
  if (!g_copy[0][0]) return;
  p4_dsi_slide::Moving& moving = g_copied ? g_coming : g_moving;
  for (const uint32_t ready = p4_frame_copier::done(); g_copies_seen < ready; ++g_copies_seen) {
    moving.at[kShifts[g_copies_seen]] = reinterpret_cast<uintptr_t>(g_copy[g_copied][g_copies_seen] + kCopyGuard);
  }
  if (g_both && !g_copied && g_opened && !p4_frame_copier::busy()) make_copies(1);
}

void set_panel(const Start& start, int kind) {
  g_panel.width = static_cast<int32_t>(g_row_bytes / p4_dsi_slide::kPixelBytes);
  g_panel.rows = static_cast<int32_t>(g_rows);
  g_panel.head = kind >= 0 || g_work ? start.head : 0;
  g_panel.flipped = start.flipped;
  // Copied, a page goes by single pixels.
  g_panel.step = kind >= 0 ? kKinds[kind].step : g_work ? 1 : p4_dsi_slide::kStep;
  g_panel.lies = start.lies;
}

const card_grow::Sizes& card_sizes() { return card_grow::sizes_for(p4_dsi_readout::g_refresh_period_us); }

void set_windows(const card_grow::Card& card) {
  const card_grow::Sizes& sizes = card_sizes();
  for (uint32_t i = 0; i < sizes.count; ++i) {
    g_windows[i].at = p4_dsi_slide::panel_rect(g_panel, card_grow::window(card.rect, card.from, sizes.of16[i], 1, p4_dsi_slide::kStep));
    g_windows[i].rounding = card_grow::rounding_of(card.radius, g_windows[i].at, p4_dsi_slide::kStep);
  }
}

// Not a kind: whole rows, or the work pages.
constexpr int kWholeRows = -1;
constexpr int kWorkPages = -2;
bool start(const Start& start, int kind, int32_t strip) {
  const bool row_by_row = kind >= 0;
  if (!wait_for_driver()) return false;
  if (field<AllDone>(g_channel, kChannelAllDone) != g_driver_done) return false;  // somebody else has it
  g_from = reinterpret_cast<const uint8_t*>(start.from);
  g_to = reinterpret_cast<const uint8_t*>(start.to);
  g_way = start.way;
  g_after = way_goes_left(start.way) != start.flipped;
  g_work = kind == kWorkPages;
  set_panel(start, kind);
  // Nothing reads the last slide's copies: its ring has ended.
  g_moving = g_coming = p4_dsi_slide::Moving();
  drop_copies();
  g_both = false;
  g_is_card = start.is_card;
  g_is_list = start.is_list;
  if (start.is_card) set_windows(start.card);
  g_length = p4_dsi_slide::way_length(g_panel, start.way);
  // The ring alone sends the same picture in whole bursts.
  g_feed.rows = g_plain ? static_cast<int32_t>(g_frame_bytes / g_plain_bytes) : g_panel.rows;
  g_feed.row_bytes = g_plain ? g_plain_bytes : g_row_bytes;
  g_row_by_row = row_by_row;
  g_opened = false;
  g_forward = false;
  g_pictures = 0;
  g_longest_us = 0;
  g_late = 0;
  g_halves = 0;
  if (row_by_row) use_kind(kind);
  portENTER_CRITICAL(&g_lock);
  if (start.is_card) g_run.begin(start.card.opening, card_sizes().count);
  else g_motion.begin(g_length, strip);
  portEXIT_CRITICAL(&g_lock);
  // A first picture for an interrupt that finds the cache off.
  g_items[0]->sar_lo.sar0 = reinterpret_cast<uint32_t>(start.from);
  g_items[0]->block_ts_lo.block_ts = g_frame_bytes / 8 - 1;
  g_used = 1;
  g_ticks = 0;
  if (g_work) {
    g_composed = Composed();
    const bool begun = g_is_list ? p4_work_slide::begin(g_from, reinterpret_cast<const uint8_t*>(g_list_side.memory), g_list_side.compose, g_list_side.rows, g_list_side.goes_on)
                                 : p4_work_slide::begin(g_from, g_to, compose_work);
    if (!begun) return false;
  }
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

constexpr const char* kWhat[] = {"ring alone", "sideways", "up and down", "card", "copies beside it", "long pieces", "whole rows", "work pages"};
constexpr uint8_t kWhatCount = sizeof(kWhat) / sizeof(kWhat[0]);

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
  if (!g_row_by_row) return false;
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

// The framebuffer the driver shows, and the other one, which nobody needs
// between two slides.
uint32_t shown_framebuffer() { return field<uint8_t>(static_cast<void*>(g_config.panel), kPanelShownIndex) ? 1U : 0U; }

// Both hold the picture on show: the tests are not to be seen then.
bool same_picture() {
  uint8_t* const shown = reinterpret_cast<uint8_t*>(g_config.framebuffers[shown_framebuffer()]);
  uint8_t* const other = reinterpret_cast<uint8_t*>(g_config.framebuffers[shown_framebuffer() ^ 1U]);
  // Not what the CPU still remembers of a picture the PPA has drawn over.
  if (esp_cache_msync(shown, g_frame_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE) != ESP_OK) return false;
  memcpy(other, shown, g_frame_bytes);
  return esp_cache_msync(other, g_frame_bytes, ESP_CACHE_MSYNC_FLAG_DIR_C2M | ESP_CACHE_MSYNC_FLAG_INVALIDATE) == ESP_OK;
}

// Lets the DMA show pictures from the ring (What::Whole: from the short list)
// while the CPU keeps the memory busy. ok: it kept the panel's pace, and the
// panel never ran dry.
Trial try_ring(What what, int kind, uint32_t period_us) {
  Trial trial;
  trial.what = static_cast<uint8_t>(what);
  trial.kind = static_cast<uint8_t>(kind);
  trial.by_timer = g_by_timer;
  trial.lowest = 65535;
  constexpr size_t kLoad = 128 * 1024;
  uint8_t* load = static_cast<uint8_t*>(heap_caps_malloc(2 * kLoad, MALLOC_CAP_SPIRAM));
  const bool copies = what == What::Copies;
  uint8_t* copy = copies ? static_cast<uint8_t*>(heap_caps_aligned_alloc(64, g_frame_bytes, MALLOC_CAP_SPIRAM)) : nullptr;
  if (copies && !copy) {
    heap_caps_free(load);
    return trial;
  }
  Start slide;
  slide.from = g_config.framebuffers[shown_framebuffer()];
  slide.to = g_config.framebuffers[shown_framebuffer() ^ 1U];
  slide.way = what == What::Upright || copies ? PageWay::FromBelow : PageWay::FromRight;
  slide.head = static_cast<int32_t>(g_row_bytes / p4_dsi_slide::kPixelBytes) / 6 / 32 * 32;
  const bool reported = MIPI_DSI_BRIDGE.int_ena.underrun_int_ena;
  MIPI_DSI_BRIDGE.int_ena.underrun_int_ena = 0;
  MIPI_DSI_BRIDGE.int_clr.underrun_int_clr = 1;
  g_plain = what == What::Ring || what == What::Long;
  const uint32_t plain_bytes = g_plain_bytes;
  if (what == What::Long) g_plain_bytes *= p4_slide_tests::joined(g_frame_bytes / plain_bytes);
  if (g_plain) {
    // Pieces as long as the driver's bursts: only the ring is new.
    g_feed.frame = p4_dsi_slide::RowFrame();
    g_feed.frame.count = 1;
    g_feed.frame.bands[0].end = 1 << 30;
    g_feed.frame.bands[0].count = 1;
    g_feed.frame.bands[0].pieces[0].base = reinterpret_cast<uintptr_t>(slide.from);
    g_feed.frame.bands[0].pieces[0].bytes = g_plain_bytes;
  }
  const bool work = what == What::Work;
  if (what == What::Whole || work) g_whole_grouped = kKinds[kind].grouped;
  if (work && !p4_work_slide::init(static_cast<int32_t>(g_row_bytes / p4_dsi_slide::kPixelBytes), static_cast<int32_t>(g_rows), period_us,
                                   g_config.device_name)) {
    heap_caps_free(load);
    return trial;
  }
  g_work_trial = work;
  bool ran = start(slide, work ? kWorkPages : what == What::Whole ? kWholeRows : kind, 0);
  if (ran) {
    open();
    follow(g_length / 2 + 20, static_cast<uint32_t>(esp_timer_get_time()), true);
    // A DMA that waits for nobody is helped on: stopped in the middle of a
    // picture the panel may stay blue (V2 b16).
    size_t at = 0;
    while (g_pictures < kTestPictures && since_us(g_last_us) < 6 * period_us) {
      constexpr size_t kPiece = 8 * 1024;
      if (load) memcpy(load + at, load + kLoad + at, kPiece);
      at = (at + kPiece) % kLoad;
      if (help_on()) ++trial.rescued;
      const uint16_t depth = MIPI_DSI_BRIDGE.fifo_flow_status.raw_buf_depth;
      if (g_pictures > 2 && depth < trial.lowest) trial.lowest = depth;
      if (copies && !p4_frame_copier::busy()) {
        if (p4_frame_copier::done()) trial.copy_us = p4_frame_copier::took_us();
        const p4_frame_copier::Job job = {copy, reinterpret_cast<const uint8_t*>(slide.from) + 2, g_frame_bytes};
        if (!p4_frame_copier::start(&job, 1)) break;
      }
    }
    trial.pictures = g_pictures;
    trial.longest_us = g_longest_us;
    trial.waits = g_late;
    trial.halves = work ? p4_work_slide::report().made : g_halves;
    trial.ticks = g_ticks;
    if (work) trial.copy_us = p4_work_slide::report().longest_us;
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
  g_work_trial = false;
  g_plain_bytes = plain_bytes;
  MIPI_DSI_BRIDGE.int_clr.underrun_int_clr = 1;
  MIPI_DSI_BRIDGE.int_ena.underrun_int_ena = reported;
  if (copies) p4_frame_copier::cancel();
  heap_caps_free(copy);
  heap_caps_free(load);
  trial.ok = ran && !trial.dry && !trial.rescued && trial.waits <= 2 && trial.longest_us <= period_us + period_us / 20;
  if (work && trial.halves < 4) trial.ok = false;
  return trial;
}

constexpr char kTestedSpace[] = "page_slide";
constexpr char kTestedKey[] = "ways";
constexpr char kBeforeKey[] = "before";
Tested g_tested;
// What the firmware before this one had found out, for the log.
char g_before[160] = "";

uint32_t firmware_mark() {
  uint32_t mark = 2166136261U;
  for (const char* c = FW_VERSION; *c; ++c) mark = (mark ^ static_cast<uint8_t>(*c)) * 16777619U;
  return mark;
}

const char* name_of(uint8_t what) { return kWhat[what < kWhatCount ? what : 0]; }
const char* result_of(const Trial& trial) { return trial.ok ? "ok" : trial.stopped ? "stopped" : trial.pictures ? "no" : "ended there"; }

// The ESP32-P4 v3.x (Waveshare 5-inch, 2026-12-25). HOMETILES_SLIDE_WORK_PAGES
// in firmware_version.h, on for HOMETILES_BETA_BUILD, has the panels with the
// older chip go its way as well (v0.9.13b5 to b9 did).
bool few_pieces() {
#if defined(HOMETILES_SLIDE_WORK_PAGES)
  return true;
#else
  return efuse_hal_chip_revision() >= 300;
#endif
}

// The tests in one line.
void summary(const Tested& tested, char* text, size_t size) {
  int at = snprintf(text, size, "finished %lu, sideways %ld, up and down %ld, copies %lu:", static_cast<unsigned long>(tested.finished),
                    static_cast<long>(tested.sideways), static_cast<long>(tested.upright), static_cast<unsigned long>(tested.copies));
  for (uint32_t i = 0; i < tested.count && i < p4_slide_tests::kMostTrials && at > 0 && at < static_cast<int>(size); ++i) {
    at += snprintf(text + at, size - at, " %s %s,", name_of(tested.trials[i].what), result_of(tested.trials[i]));
  }
}

void test_once(uint32_t period_us, Tested& tested, bool& kept) {
  Preferences store;
  const bool open = store.begin(kTestedSpace, false);
  constexpr uint32_t kTests = p4_slide_tests::kVersion << 24 | ESP_IDF_VERSION;
  const bool read = open && store.getBytesLength(kTestedKey) == sizeof(tested) &&
                    store.getBytes(kTestedKey, &tested, sizeof(tested)) == sizeof(tested) && tested.count <= p4_slide_tests::kMostTrials;
  kept = read && p4_slide_tests::still_true(tested, kTests, firmware_mark()) && p4_slide_tests::asked_first(tested, few_pieces());
  if (read && !kept) {
    summary(tested, g_before, sizeof(g_before));
    store.putString(kBeforeKey, g_before);
  } else if (open && store.isKey(kBeforeKey)) {
    store.getString(kBeforeKey, g_before, sizeof(g_before));
  }
  const auto keep_tested = [&] {
    tested.tests = kTests;
    return open && store.putBytes(kTestedKey, &tested, sizeof(tested)) == sizeof(tested);
  };
  bool asked = false;
  bool hidden = false;
  bool stopped = false;
  const auto run_trial = [&](What what, int kind) {
    if (tested.count >= p4_slide_tests::kMostTrials) return false;
    Trial& trial = tested.trials[tested.count++];
    trial.what = static_cast<uint8_t>(what);
    trial.kind = static_cast<uint8_t>(kind);
    keep_tested();
    // Switched on in Settings, the panel shows a page: that stays on show. A
    // panel that did not keep up with one test is dark for the others.
    if (!asked) g_still = same_picture();
    asked = true;
    if (!g_still && !hidden) {
      hidden = true;
      display_slide::trials(true);
    }
    // As far as these tests got: a second round starts with the messages again.
    g_by_timer = tested.by_timer != 0;
    trial = try_ring(what, kind, period_us);
    if (!trial.ok) g_still = false;
    if (trial.stopped) stopped = true;
    return trial.ok != 0;
  };
  const auto restart_panel = [&] {
    Serial.printf("[Slide/%s] The panel stopped at a test: restart\n", g_config.device_name);
    delay(100);
    esp_restart();
  };
  if (p4_slide_tests::rows_due(tested, kept)) {
    int upright_kinds = 0;
    for (int kind = 0; kind < kKindCount; ++kind) {
      if (kKinds[kind].step <= kUprightStep) upright_kinds |= 1 << kind;
    }
    struct {
      decltype(run_trial)& run;
      decltype(keep_tested)& keep;
      decltype(restart_panel)& restart;
      bool by_timer() { return make_timer(); }
      bool whole() { return g_whole_bursts; }
      bool few_pieces() { return ::p4_dsi_page_slide::few_pieces(); }
      bool panel_runs() { return ::p4_dsi_page_slide::panel_runs(); }
    } hooks{run_trial, keep_tested, restart_panel};
    p4_slide_tests::test_rows(tested, kept, firmware_mark(), period_us, kKindOrder, kKindCount, upright_kinds, hooks);
    kept = false;
  }
  g_by_timer = tested.by_timer != 0;
  if (!tested.finished) tested.sideways = tested.upright = -1;
  if (kept && tested.sideways >= 0 && g_by_timer && !make_timer()) tested.sideways = tested.upright = -1;

  // The rest, each noted before it runs: where the panel or the start ends at
  // one, the next start goes on with the one after it.
  const bool rows = tested.upright >= 0 && kKinds[tested.upright].step == p4_dsi_slide::kStep;
  if (kept && rows && !tested.copies && tested.finished == p4_slide_tests::kAllTested && tested.copy_starts < p4_slide_tests::kMostStarts &&
      tested.stops < p4_slide_tests::kMostStops) {
    tested.finished = p4_slide_tests::kRowsTested;
    tested.paces_tried = 0;
  }
  if (tested.finished == p4_slide_tests::kRowsTested && !tested.paces_tried) ++tested.copy_starts;
  while (tested.finished == p4_slide_tests::kRowsTested && rows && !tested.copies && tested.paces_tried < p4_frame_copier::kPaces &&
         p4_frame_copier::init()) {
    tested.pace = tested.paces_tried++;
    p4_frame_copier::set_pace(tested.pace);
    tested.copies = run_trial(What::Copies, tested.upright);
    keep_tested();
    if (!panel_runs()) restart_panel();
  }
  g_still = false;
  if (tested.finished) tested.finished = p4_slide_tests::kAllTested;
  const bool noted = keep_tested();
  if (open) store.end();
  // Stopped in the middle of a picture, the panel may show the next ones
  // beside their place until a start; that one finds the answers.
  if (stopped && noted) restart_panel();
  if (hidden) display_slide::trials(false);
  if (tested.copies) {
    if (p4_frame_copier::init()) p4_frame_copier::set_pace(tested.pace);
    else tested.copies = 0;
  }
}

// The panel stopped at a slide: nothing but a restart brings its picture back.
void start_over(What broken) {
  const bool given_up = p4_slide_tests::stopped(g_tested, broken);
  Preferences store;
  if (store.begin(kTestedSpace, false)) {
    store.putBytes(kTestedKey, &g_tested, sizeof(g_tested));
    store.end();
  }
  Serial.printf("[Slide/%s] The panel shows nothing any more (%s, stop %u of %u): restart%s\n", g_config.device_name,
                name_of(static_cast<uint8_t>(broken)), g_tested.stops, p4_slide_tests::kMostStops,
                !given_up ? "" : broken == What::Copies ? ", up and down in steps from now on"
                          : broken == What::Card ? ", cards without their movement from now on"
                          : broken == What::Whole || broken == What::Work ? ", pages change at once from now on"
                                                                         : ", the head moves along from now on");
  delay(100);
  esp_restart();
}

// Slowly: the start's log loses lines that come at once.
void log_trials(const Tested& tested) {
  for (uint32_t i = 0; i < tested.count; ++i) {
    const Trial& t = tested.trials[i];
    const char* what = name_of(t.what);
    const char* kind = kKinds[t.kind < kKindCount ? t.kind : 0].name;
    if (tested.finished < p4_slide_tests::kAllTested && i + 1 == tested.count && !t.pictures) {
      Serial.printf("[Slide/%s] Test %s, %s bytes: the start ended here\n", g_config.device_name, what, kind);
      break;
    }
    Serial.printf("[Slide/%s] Test %s, %s bytes, by %s: %s, %u pictures, longest %lu us, messages %lu, ticks %lu, waits %u, "
                  "helped %u, dry %u, bridge at least %u, a copy %lu us, signals 0x%lx\n",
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

// A log that is read from the web has lost the start's lines: said once more
// after a slide in which the head moved along, and after the first one.
uint32_t g_state_ms = 0;
bool g_slid = false;
#if defined(HOMETILES_BETA_BUILD) || defined(HOMETILES_TEST_BUILD)
constexpr bool kEverySlide = true;
#else
constexpr bool kEverySlide = false;
#endif
void log_state() {
  if (g_work_ready) {
    const p4_work_slide::Report made = p4_work_slide::report();
    Serial.printf("[Slide/%s] Work pages, way %d: %lu pictures made, %lu us each, longest %lu us, %lu shown twice\n", g_config.device_name, static_cast<int>(g_way),
                  static_cast<unsigned long>(made.made), static_cast<unsigned long>(made.average_us),
                  static_cast<unsigned long>(made.longest_us), static_cast<unsigned long>(made.repeated));
    return;
  }
  Serial.printf("[Slide/%s] Head %s, up and down %s, cards %s (start %u of %u, stops %u)\n", g_config.device_name,
                g_sideways_kind >= 0 ? "stays" : g_whole_rows ? "moves along" : "no way", g_upright_kind < 0 ? "no" : g_copies ? "by one pixel" : "in steps",
                cards_ready() ? "yes" : "no", g_tested.starts, p4_slide_tests::kMostStarts, g_tested.stops);
  if (g_sideways_kind < 0 || !cards_ready()) {
    char text[200];
    summary(g_tested, text, sizeof(text));
    Serial.printf("[Slide/%s] Tests: %s\n", g_config.device_name, text);
  }
  if (g_before[0]) Serial.printf("[Slide/%s] The firmware before: %s\n", g_config.device_name, g_before);
}

bool refuse(const char* what) {
  Serial.printf("[Slide/%s] Off: %s is not where this ESP-IDF keeps it\n", g_config.device_name, what);
  return false;
}

}  // namespace

bool init(const Config& config) {
  g_config = config;
  g_ready = false;
  g_sideways_kind = g_upright_kind = -1;
  g_no_cards = false;
  g_copies = false;
  // Pieces are whole words of 64 bit.
  if (!config.panel || !config.framebuffers[0] || !config.framebuffers[1] || !config.refresh_done ||
      !config.row_bytes || config.frame_bytes % config.row_bytes || config.row_bytes % 8) {
    return false;
  }
  g_whole_bursts = config.frame_bytes % p4_dsi_slide::kBurstBytes == 0;
  g_whole_rows = g_whole_bursts && config.row_bytes % 64 == 0;
  g_plain_bytes = g_whole_bursts ? p4_dsi_slide::kBurstBytes : config.row_bytes;
  void* panel = config.panel;
  // A driver with one framebuffer (Tab5) draws the other page into memory of
  // the board's own and copies it when the slide ends there.
  const uint8_t driver_buffers = field<uint8_t>(panel, kPanelBufferCount);
  if (driver_buffers < 1 || driver_buffers > 2 || field<uint8_t>(panel, kPanelShownIndex) >= driver_buffers) {
    return refuse("the number of framebuffers");
  }
  for (size_t i = 0; i < driver_buffers; ++i) {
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
  g_driver_way.block = MIPI_DSI_BRIDGE.dma_block_interval.val;
  g_driver_way.interval = MIPI_DSI_BRIDGE.dma_frame_interval.val;
  g_driver_way.flow = MIPI_DSI_BRIDGE.dma_flow_ctrl.val;
  g_ready = true;

  // The panel's own pace, from the driver's pictures.
  for (int i = 0; i < 20 && p4_dsi_readout::g_refresh_period_us == 0; ++i) delay(10);
  const uint32_t period_us = p4_dsi_readout::g_refresh_period_us;
  Tested& tested = g_tested;
  bool kept = false;
  if (period_us && make_ring(*driver_item)) {
    test_once(period_us, tested, kept);
    log_trials(tested);
    g_ring_kind = -1;
    g_work_ready = p4_slide_tests::work_pages(tested) &&
                   p4_work_slide::init(static_cast<int32_t>(g_row_bytes / p4_dsi_slide::kPixelBytes), static_cast<int32_t>(g_rows), period_us,
                                       config.device_name);
    // Where a page cannot go row by row its whole rows were tried, too.
    if (const int whole = p4_slide_tests::whole_rows(tested); whole >= 0) g_whole_rows = g_whole_bursts && whole;
    g_whole_grouped = g_work_ready || p4_slide_tests::whole_rows_grouped(tested);
    g_sideways_kind = tested.sideways;
    g_upright_kind = tested.upright;
    g_no_cards = tested.no_cards != 0;
    g_copies = tested.copies != 0;
  }
  if (g_sideways_kind < 0 && g_ring) {
    heap_caps_free(g_ring);
    g_ring = nullptr;
    g_ring_uncached = nullptr;
  }
  if (g_work_ready) {
    Serial.printf("[Slide/%s] Ready (%s, by work pages): picture every %lu us, head stays, up and down yes, by one pixel, cards %s\n",
                  config.device_name, kept ? "known" : "tested", static_cast<unsigned long>(period_us), cards_ready() ? "yes" : "no");
    return true;
  }
  Serial.printf("[Slide/%s] Ready (%s, by %s): picture every %lu us, head %s%s, up and down %s%s%s, cards %s\n", config.device_name,
                kept ? "known" : "tested", g_by_timer ? "a timer" : "messages", static_cast<unsigned long>(period_us),
                g_sideways_kind >= 0 ? "stays, bytes " : g_whole_rows ? "moves along" : "no way",
                g_sideways_kind >= 0 ? kKinds[g_sideways_kind].name : "", g_upright_kind >= 0 ? "yes, bytes " : "no",
                g_upright_kind >= 0 ? kKinds[g_upright_kind].name : "",
                g_upright_kind < 0 ? "" : g_copies ? ", by one pixel" : ", in steps", cards_ready() ? "yes" : "no");
  return true;
}

// Where the screen's rows are the panel's, a page goes up or down in whole
// rows, and to the side in the kind's steps, which must not jerk.
int lying_kind(PageWay way) {
  if (way_is_upright(way)) return g_sideways_kind >= 0 ? g_sideways_kind : g_upright_kind;
  if (g_upright_kind >= 0) return g_upright_kind;
  return g_sideways_kind >= 0 && kKinds[g_sideways_kind].step <= kUprightStep ? g_sideways_kind : -1;
}
bool ready(PageWay way, bool lies) {
  if (!g_ready) return false;
  if (g_work_ready) return p4_work_slide::usable();
  if (lies) return lying_kind(way) >= 0;
  return way_is_upright(way) ? g_upright_kind >= 0 : g_whole_rows || g_sideways_kind >= 0;
}
bool cards_ready() {
  if (g_work_ready) return g_ready && !g_no_cards && p4_work_slide::usable();
  return g_ready && !g_no_cards && g_copies && g_upright_kind >= 0 && kKinds[g_upright_kind].step == p4_dsi_slide::kStep;
}
bool active() { return g_active; }

bool begin(const Start& wanted) {
  if (!ready(wanted.way, wanted.lies) || g_active || !wanted.from || !wanted.to) return false;
  if (g_work_ready) {
    const int32_t most = static_cast<int32_t>(wanted.lies ? g_rows : g_row_bytes / p4_dsi_slide::kPixelBytes);
    if (wanted.head < 0 || wanted.head >= most || !start(wanted, kWorkPages, wanted.strip)) return false;
    g_slid = true;
    return true;
  }
  // A head that is no whole number of the kind's steps moves along with its page.
  const bool upright = way_is_upright(wanted.way);
  int kind = upright ? g_upright_kind : wanted.head > 0 || !g_whole_rows ? g_sideways_kind : -1;
  if (wanted.lies) {
    // The head is whole rows, any number of them.
    kind = wanted.head >= 0 && wanted.head < static_cast<int32_t>(g_rows) ? lying_kind(wanted.way) : -1;
  } else if (kind >= 0 && (wanted.head < 0 || wanted.head % kKinds[kind].step ||
                           wanted.head >= static_cast<int32_t>(g_row_bytes / p4_dsi_slide::kPixelBytes))) {
    kind = -1;
  }
  if (kind < 0 && (wanted.lies || upright || !g_whole_rows)) return false;
  if (!start(wanted, kind, wanted.strip)) return false;
  g_slid = true;
  // One that only gives way is drawn into all the time, a copy of it would be
  // an old one.
  const bool along_rows = upright != wanted.lies;
  g_both = along_rows && !way_uncovers(wanted.way) && kKinds[kind].step <= p4_dsi_slide::kStep && !display_slide::only_pulled();
  if (g_copies && along_rows && (g_both || way_uncovers(wanted.way))) make_copies(0);
  else g_both = false;
  return true;
}

// Its pieces are whole steps of the DMA, as many in a row as a page that goes up
// or down has.
int list_kind(bool lies) {
  const int kind = lies ? lying_kind(PageWay::FromBelow) : g_upright_kind;
  return kind < 0 || kKinds[kind].step != p4_dsi_slide::kStep ? -1 : kind;
}
bool lists_copied() { return g_work_ready; }
bool lists_ready(bool lies) { return g_ready && (g_work_ready ? p4_work_slide::usable() : list_kind(lies) >= 0); }

bool start_list() {
  Start wanted;
  wanted.from = wanted.to = g_list_screen;
  wanted.way = PageWay::FromBelow;
  wanted.lies = g_list_lies;
  wanted.is_list = true;
  return start(wanted, g_work_ready ? kWorkPages : list_kind(g_list_lies), 0);
}

bool begin_list(const uint16_t* screen, bool lies, const p4_dsi_slide::RowFrame& picture, const ListSide& side) {
  if (!lists_ready(lies) || g_active || g_list_held || !screen || !picture.count) return false;
  g_list_screen = screen;
  g_list_lies = lies;
  g_list_side = side;
  if (g_work_ready) {
    // Both work pages are copied whole at first, beside LVGL's bands of the
    // list: they wait until those are there.
    g_list_held = side.memory && side.compose && p4_work_slide::room();
    return g_list_held;
  }
  copy_picture(g_list_pictures[0], picture);
  g_list_wanted = 0;
  g_list_new = true;
  g_list_held = start_list();
  return g_list_held;
}

bool copy_list() {
  if (!g_list_held || !g_work_ready) return false;
  if (!g_active) g_list_held = start_list();
  return g_list_held;
}
bool list_held() { return g_list_held; }

void show_list(const p4_dsi_slide::RowFrame& picture) {
  // The interrupt never reads the other one: it takes the wanted one only.
  const uint8_t next = g_list_wanted ^ 1U;
  portENTER_CRITICAL(&g_lock);
  g_list_new = false;
  portEXIT_CRITICAL(&g_lock);
  copy_picture(g_list_pictures[next], picture);
  portENTER_CRITICAL(&g_lock);
  g_list_wanted = next;
  g_list_new = true;
  portEXIT_CRITICAL(&g_lock);
}

bool list_taken() { return !g_list_new; }
bool idle() { return !g_active && !g_list_held && !g_ending && !g_ring_on && !p4_work_slide::busy(); }

bool still() { return g_active && g_opened && (g_both || (g_work && !g_is_card && !display_slide::only_pulled())); }

bool begin_card(const Start& wanted) {
  return cards_ready() && !g_active && wanted.from && wanted.to && wanted.is_card && start(wanted, g_work_ready ? kWorkPages : g_upright_kind, 0);
}

void service() {
  if (g_active) {
    take_copies();
    // The panel stopped asking: a list has nobody else who looks.
    if (g_is_list && since_us(g_last_us) > 200000U) give_back();
  } else if (!g_ending && !g_ring_on) {
    drop_copies();
    p4_work_slide::drop();
    const bool fallback = g_work_ready || g_sideways_kind < 0 || !cards_ready();
    if (g_slid && (!g_state_ms || (g_work_ready && kEverySlide) || (fallback && millis() - g_state_ms > 60000U))) {
      g_state_ms = millis() | 1U;
      log_state();
    }
    g_slid = false;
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
  if (since_us(g_last_us) > 200000U) {
    give_back();
    return true;
  }
  // The copier failed: the page is there at once, now and from now on.
  if (g_work && !p4_work_slide::usable()) return true;
  portENTER_CRITICAL(&g_lock);
  const bool done = g_is_card ? g_run.done() : g_motion.settled();
  portEXIT_CRITICAL(&g_lock);
  return done && (!g_work || (p4_work_slide::idle() && !g_work_behind));
}

void end() {
  g_list_held = false;
  if (!g_active) return;
  g_active = false;
  if (g_work) p4_work_slide::end();
  // The ring has to be filled until its picture is out, and the bridge to be as
  // it was before the driver's next one; then the interrupt hands over by itself.
  if (g_row_by_row || g_whole_grouped) {
    g_ending = true;
  } else {
    hook(false);
  }
}

Report report() { return {g_pictures, g_longest_us, g_late, g_row_by_row}; }

}  // namespace p4_dsi_page_slide

#endif  // CONFIG_IDF_TARGET_ESP32P4
