#include "src/core/diagnostics/tile_frame_probe.h"

#include <Arduino.h>
#include <esp_cpu.h>
#include <lvgl_private.h>
#include <string.h>

#include "src/core/display/display_flush_gate.h"
#include "src/core/display/frame_list.h"
#include "src/core/display/layout_paths.h"
#include "src/fonts/glyph_cache.h"
#include "src/tiles/config/tile_config.h"
#include "src/types/types_registry.h"
#include "src/ui/shared/kept_shadow.h"
#include "src/ui/shared/rounded_corners.h"

#if defined(CONFIG_IDF_TARGET_ESP32P4)
#include <esp_memory_utils.h>
#include <sdkconfig.h>
#include <soc/cache_reg.h>
#include <soc/soc.h>
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
#include <esp_memory_utils.h>
#include <esp_timer.h>
#include <soc/extmem_reg.h>
#include <soc/soc.h>
// Start of the constant data the firmware reads from flash (linker symbol).
extern "C" const char _rodata_start;
#endif

namespace tile_frame_probe {
// Measurement rounds only (tile_frame_probe.h).
#if defined(HOMETILES_FRAME_PROBE)
namespace {

constexpr uint32_t kFrameSharePercent = 40;
constexpr uint32_t kLogIntervalMs = 1000;
constexpr int kShownTiles = 8;

struct TileTime {
  uint32_t start_us;
  uint32_t main_end_us;    // its card's own main draw ended, the children follow
  uint32_t post_begin_us;  // its children ended, the card's post draw follows
  uint32_t sum_us;
  uint16_t width;
  uint16_t height;
  uint8_t type;
  lv_obj_t* card;
};

// The texts by font (user 2026-10-28: what in a tile costs the time): each
// label's own drawing summed per font, with its line height and whether its
// glyphs are compressed (unpacked again for every band they cross).
constexpr int kFonts = 8;
struct FontTime {
  const lv_font_t* font;
  uint32_t us;
  uint32_t count;
};
FontTime* g_fonts = nullptr;
glyph_cache_stats_t g_glyphs_start = {};
rounded_corners::Stats g_corners_start = {};
kept_shadow::Stats g_shadows_start = {};

void note_font(lv_obj_t* label, uint32_t us) {
  const lv_font_t* font = lv_obj_get_style_text_font(label, LV_PART_MAIN);
  for (int i = 0; i < kFonts; ++i) {
    FontTime& slot = g_fonts[i];
    if (slot.font && slot.font != font) continue;
    slot.font = font;
    slot.us += us;
    ++slot.count;
    return;
  }
}

// 'z' compressed LVGL font, 'c' compressed through the glyph cache, 'p' plain,
// 'x' another kind.
char font_kind(const lv_font_t* font) {
  if (font && reinterpret_cast<const void*>(font->get_glyph_bitmap) ==
                  reinterpret_cast<const void*>(&glyph_cache_bitmap)) {
    return 'c';
  }
  if (!font || reinterpret_cast<const void*>(font->get_glyph_bitmap) !=
                   reinterpret_cast<const void*>(&lv_font_get_bitmap_fmt_txt)) {
    return 'x';
  }
  const lv_font_fmt_txt_dsc_t* dsc = static_cast<const lv_font_fmt_txt_dsc_t*>(font->dsc);
  return dsc && dsc->bitmap_format != LV_FONT_FMT_TXT_PLAIN ? 'z' : 'p';
}

TileTime* g_tiles = nullptr;
lv_display_t* g_display = nullptr;
bool g_measuring = false;
uint32_t g_frame_start_us = 0;
uint32_t g_frame_pixels = 0;
uint32_t g_flush_start_us = 0;
uint32_t g_flush_us = 0;
uint32_t g_flushes = 0;
uint32_t g_last_log_ms = 0;

// What the tiles' parts cost: each element's own drawing (its main draw,
// its children apart), summed by kind over the frame.
enum Part : uint8_t { kCard, kLabel, kObj, kImage, kArc, kOther, kParts };
constexpr const char* kPartNames[kParts] = {"card", "label", "obj", "image", "arc", "other"};
uint32_t g_part_us[kParts] = {};
uint32_t g_part_count[kParts] = {};
uint32_t g_part_start_us[kParts] = {};
// The styles LVGL walks for every property of a drawn piece, summed by kind.
uint32_t g_part_styles[kParts] = {};
// A tile in each band split in three (user 2026-10-28: how much of LVGL's
// walk lies around the parts): its card's own main draw, its children with
// everything they draw, its card's post draw.
uint32_t g_card_main_us = 0;
uint32_t g_card_children_us = 0;
uint32_t g_card_post_us = 0;

// Every other logged frame runs without the element and task timing (a lite
// frame, user 2026-10-28): the same page in both shows what the probe itself
// costs. Frames that are not logged are not measured at all.
bool g_lite = true;
// The pixel work of all draw tasks so far in the frame, in CPU cycles.
uint32_t g_task_cycles_total = 0;

// The single elements that cost the most (user 2026-10-28: which elements make
// LVGL's work around the pixels): each watched element's main draws over the
// frame and the pixel work of the tasks drawn inside them.
constexpr int kElements = 256;
struct ElementTime {
  lv_obj_t* obj;
  uint32_t us;
  uint32_t task_cycles;
  uint16_t pieces;
  uint8_t part;
};
ElementTime* g_elements = nullptr;
uint32_t g_element_start_cycles = 0;

void note_element(lv_obj_t* obj, uint8_t part, uint32_t us, uint32_t task_cycles) {
  uint32_t slot = (static_cast<uint32_t>(reinterpret_cast<uintptr_t>(obj)) >> 3) % kElements;
  for (int probe = 0; probe < kElements; ++probe, slot = (slot + 1) % kElements) {
    ElementTime& element = g_elements[slot];
    if (element.obj && element.obj != obj) continue;
    element.obj = obj;
    element.part = part;
    element.us += us;
    element.task_cycles += task_cycles;
    ++element.pieces;
    return;
  }
}

#if defined(CONFIG_IDF_TARGET_ESP32P4)
// The chip's own cache counters (user 2026-10-28: "if too much comes from
// PSRAM it gets slow"): per frame, how often the cores missed the fast L1
// cache and how often the shared 128 KB L2 cache had to read PSRAM or flash.
// L1 bus 0 is core 0 (network), bus 1 core 1 (the loop that draws).
constexpr uint32_t kL1Counters =
    CACHE_L1_IBUS0_CNT_ENA | CACHE_L1_IBUS1_CNT_ENA | CACHE_L1_DBUS0_CNT_ENA | CACHE_L1_DBUS1_CNT_ENA;
constexpr uint32_t kL1Clear =
    CACHE_L1_IBUS0_CNT_CLR | CACHE_L1_IBUS1_CNT_CLR | CACHE_L1_DBUS0_CNT_CLR | CACHE_L1_DBUS1_CNT_CLR;
constexpr uint32_t kL2Counters =
    CACHE_L2_IBUS0_CNT_ENA | CACHE_L2_IBUS1_CNT_ENA | CACHE_L2_DBUS0_CNT_ENA | CACHE_L2_DBUS1_CNT_ENA;
constexpr uint32_t kL2Clear =
    CACHE_L2_IBUS0_CNT_CLR | CACHE_L2_IBUS1_CNT_CLR | CACHE_L2_DBUS0_CNT_CLR | CACHE_L2_DBUS1_CNT_CLR;

struct CacheCounts {
  uint32_t l1i_hit[2], l1i_miss[2], l1d_hit[2], l1d_miss[2];
  uint32_t l2_hit, l2_miss, ext_read, ext_code, ext_write;
};
CacheCounts g_cache = {};
uint32_t g_frame_areas = 0;

void cache_counters_start() {
  REG_WRITE(CACHE_L1_CACHE_ACS_CNT_CTRL_REG, kL1Counters | kL1Clear);
  REG_WRITE(CACHE_L2_CACHE_ACS_CNT_CTRL_REG, kL2Counters | kL2Clear);
}

void cache_counters_read() {
  g_cache.l1i_hit[0] = REG_READ(CACHE_L1_IBUS0_ACS_HIT_CNT_REG);
  g_cache.l1i_miss[0] = REG_READ(CACHE_L1_IBUS0_ACS_MISS_CNT_REG);
  g_cache.l1i_hit[1] = REG_READ(CACHE_L1_IBUS1_ACS_HIT_CNT_REG);
  g_cache.l1i_miss[1] = REG_READ(CACHE_L1_IBUS1_ACS_MISS_CNT_REG);
  g_cache.l1d_hit[0] = REG_READ(CACHE_L1_DBUS0_ACS_HIT_CNT_REG);
  g_cache.l1d_miss[0] = REG_READ(CACHE_L1_DBUS0_ACS_MISS_CNT_REG);
  g_cache.l1d_hit[1] = REG_READ(CACHE_L1_DBUS1_ACS_HIT_CNT_REG);
  g_cache.l1d_miss[1] = REG_READ(CACHE_L1_DBUS1_ACS_MISS_CNT_REG);
  g_cache.l2_hit = REG_READ(CACHE_L2_IBUS0_ACS_HIT_CNT_REG) + REG_READ(CACHE_L2_IBUS1_ACS_HIT_CNT_REG) +
                   REG_READ(CACHE_L2_DBUS0_ACS_HIT_CNT_REG) + REG_READ(CACHE_L2_DBUS1_ACS_HIT_CNT_REG);
  g_cache.l2_miss = REG_READ(CACHE_L2_IBUS0_ACS_MISS_CNT_REG) + REG_READ(CACHE_L2_IBUS1_ACS_MISS_CNT_REG) +
                    REG_READ(CACHE_L2_DBUS0_ACS_MISS_CNT_REG) + REG_READ(CACHE_L2_DBUS1_ACS_MISS_CNT_REG);
  // Code comes over the instruction buses (flash), data over the data buses
  // (PSRAM and constants in flash): the share that decides whether LVGL's
  // draw code in internal RAM would help here as it did on the S3 (b717).
  g_cache.ext_code = REG_READ(CACHE_L2_IBUS0_ACS_NXTLVL_RD_CNT_REG) + REG_READ(CACHE_L2_IBUS1_ACS_NXTLVL_RD_CNT_REG);
  g_cache.ext_read = g_cache.ext_code +
                     REG_READ(CACHE_L2_DBUS0_ACS_NXTLVL_RD_CNT_REG) + REG_READ(CACHE_L2_DBUS1_ACS_NXTLVL_RD_CNT_REG);
  g_cache.ext_write = REG_READ(CACHE_L2_DBUS0_ACS_NXTLVL_WR_CNT_REG) + REG_READ(CACHE_L2_DBUS1_ACS_NXTLVL_WR_CNT_REG);
}

// Misses per thousand accesses.
unsigned long per_mille(uint32_t miss, uint32_t hit) {
  const uint64_t all = static_cast<uint64_t>(miss) + hit;
  return all ? static_cast<unsigned long>(static_cast<uint64_t>(miss) * 1000U / all) : 0;
}

// Where the draw band lives, how many areas the frame drew and what it read
// from slow memory. The band's rows at full screen width come from its size:
// LVGL reshapes the buffer's header to each band it draws.
void log_cache() {
  const lv_draw_buf_t* band = g_display->buf_act;
  const bool band_psram = band && esp_ptr_external_ram(band->data);
  const uint32_t row_bytes = lv_draw_buf_width_to_stride(lv_display_get_horizontal_resolution(g_display),
                                                         lv_display_get_color_format(g_display));
  const uint32_t band_rows = band && row_bytes ? band->data_size / row_bytes : 0;
  Serial.printf(
      "[FrameProbe] cache band=%s %lu lines, %lu areas | draw core L1i miss %lu/%lu (%lu per mille) L1d miss %lu/%lu"
      " (%lu per mille) | network core L1i miss %lu L1d miss %lu | L2 miss %lu/%lu (%lu per mille), PSRAM/flash reads"
      " %lu (%lu KB, of that code %lu) writes %lu\n",
      band_psram ? "PSRAM" : "SRAM", static_cast<unsigned long>(band_rows), static_cast<unsigned long>(g_frame_areas),
      static_cast<unsigned long>(g_cache.l1i_miss[1]),
      static_cast<unsigned long>(g_cache.l1i_miss[1] + g_cache.l1i_hit[1]),
      per_mille(g_cache.l1i_miss[1], g_cache.l1i_hit[1]), static_cast<unsigned long>(g_cache.l1d_miss[1]),
      static_cast<unsigned long>(g_cache.l1d_miss[1] + g_cache.l1d_hit[1]),
      per_mille(g_cache.l1d_miss[1], g_cache.l1d_hit[1]), static_cast<unsigned long>(g_cache.l1i_miss[0]),
      static_cast<unsigned long>(g_cache.l1d_miss[0]), static_cast<unsigned long>(g_cache.l2_miss),
      static_cast<unsigned long>(g_cache.l2_miss + g_cache.l2_hit), per_mille(g_cache.l2_miss, g_cache.l2_hit),
      static_cast<unsigned long>(g_cache.ext_read),
      static_cast<unsigned long>(static_cast<uint64_t>(g_cache.ext_read) * CONFIG_CACHE_L2_CACHE_LINE_SIZE / 1024U),
      static_cast<unsigned long>(g_cache.ext_code),
      static_cast<unsigned long>(g_cache.ext_write));
}
#elif defined(CONFIG_IDF_TARGET_ESP32S3)
// The S3 counts every cache access and miss of both cores: code fetched from
// flash, constant data read from flash and data read from PSRAM. The LVGL
// heap (objects, styles, draw tasks) lives in PSRAM and the code in flash,
// behind a 16 KB code cache and a 32 KB data cache.
struct CacheCounts {
  uint32_t code_miss, code_all, flash_data_miss, psram_miss, data_all;
};
CacheCounts g_cache_start = {};
CacheCounts g_cache = {};
float g_flash_miss_us = 0.0f;
float g_psram_miss_us = 0.0f;

CacheCounts cache_counters_now() {
  CacheCounts now;
  now.code_miss = REG_READ(EXTMEM_IBUS_ACS_MISS_CNT_REG);
  now.code_all = REG_READ(EXTMEM_IBUS_ACS_CNT_REG);
  now.flash_data_miss = REG_READ(EXTMEM_DBUS_ACS_FLASH_MISS_CNT_REG);
  now.psram_miss = REG_READ(EXTMEM_DBUS_ACS_SPIRAM_MISS_CNT_REG);
  now.data_all = REG_READ(EXTMEM_DBUS_ACS_CNT_REG);
  return now;
}

void cache_counters_start() { g_cache_start = cache_counters_now(); }

void cache_counters_read() {
  const CacheCounts now = cache_counters_now();
  g_cache.code_miss = now.code_miss - g_cache_start.code_miss;
  g_cache.code_all = now.code_all - g_cache_start.code_all;
  g_cache.flash_data_miss = now.flash_data_miss - g_cache_start.flash_data_miss;
  g_cache.psram_miss = now.psram_miss - g_cache_start.psram_miss;
  g_cache.data_all = now.data_all - g_cache_start.data_all;
}

// What one miss costs: reads spread wider than the data cache, timed and
// divided by the misses the chip counted for them. Once, before the first line.
float miss_cost_us(const volatile uint8_t* memory, bool psram) {
  constexpr uint32_t kReads = 2048;
  constexpr uint32_t kStep = 96;
  const uint32_t reg = psram ? EXTMEM_DBUS_ACS_SPIRAM_MISS_CNT_REG : EXTMEM_DBUS_ACS_FLASH_MISS_CNT_REG;
  uint32_t sum = 0;
  const uint32_t misses_before = REG_READ(reg);
  const int64_t start = esp_timer_get_time();
  for (uint32_t i = 0; i < kReads; ++i) sum += memory[i * kStep];
  const int64_t us = esp_timer_get_time() - start;
  const uint32_t misses = REG_READ(reg) - misses_before;
  (void)sum;
  return misses ? static_cast<float>(us) / misses : 0.0f;
}

void log_cache() {
  if (g_flash_miss_us == 0.0f) {
    g_flash_miss_us = miss_cost_us(reinterpret_cast<const volatile uint8_t*>(&_rodata_start), false);
    // The display object sits at the start of LVGL's 2 MB PSRAM pool; the
    // reads stay inside it and change nothing.
    const uint8_t* pool = reinterpret_cast<const uint8_t*>(g_display);
    if (esp_ptr_external_ram(pool) && esp_ptr_external_ram(pool + 2048U * 96U)) {
      g_psram_miss_us = miss_cost_us(pool, true);
    }
  }
  Serial.printf(
      "[FrameProbe] cache S3 (both cores): code misses %lu of %lu fetches = %.1f ms | flash data misses %lu = %.1f ms |"
      " PSRAM misses %lu = %.1f ms | data accesses %lu | one miss: flash %.2f us, PSRAM %.2f us\n",
      static_cast<unsigned long>(g_cache.code_miss), static_cast<unsigned long>(g_cache.code_all),
      g_cache.code_miss * g_flash_miss_us / 1000.0f, static_cast<unsigned long>(g_cache.flash_data_miss),
      g_cache.flash_data_miss * g_flash_miss_us / 1000.0f, static_cast<unsigned long>(g_cache.psram_miss),
      g_cache.psram_miss * g_psram_miss_us / 1000.0f, static_cast<unsigned long>(g_cache.data_all), g_flash_miss_us,
      g_psram_miss_us);
}
#endif

void part_cb(lv_event_t* e) {
  if (!g_measuring || g_lite) return;
  const size_t part = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
  if (part >= kParts) return;
  if (lv_event_get_code(e) == LV_EVENT_DRAW_MAIN_BEGIN) {
    g_part_start_us[part] = micros();
    g_element_start_cycles = g_task_cycles_total;
    return;
  }
  if (!g_part_start_us[part]) return;
  const uint32_t us = micros() - g_part_start_us[part];
  g_part_us[part] += us;
  g_part_start_us[part] = 0;
  ++g_part_count[part];
  lv_obj_t* obj = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  g_part_styles[part] += obj->style_cnt;
  if (part == kLabel) note_font(obj, us);
  note_element(obj, static_cast<uint8_t>(part), us, g_task_cycles_total - g_element_start_cycles);
}

// What LVGL's software renderer spends on each kind of draw task (fill,
// border, text, image ...) and for which tile part (user 2026-10-28: is a
// card slow because of its pixels or of everything around them): the pixel
// work, timed around the renderer's dispatch with the CPU cycle counter. The
// rest of a frame is walking the widgets with their events and styles, and
// the flush.
constexpr int kTaskTypes = LV_DRAW_TASK_TYPE_BLUR + 1;
constexpr const char* kTaskNames[kTaskTypes] = {"none", "fill",  "border",   "shadow", "letter",
                                                "label", "image", "layer", "line",   "arc",
                                                "tri", "mask", "mask_bitmap", "blur"};
constexpr int kTaskKinds = kParts + 1;  // the tile parts, then everything else (head bar, screen ...)
struct TaskTime {
  uint32_t cycles;
  uint32_t count;
};
TaskTime (*g_tasks)[kTaskTypes] = nullptr;
int32_t (*g_sw_dispatch)(lv_draw_unit_t*, lv_layer_t*) = nullptr;

// The tile part a draw task belongs to: the part its widget is watched as.
size_t task_kind(const lv_draw_task_t* task) {
  const lv_draw_dsc_base_t* base = static_cast<const lv_draw_dsc_base_t*>(task->draw_dsc);
  lv_obj_t* obj = base ? base->obj : nullptr;
  if (!obj) return kParts;
  const uint32_t events = lv_obj_get_event_count(obj);
  for (uint32_t i = 0; i < events; ++i) {
    lv_event_dsc_t* dsc = lv_obj_get_event_dsc(obj, i);
    if (dsc && lv_event_dsc_get_cb(dsc) == part_cb) {
      const size_t part = reinterpret_cast<uintptr_t>(lv_event_dsc_get_user_data(dsc));
      return part < kParts ? part : kParts;
    }
  }
  return kParts;
}

// The draw tasks outside the watched tile parts (user 2026-10-28: what makes
// the rest of a frame): those of a tile's element made after it was watched,
// summed, and every other object's tasks, pixel work and fills.
constexpr int kRestObjects = 64;
struct RestTime {
  lv_obj_t* obj;
  uint32_t cycles;
  uint16_t tasks;
  uint16_t fills;
};
RestTime* g_rest = nullptr;
uint32_t g_rest_tile_cycles = 0;
uint32_t g_rest_tile_tasks = 0;

int tile_of(lv_obj_t* obj);

void note_rest(lv_obj_t* obj, int type, uint32_t cycles) {
  if (obj && tile_of(obj) >= 0) {
    g_rest_tile_cycles += cycles;
    ++g_rest_tile_tasks;
    return;
  }
  uint32_t slot = (static_cast<uint32_t>(reinterpret_cast<uintptr_t>(obj)) >> 3) % kRestObjects;
  for (int probe = 0; probe < kRestObjects; ++probe, slot = (slot + 1) % kRestObjects) {
    RestTime& rest = g_rest[slot];
    if (rest.tasks && rest.obj != obj) continue;
    rest.obj = obj;
    rest.cycles += cycles;
    ++rest.tasks;
    if (type == LV_DRAW_TASK_TYPE_FILL) ++rest.fills;
    return;
  }
}

// With one draw unit (LV_USE_OS none) LVGL hands it the layer's first waiting
// task and draws it before dispatch returns.
int32_t timed_dispatch(lv_draw_unit_t* unit, lv_layer_t* layer) {
  if (!g_measuring || g_lite) return g_sw_dispatch(unit, layer);
  lv_draw_task_t* task = lv_draw_get_available_task(layer, nullptr, 0);
  const size_t kind = task ? task_kind(task) : kParts;
  const int type = task && task->type < kTaskTypes ? task->type : 0;
  const lv_draw_dsc_base_t* base = task ? static_cast<const lv_draw_dsc_base_t*>(task->draw_dsc) : nullptr;
  lv_obj_t* obj = base ? base->obj : nullptr;
  const uint32_t start = esp_cpu_get_cycle_count();
  const int32_t taken = g_sw_dispatch(unit, layer);
  const uint32_t cycles = esp_cpu_get_cycle_count() - start;
  g_task_cycles_total += cycles;
  if (taken == 1 && task) {
    TaskTime& slot = g_tasks[kind][type];
    slot.cycles += cycles;
    ++slot.count;
    if (kind == kParts) note_rest(obj, type, cycles);
  }
  return taken;
}

void time_draw_tasks() {
  lv_draw_unit_t* unit = LV_GLOBAL_DEFAULT()->draw_info.unit_head;
  if (g_sw_dispatch || !unit || unit->next || !unit->dispatch_cb) {
    Serial.printf("[FrameProbe] draw tasks not timed: %lu draw units\n",
                  static_cast<unsigned long>(LV_GLOBAL_DEFAULT()->draw_info.unit_cnt));
    return;
  }
  g_sw_dispatch = unit->dispatch_cb;
  unit->dispatch_cb = timed_dispatch;
}

Part part_of(lv_obj_t* obj) {
  const lv_obj_class_t* cls = lv_obj_get_class(obj);
  if (cls == &lv_label_class) return kLabel;
  if (cls == &lv_image_class) return kImage;
  if (cls == &lv_arc_class) return kArc;
  if (cls == &lv_obj_class) return kObj;
  return kOther;
}

void watch_part(lv_obj_t* obj, Part part) {
  void* data = reinterpret_cast<void*>(static_cast<uintptr_t>(part));
  lv_obj_add_event_cb(obj, part_cb, LV_EVENT_DRAW_MAIN_BEGIN, data);
  lv_obj_add_event_cb(obj, part_cb, LV_EVENT_DRAW_MAIN_END, data);
}

void watch_children(lv_obj_t* parent) {
  const uint32_t count = lv_obj_get_child_count(parent);
  for (uint32_t i = 0; i < count; ++i) {
    lv_obj_t* child = lv_obj_get_child(parent, i);
    watch_part(child, part_of(child));
    watch_children(child);
  }
}

// One card's drawing in one band: from its main draw to the end of its
// children and post draw.
void tile_cb(lv_event_t* e) {
  if (!g_measuring || g_lite) return;
  const uintptr_t packed = reinterpret_cast<uintptr_t>(lv_event_get_user_data(e));
  const size_t index = packed & 0xFF;
  if (index >= TILES_PER_GRID) return;
  TileTime& tile = g_tiles[index];
  const lv_event_code_t code = lv_event_get_code(e);
  const uint32_t now = micros();
  if (code == LV_EVENT_DRAW_MAIN_BEGIN) {
    tile.start_us = now;
    tile.main_end_us = 0;
    tile.post_begin_us = 0;
    return;
  }
  if (!tile.start_us) return;
  if (code == LV_EVENT_DRAW_MAIN_END) {
    tile.main_end_us = now;
    return;
  }
  if (code == LV_EVENT_DRAW_POST_BEGIN) {
    tile.post_begin_us = now;
    return;
  }
  tile.sum_us += now - tile.start_us;
  if (tile.main_end_us && tile.post_begin_us) {
    g_card_main_us += tile.main_end_us - tile.start_us;
    g_card_children_us += tile.post_begin_us - tile.main_end_us;
    g_card_post_us += now - tile.post_begin_us;
  }
  tile.start_us = 0;
  lv_obj_t* card = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  tile.card = card;
  tile.type = static_cast<uint8_t>(packed >> 8);
  tile.width = static_cast<uint16_t>(lv_obj_get_width(card));
  tile.height = static_cast<uint16_t>(lv_obj_get_height(card));
}

void log_frame(uint32_t frame_us) {
  uint32_t tiles_us = 0;
  for (size_t i = 0; i < TILES_PER_GRID; ++i) tiles_us += g_tiles[i].sum_us;
  char line[640];
  int used = snprintf(line, sizeof(line),
                      "[FrameProbe] frame %.1f ms px=%lu flushes=%lu flush=%.1f ms tiles=%.1f ms rest=%.1f ms |",
                      frame_us / 1000.0f, static_cast<unsigned long>(g_frame_pixels),
                      static_cast<unsigned long>(g_flushes), g_flush_us / 1000.0f, tiles_us / 1000.0f,
                      (frame_us > tiles_us + g_flush_us ? frame_us - tiles_us - g_flush_us : 0) / 1000.0f);
  bool shown[TILES_PER_GRID] = {};
  for (int rank = 0; rank < kShownTiles && used > 0 && used < static_cast<int>(sizeof(line)); ++rank) {
    int best = -1;
    for (size_t i = 0; i < TILES_PER_GRID; ++i) {
      if (shown[i] || !g_tiles[i].sum_us) continue;
      if (best < 0 || g_tiles[i].sum_us > g_tiles[best].sum_us) best = static_cast<int>(i);
    }
    if (best < 0) break;
    shown[best] = true;
    const TileTime& tile = g_tiles[best];
    const char* kind = get_tile_type_preview_kind(static_cast<TileType>(tile.type));
    // Several types share a preview kind ("none": scene, folder, animation,
    // settings, back): the type number follows it.
    used += snprintf(line + used, sizeof(line) - used, " t%d %s/%u %ux%u %.1f", best, kind ? kind : "?",
                     static_cast<unsigned>(tile.type), static_cast<unsigned>(tile.width),
                     static_cast<unsigned>(tile.height), tile.sum_us / 1000.0f);
  }
  Serial.println(line);
  // A frame drawn from the list (frame_list.h): the bands' tasks do not pass
  // the draw dispatch, so the task lines below hold only LVGL's own layers.
  static uint32_t last_list_frame = 0;
  const frame_list::Stats& list = frame_list::stats();
  if (list.frames != last_list_frame) {
    last_list_frame = list.frames;
    Serial.printf("[FrameProbe] list: tasks=%lu drawn=%lu bands=%lu left out=%lu | bands drawn %.1f ms, flush %.1f ms, "
                  "walk and rest %.1f ms\n",
                  static_cast<unsigned long>(list.tasks), static_cast<unsigned long>(list.drawn),
                  static_cast<unsigned long>(list.bands), static_cast<unsigned long>(list.kept_out),
                  list.draw_us / 1000.0f, list.flush_us / 1000.0f,
                  (frame_us > list.draw_us + list.flush_us ? frame_us - list.draw_us - list.flush_us : 0) / 1000.0f);
  } else {
    Serial.println("[FrameProbe] list: not used");
  }
  static layout_paths::Stats last_layout = {};
  const layout_paths::Stats layout = layout_paths::stats();
  Serial.printf("[FrameProbe] layout: walks=%lu full=%lu visited=%lu missed=%lu\n",
                static_cast<unsigned long>(layout.updates - last_layout.updates),
                static_cast<unsigned long>(layout.full - last_layout.full),
                static_cast<unsigned long>(layout.visited - last_layout.visited),
                static_cast<unsigned long>(layout.missed));
  last_layout = layout;
  // The parts, each kind as its time and how many elements were drawn
  // (per band: an element over three bands counts three times).
  used = snprintf(line, sizeof(line), "[FrameProbe] parts");
  for (size_t part = 0; part < kParts && used > 0 && used < static_cast<int>(sizeof(line)); ++part) {
    used += snprintf(line + used, sizeof(line) - used, " %s=%.1f ms/%lu", kPartNames[part], g_part_us[part] / 1000.0f,
                     static_cast<unsigned long>(g_part_count[part]));
  }
  Serial.println(line);
  // How many styles each kind carries on average (LVGL looks every property
  // up in all of them, in every band).
  used = snprintf(line, sizeof(line), "[FrameProbe] styles per piece");
  for (size_t part = 0; part < kParts && used > 0 && used < static_cast<int>(sizeof(line)); ++part) {
    if (!g_part_count[part]) continue;
    used += snprintf(line + used, sizeof(line) - used, " %s=%.1f", kPartNames[part],
                     static_cast<float>(g_part_styles[part]) / static_cast<float>(g_part_count[part]));
  }
  Serial.println(line);
  // The texts by font, the most expensive first: line height, kind, time and
  // label pieces drawn.
  used = snprintf(line, sizeof(line), "[FrameProbe] fonts");
  bool font_shown[kFonts] = {};
  for (int rank = 0; rank < kFonts && used > 0 && used < static_cast<int>(sizeof(line)); ++rank) {
    int best = -1;
    for (int i = 0; i < kFonts; ++i) {
      if (font_shown[i] || !g_fonts[i].font) continue;
      if (best < 0 || g_fonts[i].us > g_fonts[best].us) best = i;
    }
    if (best < 0) break;
    font_shown[best] = true;
    const FontTime& font = g_fonts[best];
    used += snprintf(line + used, sizeof(line) - used, " h%ld%c=%.1f ms/%lu",
                     static_cast<long>(lv_font_get_line_height(font.font)), font_kind(font.font), font.us / 1000.0f,
                     static_cast<unsigned long>(font.count));
  }
  // The icon glyphs of this frame: copied from the cache or unpacked.
  const glyph_cache_stats_t glyphs = glyph_cache_stats();
  if (used > 0 && used < static_cast<int>(sizeof(line))) {
    snprintf(line + used, sizeof(line) - used, " | glyph cache hits=%lu unpacked=%lu clears=%lu kept=%lu (%lu KB)%s",
             static_cast<unsigned long>(glyphs.hits - g_glyphs_start.hits),
             static_cast<unsigned long>(glyphs.misses - g_glyphs_start.misses),
             static_cast<unsigned long>(glyphs.clears - g_glyphs_start.clears),
             static_cast<unsigned long>(glyphs.glyphs), static_cast<unsigned long>(glyphs.bytes / 1024),
             glyphs.off ? " off" : "");
  }
  Serial.println(line);
  // What the most expensive tile's card draws in each band: the style parts
  // behind a rounded card and how many styles and event handlers LVGL walks
  // for every draw event.
  int slowest = -1;
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    if (g_tiles[i].card && (slowest < 0 || g_tiles[i].sum_us > g_tiles[slowest].sum_us)) slowest = static_cast<int>(i);
  }
  if (slowest < 0) return;
  lv_obj_t* card = g_tiles[slowest].card;
  // What resolving the card's styles costs LVGL for each piece it draws: the
  // rectangle descriptor built from its styles, timed over a few rounds after
  // the frame (once per logged frame, not while drawing).
  constexpr int kStyleRounds = 20;
  const uint32_t style_start_us = micros();
  for (int i = 0; i < kStyleRounds; ++i) {
    lv_draw_rect_dsc_t rect;
    lv_draw_rect_dsc_init(&rect);
    lv_obj_init_draw_rect_dsc(card, LV_PART_MAIN, &rect);
  }
  const float style_us = static_cast<float>(micros() - style_start_us) / kStyleRounds;
  Serial.printf(
      "[FrameProbe] card t%d radius=%ld bg_opa=%u grad=%u outline=%ld/%u border=%ld/%u post=%u shadow=%ld image=%u"
      " styles=%u events=%lu children=%lu rect_dsc=%.1f us\n",
      slowest, static_cast<long>(lv_obj_get_style_radius(card, LV_PART_MAIN)),
      static_cast<unsigned>(lv_obj_get_style_bg_opa(card, LV_PART_MAIN)),
      static_cast<unsigned>(lv_obj_get_style_bg_grad_dir(card, LV_PART_MAIN)),
      static_cast<long>(lv_obj_get_style_outline_width(card, LV_PART_MAIN)),
      static_cast<unsigned>(lv_obj_get_style_outline_opa(card, LV_PART_MAIN)),
      static_cast<long>(lv_obj_get_style_border_width(card, LV_PART_MAIN)),
      static_cast<unsigned>(lv_obj_get_style_border_opa(card, LV_PART_MAIN)),
      static_cast<unsigned>(lv_obj_get_style_border_post(card, LV_PART_MAIN)),
      static_cast<long>(lv_obj_get_style_shadow_width(card, LV_PART_MAIN)),
      static_cast<unsigned>(lv_obj_get_style_bg_image_src(card, LV_PART_MAIN) != nullptr),
      static_cast<unsigned>(card->style_cnt), static_cast<unsigned long>(lv_obj_get_event_count(card)),
      static_cast<unsigned long>(lv_obj_get_child_count(card)), style_us);
}

// The renderer's pixel work by tile part and task kind (part.task=ms/tasks),
// then the time inside it and outside of it and the flush.
void log_tasks(uint32_t frame_us) {
  if (!g_sw_dispatch) return;
  const float cycles_per_ms = getCpuFrequencyMhz() * 1000.0f;
  char line[640];
  int used = snprintf(line, sizeof(line), "[FrameProbe] tasks");
  uint64_t inside = 0;
  for (int kind = 0; kind < kTaskKinds; ++kind) {
    for (int type = 0; type < kTaskTypes; ++type) {
      const TaskTime& slot = g_tasks[kind][type];
      if (!slot.count) continue;
      inside += slot.cycles;
      if (used <= 0 || used >= static_cast<int>(sizeof(line))) continue;
      used += snprintf(line + used, sizeof(line) - used, " %s.%s=%.1f/%lu", kind < kParts ? kPartNames[kind] : "rest",
                       kTaskNames[type], slot.cycles / cycles_per_ms, static_cast<unsigned long>(slot.count));
    }
  }
  const float inside_ms = inside / cycles_per_ms;
  const float outside_ms = frame_us / 1000.0f - g_flush_us / 1000.0f - inside_ms;
  if (used > 0 && used < static_cast<int>(sizeof(line))) {
    used += snprintf(line + used, sizeof(line) - used, " | pixels=%.1f ms widgets=%.1f ms flush=%.1f ms", inside_ms,
                     outside_ms > 0 ? outside_ms : 0.0f, g_flush_us / 1000.0f);
  }
  // Fills and lines drawn from kept corners in this frame (rounded_corners.h).
  const rounded_corners::Stats corners = rounded_corners::stats();
  if (used > 0 && used < static_cast<int>(sizeof(line))) {
    used += snprintf(line + used, sizeof(line) - used,
                     " | corners fills=%lu borders=%lu sets=%lu (%lu KB) built=%lu declined=%lu",
                     static_cast<unsigned long>(corners.fills - g_corners_start.fills),
                     static_cast<unsigned long>(corners.borders - g_corners_start.borders),
                     static_cast<unsigned long>(corners.masks), static_cast<unsigned long>(corners.bytes / 1024),
                     static_cast<unsigned long>(corners.built), static_cast<unsigned long>(corners.declined));
  }
  // Box shadows drawn from kept corners in this frame and left to LVGL
  // (kept_shadow.h).
  const kept_shadow::Stats shadows = kept_shadow::stats();
  if (used > 0 && used < static_cast<int>(sizeof(line))) {
    snprintf(line + used, sizeof(line) - used, " | shadows kept=%lu lvgl=%lu sets=%lu (%lu KB)",
             static_cast<unsigned long>(shadows.drawn - g_shadows_start.drawn),
             static_cast<unsigned long>(shadows.lvgl - g_shadows_start.lvgl), static_cast<unsigned long>(shadows.sets),
             static_cast<unsigned long>(shadows.bytes / 1024));
  }
  Serial.println(line);
}

// Where LVGL's walk around the pixels goes (user 2026-10-28: "du wolltest
// doch noch wo anders ansetzen"): in the tiles their cards' own main draws,
// their children (their parts apart) and their cards' post draws; outside
// them the pixels, the draw dispatch waiting for the band copy
// (display_flush_gate.h, mostly at a band's first fill) and the remainder:
// LVGL's own loop over the bands and the other objects' events and styles.
void log_walk(uint32_t frame_us) {
  if (!g_sw_dispatch) return;
  const float cycles_per_ms = getCpuFrequencyMhz() * 1000.0f;
  uint32_t tiles_us = 0;
  for (size_t i = 0; i < TILES_PER_GRID; ++i) tiles_us += g_tiles[i].sum_us;
  uint32_t children_parts_us = 0;
  for (size_t part = kLabel; part < kParts; ++part) children_parts_us += g_part_us[part];
  uint64_t rest_cycles = 0;
  for (int type = 0; type < kTaskTypes; ++type) rest_cycles += g_tasks[kParts][type].cycles;
  const float rest_ms = (frame_us > tiles_us + g_flush_us ? frame_us - tiles_us - g_flush_us : 0) / 1000.0f;
  const float rest_pixels_ms = (rest_cycles > g_rest_tile_cycles ? rest_cycles - g_rest_tile_cycles : 0) / cycles_per_ms;
  const float wait_ms = display_flush_gate::g_wait_us / 1000.0f;
  const float loop_ms = rest_ms - rest_pixels_ms - wait_ms;
  Serial.printf(
      "[FrameProbe] walk tiles %.1f ms: card main %.1f, children %.1f (their parts %.1f), card post %.1f | rest %.1f ms:"
      " pixels %.1f, copy wait %.1f, LVGL loop and other objects %.1f | late tile tasks %lu %.1f ms\n",
      tiles_us / 1000.0f, g_card_main_us / 1000.0f, g_card_children_us / 1000.0f, children_parts_us / 1000.0f,
      g_card_post_us / 1000.0f, rest_ms, rest_pixels_ms, wait_ms, loop_ms > 0 ? loop_ms : 0.0f,
      static_cast<unsigned long>(g_rest_tile_tasks), g_rest_tile_cycles / cycles_per_ms);
}

// The objects outside the tiles that drew the most: kind, size and place,
// layer (scr, top, sys) and depth, then tasks, fills and pixel work in ms.
void log_rest() {
  const float cycles_per_ms = getCpuFrequencyMhz() * 1000.0f;
  char line[640];
  unsigned objects = 0;
  for (int i = 0; i < kRestObjects; ++i) objects += g_rest[i].tasks ? 1 : 0;
  int used = snprintf(line, sizeof(line), "[FrameProbe] rest objects %u:", objects);
  bool shown[kRestObjects] = {};
  for (int rank = 0; rank < 8 && used > 0 && used < static_cast<int>(sizeof(line)); ++rank) {
    int best = -1;
    for (int i = 0; i < kRestObjects; ++i) {
      if (shown[i] || !g_rest[i].tasks) continue;
      if (best < 0 || g_rest[i].cycles > g_rest[best].cycles) best = i;
    }
    if (best < 0) break;
    shown[best] = true;
    const RestTime& rest = g_rest[best];
    if (!rest.obj) {
      used += snprintf(line + used, sizeof(line) - used, " none t%u f%u %.2f", static_cast<unsigned>(rest.tasks),
                       static_cast<unsigned>(rest.fills), rest.cycles / cycles_per_ms);
      continue;
    }
    lv_area_t area;
    lv_obj_get_coords(rest.obj, &area);
    int depth = 0;
    for (lv_obj_t* parent = lv_obj_get_parent(rest.obj); parent; parent = lv_obj_get_parent(parent)) ++depth;
    const lv_obj_t* root = lv_obj_get_screen(rest.obj);
    const char* layer = root == lv_layer_top() ? "top" : root == lv_layer_sys() ? "sys" : "scr";
    used += snprintf(line + used, sizeof(line) - used, " %s %ldx%ld@%ld,%ld %s d%d t%u f%u %.2f",
                     kPartNames[part_of(rest.obj)], static_cast<long>(lv_area_get_width(&area)),
                     static_cast<long>(lv_area_get_height(&area)), static_cast<long>(area.x1),
                     static_cast<long>(area.y1), layer, depth, static_cast<unsigned>(rest.tasks),
                     static_cast<unsigned>(rest.fills), rest.cycles / cycles_per_ms);
    // A screen-wide background under the grid: what LVGL's cover search
    // reads from it (lv_refr_get_top_obj), to see why it is drawn at all.
    if (depth <= 3 && root != lv_layer_top() && root != lv_layer_sys() && used < static_cast<int>(sizeof(line))) {
      used += snprintf(line + used, sizeof(line) - used, " [r%ld bg%u opa%u clip%u lay%u kids%lu]",
                       static_cast<long>(lv_obj_get_style_radius(rest.obj, LV_PART_MAIN)),
                       static_cast<unsigned>(lv_obj_get_style_bg_opa(rest.obj, LV_PART_MAIN)),
                       static_cast<unsigned>(lv_obj_get_style_opa(rest.obj, LV_PART_MAIN)),
                       static_cast<unsigned>(lv_obj_get_style_clip_corner(rest.obj, LV_PART_MAIN)),
                       static_cast<unsigned>(lv_obj_get_layer_type(rest.obj)),
                       static_cast<unsigned long>(lv_obj_get_child_count(rest.obj)));
    }
  }
  Serial.println(line);
}

// The tile an element belongs to: the index its card is watched with.
int tile_of(lv_obj_t* obj) {
  for (int depth = 0; obj && depth < 8; ++depth, obj = lv_obj_get_parent(obj)) {
    const uint32_t events = lv_obj_get_event_count(obj);
    for (uint32_t i = 0; i < events; ++i) {
      lv_event_dsc_t* dsc = lv_obj_get_event_dsc(obj, i);
      if (dsc && lv_event_dsc_get_cb(dsc) == tile_cb) {
        return static_cast<int>(reinterpret_cast<uintptr_t>(lv_event_dsc_get_user_data(dsc)) & 0xFF);
      }
    }
  }
  return -1;
}

// The most expensive single elements: tile, kind, size, styles, event
// handlers, pieces drawn, then time / pixel work of its tasks in ms.
void log_elements() {
  const float cycles_per_ms = getCpuFrequencyMhz() * 1000.0f;
  char line[640];
  int used = snprintf(line, sizeof(line), "[FrameProbe] top elements");
  bool shown[kElements] = {};
  for (int rank = 0; rank < 8 && used > 0 && used < static_cast<int>(sizeof(line)); ++rank) {
    int best = -1;
    for (int i = 0; i < kElements; ++i) {
      if (shown[i] || !g_elements[i].obj) continue;
      if (best < 0 || g_elements[i].us > g_elements[best].us) best = i;
    }
    if (best < 0) break;
    shown[best] = true;
    const ElementTime& element = g_elements[best];
    used += snprintf(line + used, sizeof(line) - used, " t%d.%s %ldx%ld s%u e%lu n%u %.2f/%.2f", tile_of(element.obj),
                     element.part < kParts ? kPartNames[element.part] : "?",
                     static_cast<long>(lv_obj_get_width(element.obj)), static_cast<long>(lv_obj_get_height(element.obj)),
                     static_cast<unsigned>(element.obj->style_cnt),
                     static_cast<unsigned long>(lv_obj_get_event_count(element.obj)),
                     static_cast<unsigned>(element.pieces), element.us / 1000.0f, element.task_cycles / cycles_per_ms);
  }
  Serial.println(line);
}

// LVGL lays the screens out between REFR_START and the first band; its walk
// visits every object of the screen, hidden ones too (lv_obj_pos.c
// layout_update_core). Done here it is timed; LVGL then finds nothing left.
uint32_t g_layout_us = 0;
bool g_layout_pending = false;

uint32_t count_objects(const lv_obj_t* obj) {
  uint32_t count = 1;
  const uint32_t children = lv_obj_get_child_count(obj);
  for (uint32_t i = 0; i < children; ++i) count += count_objects(lv_obj_get_child(obj, static_cast<int32_t>(i)));
  return count;
}

void log_layout() {
  lv_obj_t* screen = lv_display_get_screen_active(g_display);
  const uint32_t started = micros();
  const uint32_t on_screen = screen ? count_objects(screen) : 0;
  const uint32_t walk_us = micros() - started;
  const uint32_t on_top = count_objects(lv_display_get_layer_top(g_display));
  Serial.printf("[FrameProbe] layout before the first band %.1f ms (screen %s) | objects: screen %lu, top layer %lu | "
       "one plain walk over the screen %.1f ms\n",
       g_layout_us / 1000.0f, g_layout_pending ? "had changes" : "unchanged", static_cast<unsigned long>(on_screen),
       static_cast<unsigned long>(on_top), walk_us / 1000.0f);
}

// Where a band's time goes around its flush (b733: an empty page still spends
// about 0.9 ms per band outside pixels and flush). LVGL sends the screen a
// cover check when it starts a band and a post draw end when its walk is
// through; the top and system layers follow, then it waits for the draw tasks.
enum BandStage : uint8_t { kBandSetup, kBandScreen, kBandTop, kBandSys, kBandWait, kBandStages };
uint32_t g_band_us[kBandStages] = {};
uint32_t g_band_mark_us = 0;
bool g_band_started = false;

void band_mark(BandStage stage) {
  const uint32_t now = micros();
  g_band_us[stage] += now - g_band_mark_us;
  g_band_mark_us = now;
}

void band_screen_cb(lv_event_t* e) {
  if (!g_measuring) return;
  if (lv_event_get_code(e) == LV_EVENT_COVER_CHECK) {
    if (g_band_started) return;
    g_band_started = true;
    band_mark(kBandSetup);
  } else if (g_band_started) {
    band_mark(kBandScreen);
  }
}

void band_layer_cb(lv_event_t* e) {
  if (!g_measuring) return;
  if (lv_event_get_code(e) == LV_EVENT_DRAW_MAIN_BEGIN) {
    band_mark(kBandScreen);
  } else {
    band_mark(lv_event_get_user_data(e) ? kBandSys : kBandTop);
  }
}

// Screens come and go (screensaver, setup): each is hooked once when seen.
void band_watch_screen(lv_obj_t* screen) {
  if (!screen) return;
  const uint32_t events = lv_obj_get_event_count(screen);
  for (uint32_t i = 0; i < events; ++i) {
    if (lv_event_dsc_get_cb(lv_obj_get_event_dsc(screen, i)) == band_screen_cb) return;
  }
  lv_obj_add_event_cb(screen, band_screen_cb, LV_EVENT_COVER_CHECK, nullptr);
  lv_obj_add_event_cb(screen, band_screen_cb, LV_EVENT_DRAW_POST_END, nullptr);
}

void log_bands() {
  lv_obj_t* screen = lv_display_get_screen_active(g_display);
  // One search for the covering object of a band, as LVGL does per band.
  lv_area_t band;
  lv_area_set(&band, 0, 0, lv_display_get_horizontal_resolution(g_display) - 1, 31);
  const uint32_t started = micros();
  if (screen) lv_refr_get_top_obj(&band, screen);
  const uint32_t search_us = micros() - started;
  Serial.printf("[FrameProbe] bands %lu: before the walk %.1f ms, screen walk %.1f, top layer %.1f, system layer %.1f, "
                "waiting for draw tasks %.1f | one cover search %lu us\n",
                static_cast<unsigned long>(g_flushes), g_band_us[kBandSetup] / 1000.0f,
                g_band_us[kBandScreen] / 1000.0f, g_band_us[kBandTop] / 1000.0f, g_band_us[kBandSys] / 1000.0f,
                g_band_us[kBandWait] / 1000.0f, static_cast<unsigned long>(search_us));
}

// A frame is measured when its dirty areas cover at least kFrameSharePercent
// of the screen (a page turn, a popup closing, a theme change).
void display_cb(lv_event_t* e) {
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_REFR_START) {
    const uint32_t screen = static_cast<uint32_t>(lv_display_get_horizontal_resolution(g_display)) *
                            static_cast<uint32_t>(lv_display_get_vertical_resolution(g_display));
    uint32_t pixels = 0;
    for (uint32_t i = 0; i < g_display->inv_p; ++i) pixels += lv_area_get_size(&g_display->inv_areas[i]);
    if (pixels > screen) pixels = screen;
    g_measuring = screen && pixels * 100U >= screen * kFrameSharePercent;
    // Only a frame that will be logged is measured.
    const uint32_t start_ms = millis();
    if (g_last_log_ms && start_ms - g_last_log_ms < kLogIntervalMs) g_measuring = false;
    if (!g_measuring) return;
    g_lite = !g_lite;
    g_task_cycles_total = 0;
    memset(g_elements, 0, sizeof(ElementTime) * kElements);
    memset(g_tiles, 0, sizeof(TileTime) * TILES_PER_GRID);
    memset(g_part_us, 0, sizeof(g_part_us));
    memset(g_part_count, 0, sizeof(g_part_count));
    memset(g_part_start_us, 0, sizeof(g_part_start_us));
    memset(g_fonts, 0, sizeof(FontTime) * kFonts);
    memset(g_part_styles, 0, sizeof(g_part_styles));
    memset(g_tasks, 0, sizeof(TaskTime) * kTaskKinds * kTaskTypes);
    memset(g_rest, 0, sizeof(RestTime) * kRestObjects);
    g_rest_tile_cycles = 0;
    g_rest_tile_tasks = 0;
    g_card_main_us = 0;
    g_card_children_us = 0;
    g_card_post_us = 0;
    display_flush_gate::g_wait_us = 0;
    g_glyphs_start = glyph_cache_stats();
    g_corners_start = rounded_corners::stats();
    g_shadows_start = kept_shadow::stats();
    g_frame_pixels = pixels;
    g_flush_us = 0;
    g_flushes = 0;
    g_frame_start_us = micros();
    {
      lv_obj_t* screen = lv_display_get_screen_active(g_display);
      g_layout_pending = screen && screen->scr_layout_inv;
      if (screen) lv_obj_update_layout(screen);
      lv_obj_update_layout(lv_display_get_layer_bottom(g_display));
      lv_obj_update_layout(lv_display_get_layer_top(g_display));
      lv_obj_update_layout(lv_display_get_layer_sys(g_display));
      g_layout_us = micros() - g_frame_start_us;
      band_watch_screen(screen);
      memset(g_band_us, 0, sizeof(g_band_us));
      g_band_started = false;
      g_band_mark_us = micros();
    }
#if defined(CONFIG_IDF_TARGET_ESP32P4)
    g_frame_areas = g_display->inv_p;
#endif
#if defined(CONFIG_IDF_TARGET_ESP32P4) || defined(CONFIG_IDF_TARGET_ESP32S3)
    cache_counters_start();
#endif
    return;
  }
  if (!g_measuring) return;
  // LVGL's own flush of an area whose bands were counted already.
  if ((code == LV_EVENT_FLUSH_START || code == LV_EVENT_FLUSH_FINISH) && frame_list::whole_area_event()) return;
  if (code == LV_EVENT_FLUSH_START) {
    band_mark(kBandWait);
    g_flush_start_us = micros();
  } else if (code == LV_EVENT_FLUSH_FINISH) {
    g_flush_us += micros() - g_flush_start_us;
    ++g_flushes;
    g_band_mark_us = micros();
    g_band_started = false;
  } else if (code == LV_EVENT_REFR_READY) {
    g_measuring = false;
    const uint32_t frame_us = micros() - g_frame_start_us;
#if defined(CONFIG_IDF_TARGET_ESP32P4) || defined(CONFIG_IDF_TARGET_ESP32S3)
    // Read before anything is logged, so the log line is not counted.
    cache_counters_read();
#endif
    const uint32_t now = millis();
    if (g_last_log_ms && now - g_last_log_ms < kLogIntervalMs) return;
    g_last_log_ms = now;
    if (g_lite) {
      Serial.printf("[FrameProbe] frame %.1f ms px=%lu flushes=%lu flush=%.1f ms | lite (no element timing)\n",
                    frame_us / 1000.0f, static_cast<unsigned long>(g_frame_pixels),
                    static_cast<unsigned long>(g_flushes), g_flush_us / 1000.0f);
      return;
    }
    log_frame(frame_us);
    log_tasks(frame_us);
    log_walk(frame_us);
    log_layout();
    log_bands();
    log_rest();
    log_elements();
#if defined(CONFIG_IDF_TARGET_ESP32P4) || defined(CONFIG_IDF_TARGET_ESP32S3)
    log_cache();
#endif
  }
}

// The tables in LVGL's heap (PSRAM on the panels), not in internal RAM: the
// SRAM draw band gets the internal RAM left above its reserve, and 17 KB of
// new tables had shrunk the S3 band from 50 to 31 rows (b605, 16 bands per
// frame instead of 10, each walking the widgets again).
bool alloc_tables() {
  g_fonts = static_cast<FontTime*>(lv_malloc_zeroed(sizeof(FontTime) * kFonts));
  g_tiles = static_cast<TileTime*>(lv_malloc_zeroed(sizeof(TileTime) * TILES_PER_GRID));
  g_elements = static_cast<ElementTime*>(lv_malloc_zeroed(sizeof(ElementTime) * kElements));
  g_tasks = static_cast<TaskTime(*)[kTaskTypes]>(lv_malloc_zeroed(sizeof(TaskTime) * kTaskKinds * kTaskTypes));
  g_rest = static_cast<RestTime*>(lv_malloc_zeroed(sizeof(RestTime) * kRestObjects));
  if (g_fonts && g_tiles && g_elements && g_tasks && g_rest) return true;
  lv_free(g_fonts);
  lv_free(g_tiles);
  lv_free(g_elements);
  lv_free(g_tasks);
  lv_free(g_rest);
  g_fonts = nullptr;
  g_tiles = nullptr;
  g_elements = nullptr;
  g_tasks = nullptr;
  g_rest = nullptr;
  return false;
}

}  // namespace

void watch(lv_obj_t* card, uint8_t index, uint8_t type) {
  if (!card || index >= TILES_PER_GRID) return;
  if (!g_tiles && !alloc_tables()) return;
  if (!g_display) {
    g_display = lv_obj_get_display(card);
    if (!g_display) return;
    for (const lv_event_code_t code :
         {LV_EVENT_REFR_START, LV_EVENT_FLUSH_START, LV_EVENT_FLUSH_FINISH, LV_EVENT_REFR_READY}) {
      lv_display_add_event_cb(g_display, display_cb, code, nullptr);
    }
    time_draw_tasks();
    for (uintptr_t sys = 0; sys < 2; ++sys) {
      lv_obj_t* layer = sys ? lv_display_get_layer_sys(g_display) : lv_display_get_layer_top(g_display);
      lv_obj_add_event_cb(layer, band_layer_cb, LV_EVENT_DRAW_MAIN_BEGIN, reinterpret_cast<void*>(sys));
      lv_obj_add_event_cb(layer, band_layer_cb, LV_EVENT_DRAW_POST_END, reinterpret_cast<void*>(sys));
    }
  }
  void* packed = reinterpret_cast<void*>(static_cast<uintptr_t>(index) | (static_cast<uintptr_t>(type) << 8));
  lv_obj_add_event_cb(card, tile_cb, LV_EVENT_DRAW_MAIN_BEGIN, packed);
  lv_obj_add_event_cb(card, tile_cb, LV_EVENT_DRAW_MAIN_END, packed);
  lv_obj_add_event_cb(card, tile_cb, LV_EVENT_DRAW_POST_BEGIN, packed);
  lv_obj_add_event_cb(card, tile_cb, LV_EVENT_DRAW_POST_END, packed);
  // Its parts as built now (an element made later is not counted).
  watch_part(card, kCard);
  watch_children(card);
}

#else

void watch(lv_obj_t*, uint8_t, uint8_t) {}

#endif

}  // namespace tile_frame_probe
