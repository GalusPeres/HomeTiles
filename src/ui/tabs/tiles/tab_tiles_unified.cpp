#include "src/types/value/value_control.h"
#include "src/ui/navigation/view_navigation.h"
#include "src/ui/navigation/page_slide.h"
#include "src/ui/tabs/tiles/tab_tiles_unified.h"
#include "src/core/display/display_manager.h"
#include "src/core/power/power_manager.h"
#include "src/core/display/lvgl_tick_service.h"
#include "src/tiles/config/tile_config.h"
#include "src/tiles/config/tile_layouts.h"
#include "src/tiles/runtime/tile_renderer.h"
#include "src/tiles/runtime/tile_renderer_shared.h"
#include "src/tiles/runtime/tile_icon_disc.h"
#include "src/ui/popups/light/light_popup.h"
#include "src/ui/popups/sensor/sensor_popup.h"
#include "src/ui/popups/binary_sensor/binary_sensor_popup.h"
#include "src/ui/popups/weather/weather_popup.h"
#include "src/ui/screensaver/image_screensaver.h"
#include "src/ui/ui_manager.h"
#include "src/ui/shared/ui_surface_style.h"
#include "src/network/bridge/ha_bridge_config.h"
#include "src/network/mqtt/mqtt_handlers.h"
#include "src/types/cover/renderer.h"
#include "src/types/media/state_icon.h"
#include "src/types/binary_sensor/renderer.h"
#include "src/types/sensor/renderer.h"
#include "src/types/energy/energy_data.h"
#include "src/types/weather/hourly.h"
#include "src/types/power_flow/flow_updates.h"
#include "src/types/power_flow/renderer.h"
#include "src/types/media/artwork_payload.h"
#include "src/web/server/web_admin.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/tiles/icons/mdi_icon_cache.h"
#include "src/tiles/runtime/tile_icon_source.h"
#include "src/tiles/runtime/tile_rule_icon.h"
#include "src/ui/tabs/settings/tab_settings.h"
#include "src/ui/tabs/tiles/home_bar.h"
#include "src/ui/tabs/tiles/page_preview.h"
#include <misc/cache/instance/lv_image_cache.h>
#include <Arduino.h>
#include <atomic>
#include <algorithm>
#include <cstring>
#include <strings.h>
#include <esp_heap_caps.h>
#include <memory>
#include <new>
#include "src/ui/shared/ui_theme.h"

// Layout constants
static const int GAP = GRID_GAP;
static const int OUTER = 0;

// Global state shared by all three grids
static lv_obj_t* g_tiles_grids[3] = {nullptr};           // [TAB0, TAB1, TAB2]
static lv_obj_t* g_tiles_roots[3] = {nullptr};
static scene_publish_cb_t g_tiles_scene_cbs[3] = {nullptr};
static lv_obj_t* g_tiles_objs[3][TILES_PER_GRID] = {nullptr};
static bool g_tiles_loaded[3] = {false, false, false};
static bool g_tiles_reload_requested[3] = {false, false, false};
static bool g_tiles_reload_only_if_loaded[3] = {true, true, true};
static bool g_tiles_release_requested[3] = {false, false, false};
static bool g_tiles_icon_refresh_requested = false;
static uint32_t g_tiles_icon_generation = 1;

static constexpr uint16_t kInvalidFolderId = 0xFFFF;
// ESP32-P4 devices keep the visible folder, its up to five direct navigation
// targets and the up to four further targets of the folder gone to next: two
// neighbouring working sets. With room for one set only, every step between
// Home and its pages threw two grids out and built them again while the
// panel rested (V2 b684: eight folders wanted on six slots, 13-15 ms per
// eviction and 52-186 ms per build with the loop standing). Non-P4 devices
// retain the previous root + three recent working set.
// FolderCacheEntry storage itself lives in PSRAM; slots beyond the guaranteed
// first three are admitted only while the measured post-build reserves below
// remain healthy.
static constexpr size_t kMinResidentFolderUiCaches = 3;
#if defined(CONFIG_IDF_TARGET_ESP32P4)
static constexpr size_t kMaxNavigationPreloadTargets = 5;
static constexpr size_t kMaxResidentFolderUiCaches = 2 * kMaxNavigationPreloadTargets;
static constexpr uint32_t kNavigationPreloadIdleMs = 750;
static constexpr uint32_t kNavigationPreloadInitialDelayMs = 3000;
static constexpr uint32_t kNavigationPreloadStepGapMs = 250;
static constexpr uint32_t kNavigationPreloadQuietMs = 0;
// Measured ESP32-P4 logs show that creating or deleting a folder grid changes
// total internal RAM by only a few kilobytes while the largest block is usually
// constrained by the LVGL draw band. Keep real post-build reserves and budget
// the largest observed cost of a previous grid before admitting the next one.
static constexpr uint32_t kFolderCacheMinInternalAfterBuild = 96UL * 1024UL;
static constexpr uint32_t kFolderCacheMinDmaAfterBuild = 48UL * 1024UL;
static constexpr uint32_t kFolderCacheMinLargestDmaBlock = 24UL * 1024UL;
static constexpr uint32_t kFolderCacheInitialEstimatedCost = 8UL * 1024UL;
#else
// Eight since b709 (S3 b708 log: six pages on four slots, turning through
// them built three anew at 286-365 ms each, with 87 KB internal RAM free and
// a grid costing none of it). The reserves below still decide every slot
// beyond the first three, and the pressure check gives hidden grids back.
static constexpr size_t kMaxResidentFolderUiCaches = 8;
// The S3 warms the same navigation targets as the P4 (Back first, then the
// visible Folder tiles), but a hidden grid costs its loop 200-450 ms, in steps
// since 2026-12-23 (advance_page_build). Wait for a longer idle pause, let the
// network finish its start before the first build and leave more room between
// builds.
static constexpr size_t kMaxNavigationPreloadTargets = 3;
static constexpr uint32_t kNavigationPreloadIdleMs = 1500;
static constexpr uint32_t kNavigationPreloadInitialDelayMs = 8000;
static constexpr uint32_t kNavigationPreloadStepGapMs = 500;
static constexpr uint32_t kNavigationPreloadQuietMs = 300;
// Guition S3 logs (b85): a 16-tile folder grid costs 1-2 KB internal RAM,
// since LVGL objects live in PSRAM; runtime free internal RAM is 43-48 KB
// (b87: 43 KB at the first growth check, so the floor sits a little lower).
// The former 112/72 KB floor dated from internal LVGL memory and kept every
// S3 at three grids, rebuilding a fourth folder on each visit. The largest
// free block sits at 20 KB whether 2 or 3 grids are resident (b88), since a
// grid only makes small allocations, so its floor stays below that.
static constexpr uint32_t kFolderCacheGrowMinInternalFreeBytes = 40UL * 1024UL;
static constexpr uint32_t kFolderCacheGrowMinLargestInternalBytes = 16UL * 1024UL;
// Background builds need the same reserve as the fourth grid
// (kFolderCacheGrowMin*), before and after the build. A perf1 S3 that kept
// four grids fell to 33 KB free with an 11 KB largest block after a while,
// and Wi-Fi/Web Admin got slow (user log 2026-10-07).
static constexpr uint32_t kFolderCachePreloadMinInternalAfterBuild = 40UL * 1024UL;
static constexpr uint32_t kFolderCachePreloadMinLargestInternalAfterBuild = 16UL * 1024UL;
// The background fills at most six grids (three until b708, when a grid's
// memory was still counted in internal RAM); further ones come from a tap.
static constexpr size_t kMaxPreloadResidentGrids = 6;
// Below this the S3 releases one hidden grid (checked every 2 s).
static constexpr uint32_t kFolderCachePressureInternalBytes = 32UL * 1024UL;
static constexpr uint32_t kFolderCachePressureLargestBytes = 12UL * 1024UL;
#endif

struct FolderCacheEntry {
  uint16_t folder_id = kInvalidFolderId;
  lv_obj_t* grid = nullptr;
  lv_obj_t* tile_objs[TILES_PER_GRID] = {};
  bool loaded = false;
  bool dirty = false;
  bool grid_loaded = false;
  bool widgets_valid = false;
  TileGridConfig grid_config{};
  TileWidgetCache widgets{};
  uint32_t last_used_ms = 0;
  uint32_t days_ms = 0;  // its graphs took the days that came until then
  uint32_t icon_generation = 0;
};

// FolderCacheEntry is large (~28 KB for config Strings + widget snapshots).
// Keeping even three slots in static DRAM consumed 86 KB before setup. Allocate
// the address-stable bounded slot array explicitly in PSRAM instead.
static FolderCacheEntry* g_folder_cache = nullptr;
static size_t g_folder_cache_slot_count = 0;
static bool g_folder_cache_in_psram = false;
static FolderCacheEntry* g_active_cache = nullptr;
// Set from the web-server task, drained in the render loop: dropping cached
// folder grids and LVGL is not safe to do off the loop thread.
static volatile bool g_folder_cache_invalidate_requested = false;
// Folders whose own grid changed (tiles_invalidate_folder_only); more than
// fit falls back to dropping every hidden cache.
static constexpr size_t kMaxFolderOnlyInvalidations = 8;
static uint16_t g_folder_only_invalidations[kMaxFolderOnlyInvalidations] = {};
static size_t g_folder_only_invalidation_count = 0;
static TileWidgetCache* g_cache_build_saved_widgets = nullptr;
static bool g_folder_switch_pending = false;
static uint16_t g_pending_folder_id = kInvalidFolderId;
// After the direct targets the plan takes the folders behind them while the
// panel rests and a slot is free (V2 log 2026-12-09: a folder on the page
// beside Home was built at its tap, with its pictures; Home's plan held the
// pages only).
static constexpr size_t kMaxNavigationFurtherTargets = 4;
static constexpr size_t kNavigationPlanSlots = kMaxNavigationPreloadTargets + kMaxNavigationFurtherTargets;
static uint16_t g_navigation_preload_targets[kNavigationPlanSlots] = {};
static bool g_navigation_further_closed = false;
static size_t g_navigation_preload_target_count = 0;
static size_t g_navigation_preload_cursor = 0;
static uint32_t g_navigation_preload_not_before_ms = 0;
static uint16_t g_navigation_parent_folder_id = kInvalidFolderId;
#if defined(CONFIG_IDF_TARGET_ESP32P4)
static uint32_t g_folder_cache_observed_internal_cost =
    kFolderCacheInitialEstimatedCost;
static uint32_t g_folder_cache_observed_dma_cost =
    kFolderCacheInitialEstimatedCost;
#endif
static bool g_visible_cache_refresh_requested = false;
static bool g_bridge_cache_refresh_requested = false;
static uint32_t g_bridge_cache_refresh_snapshot_ms = 0;
static constexpr uint32_t kFolderPreloadMinPsramBytes = 4UL * 1024UL * 1024UL;

static bool ensure_folder_cache_storage() {
  if (g_folder_cache && g_folder_cache_slot_count > 0) return true;

  // Allocate the hard maximum once. Folder creation from WebAdmin must not
  // require moving live slots or leave a pool that was sized to "root only".
  const size_t requested_slots = kMaxResidentFolderUiCaches;

  void* storage = nullptr;
  size_t allocated_slots = requested_slots;
  for (; allocated_slots > 0; --allocated_slots) {
    storage = heap_caps_malloc(sizeof(FolderCacheEntry) * allocated_slots,
                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (storage) break;
  }

  if (!storage) {
    // Devices without usable PSRAM still need one active folder. Never reserve
    // several 28-KB slots from the scarce internal heap as a fallback.
    allocated_slots = 1;
    storage = heap_caps_malloc(sizeof(FolderCacheEntry),
                               MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    g_folder_cache_in_psram = false;
  } else {
    g_folder_cache_in_psram = true;
  }
  if (!storage) {
    Serial.printf("[Tiles] ERROR: No memory for folder cache slot (%u bytes)\n",
                  static_cast<unsigned>(sizeof(FolderCacheEntry)));
    return false;
  }

  g_folder_cache = static_cast<FolderCacheEntry*>(storage);
  g_folder_cache_slot_count = allocated_slots;
  for (size_t i = 0; i < g_folder_cache_slot_count; ++i) {
    new (&g_folder_cache[i]) FolderCacheEntry();
  }
  Serial.printf("[Tiles] Folder cache: %u slots x %u bytes in %s\n",
                static_cast<unsigned>(g_folder_cache_slot_count),
                static_cast<unsigned>(sizeof(FolderCacheEntry)),
                g_folder_cache_in_psram ? "PSRAM" : "internal RAM");
  return true;
}

static bool ensure_cache_build_snapshot() {
  if (g_cache_build_saved_widgets) return true;

  bool internal_fallback = false;
  g_cache_build_saved_widgets = static_cast<TileWidgetCache*>(heap_caps_calloc(
      1, sizeof(TileWidgetCache), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!g_cache_build_saved_widgets) {
    // PSRAM failure must not prevent the active home page from opening.
    // Use the internal fallback only when external RAM is exhausted or
    // unavailable.
    g_cache_build_saved_widgets = static_cast<TileWidgetCache*>(heap_caps_calloc(
        1, sizeof(TileWidgetCache), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
    internal_fallback = g_cache_build_saved_widgets != nullptr;
  }
  if (!g_cache_build_saved_widgets) {
    Serial.printf("[Tiles] ERROR: No memory for cache-build snapshot (%u bytes)\n",
                  static_cast<unsigned>(sizeof(TileWidgetCache)));
    return false;
  }
  if (internal_fallback) {
    Serial.printf("[Tiles] WARN: Cache-build snapshot uses internal RAM (%u bytes)\n",
                  static_cast<unsigned>(sizeof(TileWidgetCache)));
  }
  return true;
}

static void log_folder_switch_memory(const char* phase, uint16_t folder_id) {
  Serial.printf("[Tiles] %s folder=%u | heap=%lu KB | heap_min=%lu KB | psram=%lu KB\n",
                phase ? phase : "switch",
                static_cast<unsigned>(folder_id),
                ESP.getFreeHeap() / 1024,
                ESP.getMinFreeHeap() / 1024,
                ESP.getFreePsram() / 1024);
}

// Where a page turn from the cache spends its time before the frame (user
// 2026-10-28; V2 b597: Home took 42 ms from the tap to its first frame, the
// emptiest page 7 ms): one line per turn with each step in microseconds,
// "tap" from the request in the touch callback to the loop taking it.
static uint32_t g_switch_requested_us = 0;
static uint32_t g_switch_step_us = 0;
static char g_switch_steps[240];
static size_t g_switch_steps_used = 0;

static void switch_steps_begin() {
  g_switch_step_us = micros();
  const int used = snprintf(g_switch_steps, sizeof(g_switch_steps), "tap=%lu",
                            static_cast<unsigned long>(g_switch_requested_us ? g_switch_step_us - g_switch_requested_us : 0));
  g_switch_steps_used = used > 0 ? static_cast<size_t>(used) : 0;
}

static void switch_step(const char* name) {
  page_slide::poll();
  const uint32_t now = micros();
  if (g_switch_steps_used < sizeof(g_switch_steps)) {
    const int used = snprintf(g_switch_steps + g_switch_steps_used, sizeof(g_switch_steps) - g_switch_steps_used,
                              " %s=%lu", name, static_cast<unsigned long>(now - g_switch_step_us));
    if (used > 0) g_switch_steps_used += static_cast<size_t>(used);
  }
  g_switch_step_us = micros();
}

static void switch_steps_log(uint16_t folder_id) {
  Serial.printf("[Tiles] switch steps folder=%u us: %s\n", static_cast<unsigned>(folder_id), g_switch_steps);
  g_switch_requested_us = 0;
}

static void clear_navigation_preload_plan() {
  for (size_t i = 0; i < kNavigationPlanSlots; ++i) {
    g_navigation_preload_targets[i] = kInvalidFolderId;
  }
  g_navigation_further_closed = false;
  g_navigation_preload_target_count = 0;
  g_navigation_preload_cursor = 0;
  g_navigation_preload_not_before_ms = 0;
  g_navigation_parent_folder_id = kInvalidFolderId;
}

static bool navigation_preload_add_target(uint16_t source_folder_id,
                                          uint16_t target_folder_id,
                                          bool is_parent = false) {
  if (target_folder_id == kInvalidFolderId ||
      target_folder_id == source_folder_id ||
      !tileConfig.folderExists(target_folder_id)) {
    return false;
  }
  for (size_t i = 0; i < g_navigation_preload_target_count; ++i) {
    if (g_navigation_preload_targets[i] == target_folder_id) return false;
  }
  if (g_navigation_preload_target_count >= kMaxNavigationPreloadTargets) {
    return false;
  }
  g_navigation_preload_targets[g_navigation_preload_target_count++] =
      target_folder_id;
  if (is_parent) g_navigation_parent_folder_id = target_folder_id;
  return true;
}

static uint16_t navigation_folder_id_from_tile(const Tile& tile) {
  return static_cast<uint16_t>(
      (static_cast<uint16_t>(tile.key_modifier) << 8) | tile.key_code);
}

// A prepared folder dropped by an edit (Web Admin) is built again while the
// panel rests, once the editing has paused (user 2026-10-14: after edits on
// Home the way back built it, 412 ms; the panel should get fast again by
// itself). Its place in the plan comes round again.
static constexpr uint32_t kNavigationPreloadAfterEditMs = 5000;
static size_t navigation_preload_priority(uint16_t folder_id);
static void rewind_navigation_preload(uint16_t folder_id) {
  const size_t priority = navigation_preload_priority(folder_id);
  if (priority >= g_navigation_preload_target_count) return;
  if (priority < g_navigation_preload_cursor) g_navigation_preload_cursor = priority;
  g_navigation_preload_not_before_ms = millis() + kNavigationPreloadAfterEditMs;
}

static size_t navigation_preload_priority(uint16_t folder_id) {
  for (size_t i = 0; i < g_navigation_preload_target_count; ++i) {
    if (g_navigation_preload_targets[i] == folder_id) return i;
  }
  return kNavigationPlanSlots;
}

static bool navigation_folder_is_parent(uint16_t folder_id) {
  return g_navigation_parent_folder_id != kInvalidFolderId &&
         folder_id == g_navigation_parent_folder_id;
}

static void schedule_navigation_preload(
    uint16_t source_folder_id, const TileGridConfig& config,
    uint32_t initial_delay_ms = kNavigationPreloadIdleMs) {
  clear_navigation_preload_plan();

  // Home and its pages: the pages beside it come first, so a swipe shows
  // them at once (user 2026-10-12).
  const int page = grid_layout::head_bar() ? tile_layouts::page_number(source_folder_id) : -1;
  if (page >= 0) {
    uint16_t pages[tile_layouts::kMaxPages];
    const int count = static_cast<int>(tile_layouts::pages(pages));
    for (const int neighbour : {page + 1, page - 1}) {
      if (neighbour < 0 || neighbour > count) continue;
      navigation_preload_add_target(source_folder_id, neighbour == 0 ? TileConfig::rootFolderId() : pages[neighbour - 1]);
    }
  }

  // Back is always the most useful warm target and is admitted before normal
  // folder buttons even if it appears later in the grid layout. In a folder
  // with a head the way back is in the head and the swipe to the right, which
  // moves only a prepared page (page_slide.h).
  bool goes_back = grid_layout::head_bar() && page < 0 && source_folder_id != TileConfig::rootFolderId();
  for (uint8_t i = 0; i < TILES_PER_GRID && !goes_back; ++i) {
    if (config.tiles[i].type != TILE_BACK) continue;
    goes_back = true;
  }
  if (goes_back) navigation_preload_add_target(source_folder_id, tileConfig.getFolderParent(source_folder_id), true);

  struct NavigationCandidate {
    uint16_t folder_id = kInvalidFolderId;
    float row = 0;
    float col = 0;
    uint8_t config_index = 0;
  };
  NavigationCandidate candidates[TILES_PER_GRID]{};
  size_t candidate_count = 0;
  for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& tile = config.tiles[i];
    if (tile.type != TILE_FOLDER) continue;
    candidates[candidate_count++] = {
        navigation_folder_id_from_tile(tile), tile.row, tile.col, i};
  }
  // Config entries are not guaranteed to be stored in visual order. A stable
  // insertion sort keeps preload priority equal to what the user sees: top to
  // bottom, left to right, with config index as deterministic tie breaker.
  for (size_t i = 1; i < candidate_count; ++i) {
    const NavigationCandidate value = candidates[i];
    size_t pos = i;
    while (pos > 0) {
      const NavigationCandidate& prev = candidates[pos - 1];
      const bool before = value.row < prev.row ||
                          (value.row == prev.row && value.col < prev.col) ||
                          (value.row == prev.row && value.col == prev.col &&
                           value.config_index < prev.config_index);
      if (!before) break;
      candidates[pos] = prev;
      --pos;
    }
    candidates[pos] = value;
  }
  for (size_t i = 0; i < candidate_count; ++i) {
    navigation_preload_add_target(source_folder_id, candidates[i].folder_id);
    if (g_navigation_preload_target_count >=
        kMaxNavigationPreloadTargets) {
      break;
    }
  }

  g_navigation_preload_not_before_ms = millis() + initial_delay_ms;
  Serial.printf("[Tiles] nav-preload plan folder=%u parent=%u targets=%u",
                static_cast<unsigned>(source_folder_id),
                static_cast<unsigned>(g_navigation_parent_folder_id),
                static_cast<unsigned>(g_navigation_preload_target_count));
  for (size_t i = 0; i < g_navigation_preload_target_count; ++i) {
    Serial.printf(" %u",
                  static_cast<unsigned>(g_navigation_preload_targets[i]));
  }
  Serial.println();
}

static void build_grid_track_descriptors(lv_coord_t* dsc, uint8_t count, lv_coord_t cell_size) {
  if (!dsc) return;
  for (uint8_t i = 0; i < count; ++i) {
    dsc[i] = cell_size;
  }
  dsc[count] = LV_GRID_TEMPLATE_LAST;
}

/* === Entity-State Cache (for lazy-loaded tabs) === */
struct EntityCacheEntry {
  String entity_id;
  String payload;
  uint32_t payload_hash = 2166136261u;
  uint32_t updated_ms = 0;
  bool valid = false;
};

static constexpr size_t kEntityCacheSize = TILES_PER_GRID * 8;
// PSRAM on every chip; allocated on first use.
static EntityCacheEntry* g_entity_cache = nullptr;
static bool g_entity_cache_init_attempted = false;
static size_t g_entity_cache_cursor = 0;

static bool ensure_entity_cache_storage() {
  if (g_entity_cache) return true;
  if (g_entity_cache_init_attempted) return false;
  g_entity_cache_init_attempted = true;
  void* memory = heap_caps_malloc(
      sizeof(EntityCacheEntry) * kEntityCacheSize,
      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!memory) {
    Serial.printf(
        "[Tiles/Mem] ERROR: Entity cache (%u bytes) not allocated in PSRAM; "
        "cache disabled\n",
        static_cast<unsigned>(sizeof(EntityCacheEntry) * kEntityCacheSize));
    return false;
  }
  g_entity_cache = static_cast<EntityCacheEntry*>(memory);
  for (size_t i = 0; i < kEntityCacheSize; ++i) {
    new (&g_entity_cache[i]) EntityCacheEntry();
  }
  Serial.printf("[Tiles/Mem] Entity cache=%u bytes in PSRAM\n",
                static_cast<unsigned>(sizeof(EntityCacheEntry) *
                                      kEntityCacheSize));
  return true;
}

static uint32_t hash_entity_payload(const char* payload, size_t length) {
  uint32_t hash = 2166136261u;
  if (!payload) return hash;
  for (size_t pos = 0; pos < length; ++pos) {
    hash ^= static_cast<uint8_t>(payload[pos]);
    hash *= 16777619u;
  }
  return hash;
}

static void refresh_entity_payload_signature(EntityCacheEntry& entry) {
  entry.payload_hash =
      hash_entity_payload(entry.payload.c_str(), entry.payload.length());
}

// Media cache updates need special handling. Bridge sends cover-free
// state_fast first for each change and often skips the full payload
// for rapid position ticks ("stale media payload"). Replacing the cached
// entry outright would discard embedded artwork, leaving covers empty
// after a grid reload/Web Admin save until the next track change.
// Bridge appends the three entity_picture_* fields as one block at the
// end of the JSON; carry that block into the new payload. A player without
// artwork gets an explicit empty picture; carrying the old block then would
// bring the old cover back after a grid reload.
static bool merge_cached_cover_fields(const String& old_payload, String& new_payload) {
  // Require length > 2: inserting ",..." into empty "{}" would be invalid.
  if (new_payload.length() <= 2 || new_payload[0] != '{' ||
      new_payload[new_payload.length() - 1] != '}') return false;
  if (new_payload.indexOf("\"entity_picture_data\"") >= 0) return false;
  if (media_artwork::clears_cover(new_payload.c_str())) return false;
  const int cover_start = old_payload.indexOf("\"entity_picture_data\"");
  if (cover_start < 1) return false;
  const int cover_end = old_payload.lastIndexOf('}');
  if (cover_end <= cover_start) return false;

  String merged;
  merged.reserve(new_payload.length() + (cover_end - cover_start) + 2);
  merged = new_payload.substring(0, new_payload.length() - 1);
  merged += ',';
  merged += old_payload.substring(cover_start, cover_end);
  merged += '}';
  new_payload = merged;
  return true;
}

// Returns false when the cache already held this exact payload (or a newer
// one), so callers can skip per-update logging for repeated states.
static bool cache_entity_payload_at(const char* entity_id, const char* payload, uint32_t updated_ms, bool keep_newer) {
  if (!entity_id || !payload || entity_id[0] == '\0') return false;
  if (!ensure_entity_cache_storage()) return true;
  if (updated_ms == 0) updated_ms = millis();

  for (size_t i = 0; i < kEntityCacheSize; ++i) {
    EntityCacheEntry& entry = g_entity_cache[i];
    if (entry.valid && entry.entity_id.equalsIgnoreCase(entity_id)) {
      if (keep_newer && entry.updated_ms != 0 && (int32_t)(entry.updated_ms - updated_ms) > 0) {
        return false;
      }
      if (entry.payload.equals(payload)) {
        entry.updated_ms = updated_ms;
        return false;
      }
      // Apply cheap filters before the merge's String work: sensors are not
      // JSON objects, and only media entries contain artwork.
      if (payload[0] == '{' && strstr(payload, "\"entity_picture_data\"") == nullptr &&
          entry.payload.indexOf("\"entity_picture_data\"") >= 0) {
        String incoming = payload;
        if (merge_cached_cover_fields(entry.payload, incoming)) {
          entry.payload = incoming;
          refresh_entity_payload_signature(entry);
          entry.updated_ms = updated_ms;
          return true;
        }
      }
      entry.payload = payload;
      refresh_entity_payload_signature(entry);
      entry.updated_ms = updated_ms;
      return true;
    }
  }

  for (size_t i = 0; i < kEntityCacheSize; ++i) {
    if (!g_entity_cache[i].valid) {
      g_entity_cache[i].entity_id = entity_id;
      g_entity_cache[i].payload = payload;
      refresh_entity_payload_signature(g_entity_cache[i]);
      g_entity_cache[i].updated_ms = updated_ms;
      g_entity_cache[i].valid = true;
      return true;
    }
  }

  size_t idx = g_entity_cache_cursor++ % kEntityCacheSize;
  g_entity_cache[idx].entity_id = entity_id;
  g_entity_cache[idx].payload = payload;
  refresh_entity_payload_signature(g_entity_cache[idx]);
  g_entity_cache[idx].updated_ms = updated_ms;
  g_entity_cache[idx].valid = true;
  return true;
}

static bool cache_entity_payload(const char* entity_id, const char* payload) {
  return cache_entity_payload_at(entity_id, payload, millis(), false);
}

// Power sensors change every few seconds. Log one "queued" line per tile and
// 30 s; every value is still applied.
static bool tile_queue_log_due(GridType grid_type, uint8_t index) {
  static uint32_t last_log_ms[3][TILES_PER_GRID] = {};
  const uint8_t grid = static_cast<uint8_t>(grid_type);
  if (grid >= 3 || index >= TILES_PER_GRID) return true;
  const uint32_t now = millis();
  uint32_t& last = last_log_ms[grid][index];
  if (last != 0 && now - last < 30000UL) return false;
  last = now ? now : 1;
  return true;
}

static void cache_entity_payload_from_bridge(const char* entity_id, const char* payload, uint32_t snapshot_ms) {
  cache_entity_payload_at(entity_id, payload, snapshot_ms, true);
}

static bool get_cached_entity_payload(const char* entity_id, String& out) {
  if (!entity_id || entity_id[0] == '\0') return false;
  if (!ensure_entity_cache_storage()) return false;
  for (size_t i = 0; i < kEntityCacheSize; ++i) {
    const EntityCacheEntry& entry = g_entity_cache[i];
    if (entry.valid && entry.entity_id.equalsIgnoreCase(entity_id)) {
      out = entry.payload;
      return true;
    }
  }
  return false;
}

bool tiles_get_cached_entity_payload(const char* entity_id, String& out) {
  return get_cached_entity_payload(entity_id, out);
}

bool tiles_get_cached_entity_payload_signature(const char* entity_id,
                                               uint32_t& hash_out,
                                               size_t& length_out) {
  if (!entity_id || entity_id[0] == '\0') return false;
  if (!ensure_entity_cache_storage()) return false;
  for (size_t i = 0; i < kEntityCacheSize; ++i) {
    const EntityCacheEntry& entry = g_entity_cache[i];
    if (!entry.valid || !entry.entity_id.equalsIgnoreCase(entity_id)) continue;

    hash_out = entry.payload_hash;
    length_out = entry.payload.length();
    return true;
  }
  return false;
}

void tiles_cache_entity_payload(const char* entity_id, const char* payload) {
  cache_entity_payload(entity_id, payload);
}

static bool get_cached_or_initial_payload(const Tile& tile, String& out) {
  if (!tile.sensor_entity.length()) return false;
  if (tileTypeIsEditableValue(tile.type)) {
    out = haBridgeConfig.findEditableValue(tile.sensor_entity);
    return out.length() > 0;
  }
  if (get_cached_entity_payload(tile.sensor_entity.c_str(), out)) return true;
  String initial = haBridgeConfig.findSensorInitialValue(tile.sensor_entity);
  if (!initial.length()) return false;
  out = initial;
  cache_entity_payload(tile.sensor_entity.c_str(), initial.c_str());
  return true;
}

static bool is_url_path_local(const String& value) {
  return value.startsWith("http://") || value.startsWith("https://");
}

static bool is_slideshow_token_local(const String& value) {
  return value.startsWith("__slideshow");
}

static bool is_disabled_token(const String& value) {
  if (!value.length()) return false;
  String t = value;
  t.trim();
  if (!t.length()) return true;
  t.toLowerCase();
  return t == "-" || t == "none" || t == "null" || t == "no" || t == "off";
}

static String resolve_tile_sensor_unit(const Tile& tile) {
  String unit = tile.sensor_unit;
  if (is_disabled_token(unit)) return String();

  unit.trim();
  if (!unit.length() && tile.sensor_entity.length()) {
    unit = haBridgeConfig.findSensorUnit(tile.sensor_entity);
  }
  // Energy popups already use this period cache as a fallback. Apply the
  // same fallback on every folder/widget cache restore; otherwise folder
  // navigation replaces "17.55 kWh" with "17.55".
  if (!unit.length() && tile.type == TILE_ENERGY && tile.sensor_entity.length()) {
    unit = energy_find_cached_unit(tile.sensor_entity);
  }
  unit.trim();
  return unit;
}

static String normalize_preview_key_local(String raw) {
  raw.trim();
  if (raw.startsWith("S:")) raw = raw.substring(2);
  if (!raw.length()) return raw;
  if (is_url_path_local(raw)) return raw;
  if (!raw.startsWith("/")) raw = "/" + raw;
  return raw;
}

static lv_obj_t* find_preview_image_child(lv_obj_t* parent) {
  if (!parent) return nullptr;
  uint32_t count = lv_obj_get_child_count(parent);
  for (uint32_t i = 0; i < count; ++i) {
    lv_obj_t* child = lv_obj_get_child(parent, static_cast<int32_t>(i));
    if (!child) continue;
    if (lv_obj_has_flag(child, LV_OBJ_FLAG_USER_1)) return child;
    lv_obj_t* nested = find_preview_image_child(child);
    if (nested) return nested;
  }
  return nullptr;
}

static lv_obj_t* find_mdi_label_child(lv_obj_t* parent) {
  if (!parent) return nullptr;
  uint32_t count = lv_obj_get_child_count(parent);
  for (uint32_t i = 0; i < count; ++i) {
    lv_obj_t* child = lv_obj_get_child(parent, static_cast<int32_t>(i));
    if (!child) continue;
    const lv_font_t* font = lv_obj_get_style_text_font(child, LV_PART_MAIN);
    if (font == FONT_MDI_ICONS) return child;
    lv_obj_t* nested = find_mdi_label_child(child);
    if (nested) return nested;
  }
  return nullptr;
}

static lv_obj_t* create_tiles_grid(lv_obj_t* parent);
static void apply_cached_states(GridType grid_type, const TileGridConfig& config, bool include_media = true);
static inline void enqueue_cached_tile_state(GridType grid_type, const Tile& tile, uint8_t index, bool include_media);

/* === Deferred image preview loading === */
static lv_timer_t* g_preview_timer = nullptr;
static GridType g_preview_timer_grid = GridType::TAB0;
static constexpr uint32_t kPreviewDelayMs = 30;
static constexpr uint32_t kPreviewStepMs = 12;
static constexpr uint8_t kPreviewLoadsPerStep = 1;
static uint32_t g_preview_block_until_ms[3] = {0, 0, 0};
static uint8_t g_preview_next_index = 0;
static bool g_preview_only_missing = true;

static void tiles_refresh_all_image_previews(GridType grid_type, bool only_missing);
static void hide_preview_images(GridType grid_type);
static void tiles_refresh_icons_for_grid(GridType grid_type);
static bool process_preview_step(GridType grid_type, bool only_missing, uint8_t max_loads);

// The generation of Home Assistant's first icons: a grid built before it may
// lack its automatically resolved icons.
static uint32_t g_tiles_first_icon_generation = 0;

static void refresh_active_folder_icons_if_stale(FolderCacheEntry& entry) {
  if (entry.icon_generation == g_tiles_icon_generation) return;
  // A grid that already has Home Assistant's icons shows first and takes
  // the changed ones right after its frame (the loop's icon refresh): the
  // refresh cost a page turn up to 85 ms on V2 before anything was drawn
  // (user 2026-10-28, b586 log "folder-icons refreshed folder=1 ... 83 ms").
  if (g_tiles_first_icon_generation && entry.icon_generation >= g_tiles_first_icon_generation) {
    g_tiles_icon_refresh_requested = true;
    return;
  }

  const uint32_t started_ms = millis();
  tiles_refresh_icons_for_grid(GridType::TAB0);
  entry.icon_generation = g_tiles_icon_generation;
  Serial.printf(
      "[Tiles] folder-icons refreshed folder=%u generation=%lu in %lu ms\n",
      static_cast<unsigned>(entry.folder_id),
      static_cast<unsigned long>(entry.icon_generation),
      static_cast<unsigned long>(millis() - started_ms));
}

static void stop_preview_timer() {
  if (g_preview_timer) {
    lv_timer_del(g_preview_timer);
    g_preview_timer = nullptr;
  }
}

static void preview_timer_cb(lv_timer_t* timer) {
  (void)timer;
  const uint8_t idx = static_cast<uint8_t>(g_preview_timer_grid);
  if (idx >= 3 || !g_tiles_grids[idx] || !g_tiles_loaded[idx]) {
    if (idx < 3) g_preview_block_until_ms[idx] = 0;
    stop_preview_timer();
    return;
  }

  const uint32_t now = millis();
  if (g_preview_block_until_ms[idx] != 0 &&
      (int32_t)(now - g_preview_block_until_ms[idx]) < 0) {
    return;
  }
  g_preview_block_until_ms[idx] = 0;

  if (process_preview_step(g_preview_timer_grid, g_preview_only_missing, kPreviewLoadsPerStep)) {
    stop_preview_timer();
  }
}

static void schedule_preview_load(GridType grid_type) {
  stop_preview_timer();
  const uint8_t idx = static_cast<uint8_t>(grid_type);
  if (idx < 3) {
    g_preview_block_until_ms[idx] = millis() + kPreviewDelayMs;
  }
  hide_preview_images(grid_type);
  g_preview_timer_grid = grid_type;
  g_preview_only_missing = true;
  g_preview_next_index = 0;
  g_preview_timer = lv_timer_create(preview_timer_cb, kPreviewStepMs, nullptr);
  if (!g_preview_timer) {
    if (idx < 3) g_preview_block_until_ms[idx] = 0;
    tiles_refresh_all_image_previews(grid_type, true);
  }
}

/* === Helper: Get grid config by type === */
static const TileGridConfig& getGridConfig(GridType type) {
  (void)type;
  return tileConfig.getActiveGrid();
}

/* === Helper: Get grid name for logging === */
static const char* getGridName(GridType type) {
  (void)type;
  return "TilesFolder";
}

static bool get_tile_layout(const Tile& tile, float& col, float& row, float& span_w, float& span_h) {
  return shownTileLayout(tile, col, row, span_w, span_h);
}

static void mark_occupied(bool occupied[GRID_SPACE_ROWS][GRID_SPACE_COLS], float col, float row, float span_w,
                          float span_h) {
  for (uint8_t r = static_cast<uint8_t>(row); r < row + span_h; ++r) {
    for (uint8_t c = static_cast<uint8_t>(col); c < col + span_w; ++c) {
      if (r < GRID_SPACE_ROWS && c < GRID_SPACE_COLS) {
        occupied[r][c] = true;
      }
    }
  }
}

static FolderCacheEntry* find_folder_cache(uint16_t folder_id) {
  for (size_t i = 0; i < g_folder_cache_slot_count; ++i) {
    FolderCacheEntry& entry = g_folder_cache[i];
    if (entry.folder_id == folder_id) {
      return &entry;
    }
  }
  return nullptr;
}

static void reconstruct_cache_entry(FolderCacheEntry& entry,
                                    uint16_t folder_id = kInvalidFolderId) {
  // Assignment from an empty Arduino String can retain the old capacity. Run
  // the real destructors so all per-tile String buffers are actually freed,
  // then reconstruct the address-stable slot in place.
  entry.~FolderCacheEntry();
  new (&entry) FolderCacheEntry();
  entry.folder_id = folder_id;
}

// The pages' overview pictures (page_preview.cpp), one per page (Home and
// tile_layouts::pages): kept so the overview reads no grid from storage
// (user 2026-10-13: the S3 keeps four built grids; from Home and four pages
// on, every opening read the others). Made from a built grid whenever the
// overview shows it or the grid is let go, from the stored one while the
// panel rests (prefill_page_picture); dropped when the grid changes (a Web
// Admin edit, the theme: process_folder_cache_invalidation). A few hundred
// bytes each, in PSRAM.
struct PagePicture {
  uint16_t folder_id = kInvalidFolderId;
  uint16_t count = 0;
  PageTileRect* rects = nullptr;  // TILES_PER_GRID
};
static PagePicture g_page_pictures[tile_layouts::kMaxPages + 1];

static bool is_page_folder(uint16_t folder_id) {
  return folder_id != kInvalidFolderId && tile_layouts::page_number(folder_id) >= 0;
}

static PagePicture* find_page_picture(uint16_t folder_id) {
  for (PagePicture& picture : g_page_pictures) {
    if (picture.folder_id == folder_id) return &picture;
  }
  return nullptr;
}

// The picture's slot for a page: its own, a free one or one of a folder
// that is no page any more.
static PagePicture* page_picture_slot(uint16_t folder_id) {
  PagePicture* slot = find_page_picture(folder_id);
  for (size_t i = 0; !slot && i < sizeof(g_page_pictures) / sizeof(g_page_pictures[0]); ++i) {
    PagePicture& picture = g_page_pictures[i];
    if (picture.folder_id == kInvalidFolderId || !is_page_folder(picture.folder_id)) slot = &picture;
  }
  if (!slot) return nullptr;
  if (!slot->rects) {
    slot->rects = static_cast<PageTileRect*>(
        heap_caps_malloc(TILES_PER_GRID * sizeof(PageTileRect), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!slot->rects) return nullptr;
  }
  slot->folder_id = folder_id;
  slot->count = 0;
  return slot;
}

static void forget_page_picture(uint16_t folder_id) {
  if (PagePicture* picture = find_page_picture(folder_id)) picture->folder_id = kInvalidFolderId;
}

static void forget_page_pictures() {
  for (PagePicture& picture : g_page_pictures) picture.folder_id = kInvalidFolderId;
}

// A grid's shown tiles: with its built objects the card colors as drawn,
// else the theme's card color; transparent cards are left out.
static size_t page_schematic_from(const TileGridConfig& config, lv_obj_t* const* objs, PageTileRect* out,
                                  size_t max) {
  size_t count = 0;
  for (size_t i = 0; i < TILES_PER_GRID && count < max; ++i) {
    const Tile& tile = config.tiles[i];
    float col = 0, row = 0, span_w = 1, span_h = 1;
    if (tile.type == TILE_EMPTY || !shownTileLayout(tile, col, row, span_w, span_h)) continue;
    uint32_t color = ui_theme::card();
    if (lv_obj_t* obj = objs ? objs[i] : nullptr) {
      if (lv_obj_get_style_bg_opa(obj, LV_PART_MAIN) < LV_OPA_50) continue;
      color = lv_color_to_u32(lv_obj_get_style_bg_color(obj, LV_PART_MAIN)) & 0xFFFFFF;
    } else if (tileTransparent(tile)) {
      continue;
    }
    out[count++] = {col, row, span_w, span_h, color};
  }
  return count;
}

static void keep_page_picture(uint16_t folder_id, const TileGridConfig& config, lv_obj_t* const* objs) {
  if (!is_page_folder(folder_id)) return;
  if (PagePicture* picture = page_picture_slot(folder_id)) {
    picture->count = static_cast<uint16_t>(page_schematic_from(config, objs, picture->rects, TILES_PER_GRID));
  }
}

static void release_cache_entry(FolderCacheEntry& entry, uint16_t next_folder_id) {
  // A page's built grid leaves its picture behind (its card colors as drawn).
  if (entry.grid && entry.grid_loaded && entry.widgets_valid && !entry.dirty) {
    keep_page_picture(entry.folder_id, entry.grid_config, entry.tile_objs);
  }
  lv_obj_t* grid = entry.grid;
  entry.grid = nullptr;
  if (grid) {
    // All callers run in the main loop, outside an LVGL event callback. A
    // synchronous delete cannot be silently lost on lv_async_call OOM and
    // completes every child LV_EVENT_DELETE before the slot is reused.
    lv_obj_delete(grid);
  }
  reconstruct_cache_entry(entry, next_folder_id);
}

static void clear_cache_entry(FolderCacheEntry& entry) {
  release_cache_entry(entry, entry.folder_id);
}

static void reset_cache_entry(FolderCacheEntry& entry) {
  release_cache_entry(entry, kInvalidFolderId);
}

static FolderCacheEntry* allocate_folder_cache(uint16_t folder_id) {
  if (FolderCacheEntry* existing = find_folder_cache(folder_id)) {
    return existing;
  }
  for (size_t i = 0; i < g_folder_cache_slot_count; ++i) {
    FolderCacheEntry& entry = g_folder_cache[i];
    if (entry.folder_id == kInvalidFolderId) {
      entry.folder_id = folder_id;
      return &entry;
    }
  }
  // A failed build or invalidation may leave a non-resident slot associated
  // with an old folder. Reclaim it without growing metadata per folder.
  for (size_t i = 0; i < g_folder_cache_slot_count; ++i) {
    FolderCacheEntry& entry = g_folder_cache[i];
    if (&entry != g_active_cache && !entry.grid) {
      reconstruct_cache_entry(entry, folder_id);
      return &entry;
    }
  }
  return nullptr;
}

static size_t resident_folder_cache_count() {
  size_t count = 0;
  for (size_t i = 0; i < g_folder_cache_slot_count; ++i) {
    const FolderCacheEntry& entry = g_folder_cache[i];
    if (entry.grid) ++count;
  }
  return count;
}

struct FolderCacheMemorySnapshot {
  uint32_t internal_free = 0;
  uint32_t internal_largest = 0;
  uint32_t dma_free = 0;
  uint32_t dma_largest = 0;
  uint32_t psram_free = 0;
};

static FolderCacheMemorySnapshot folder_cache_memory_snapshot() {
  FolderCacheMemorySnapshot snapshot;
  snapshot.internal_free =
      heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  snapshot.internal_largest =
      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  snapshot.dma_free = heap_caps_get_free_size(
      MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
  snapshot.dma_largest = heap_caps_get_largest_free_block(
      MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
  snapshot.psram_free =
      heap_caps_get_free_size(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  return snapshot;
}

// The reserves a grid build draws on. The largest DMA block is not among
// them on the P4: neither a build nor an eviction moves it (V2 b843: 23 KB
// against the 24 KB limit from the start, six grids evicted down to three
// with "largest=30->30", and 16 preloaded pages built and discarded, the
// loop held 110-250 ms each). It is charged to a build only when the build
// itself shrank it, see folder_cache_build_shrank_largest_block().
static bool folder_cache_post_build_reserve_ok(
    const FolderCacheMemorySnapshot& snapshot) {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  return snapshot.internal_free >= kFolderCacheMinInternalAfterBuild &&
         snapshot.dma_free >= kFolderCacheMinDmaAfterBuild &&
         snapshot.psram_free >= kFolderPreloadMinPsramBytes;
#else
  return snapshot.internal_free >= kFolderCachePreloadMinInternalAfterBuild &&
         snapshot.internal_largest >=
             kFolderCachePreloadMinLargestInternalAfterBuild;
#endif
}

static bool folder_cache_build_shrank_largest_block(
    const FolderCacheMemorySnapshot& before,
    const FolderCacheMemorySnapshot& after) {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  return after.dma_largest < kFolderCacheMinLargestDmaBlock &&
         after.dma_largest < before.dma_largest;
#else
  (void)before;
  (void)after;
  return false;
#endif
}

#if defined(CONFIG_IDF_TARGET_ESP32P4)
static void observe_folder_cache_build_cost(
    const FolderCacheMemorySnapshot& before,
    const FolderCacheMemorySnapshot& after) {
  const uint32_t internal_cost = before.internal_free > after.internal_free
                                     ? before.internal_free - after.internal_free
                                     : 0;
  const uint32_t dma_cost =
      before.dma_free > after.dma_free ? before.dma_free - after.dma_free : 0;
  if (internal_cost > g_folder_cache_observed_internal_cost) {
    g_folder_cache_observed_internal_cost = internal_cost;
  }
  if (dma_cost > g_folder_cache_observed_dma_cost) {
    g_folder_cache_observed_dma_cost = dma_cost;
  }
}
#endif

static bool folder_cache_has_growth_headroom() {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  const FolderCacheMemorySnapshot snapshot = folder_cache_memory_snapshot();
  return snapshot.internal_free >=
             kFolderCacheMinInternalAfterBuild +
                 g_folder_cache_observed_internal_cost &&
         snapshot.dma_free >=
             kFolderCacheMinDmaAfterBuild + g_folder_cache_observed_dma_cost &&
         snapshot.psram_free >= kFolderPreloadMinPsramBytes;
#else
  const uint32_t internal_free =
      heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  const uint32_t largest_internal =
      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  return internal_free >= kFolderCacheGrowMinInternalFreeBytes &&
         largest_internal >= kFolderCacheGrowMinLargestInternalBytes;
#endif
}

static bool folder_cache_requires_eviction_before_build() {
  const size_t resident = resident_folder_cache_count();
  if (g_folder_cache_slot_count == 0 || resident >= g_folder_cache_slot_count) {
    return true;
  }
  if (resident < kMinResidentFolderUiCaches) return false;
  if (folder_cache_has_growth_headroom()) return false;

#if defined(CONFIG_IDF_TARGET_ESP32P4)
  const FolderCacheMemorySnapshot snapshot = folder_cache_memory_snapshot();
  Serial.printf(
      "[Tiles] folder-cache growth stopped at %u grids | int=%lu KB "
      "dma=%lu KB largest_dma=%lu KB psram=%lu KB estimate=%lu/%lu KB\n",
      static_cast<unsigned>(resident),
      static_cast<unsigned long>(snapshot.internal_free / 1024),
      static_cast<unsigned long>(snapshot.dma_free / 1024),
      static_cast<unsigned long>(snapshot.dma_largest / 1024),
      static_cast<unsigned long>(snapshot.psram_free / 1024),
      static_cast<unsigned long>(g_folder_cache_observed_internal_cost / 1024),
      static_cast<unsigned long>(g_folder_cache_observed_dma_cost / 1024));
#else
  Serial.printf(
      "[Tiles] folder-cache growth stopped at %u grids | int=%lu KB largest=%lu KB\n",
      static_cast<unsigned>(resident),
      static_cast<unsigned long>(
          heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) / 1024),
      static_cast<unsigned long>(heap_caps_get_largest_free_block(
                                     MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT) /
                                 1024));
#endif
  return true;
}

static FolderCacheEntry* find_folder_cache_eviction_candidate(
    uint16_t requested_folder_id, bool for_preload) {
  FolderCacheEntry* best = nullptr;
  bool best_outside_working_set = false;
  size_t best_priority = 0;
  uint32_t best_age = 0;
  const uint32_t now = millis();
  const size_t requested_priority =
      navigation_preload_priority(requested_folder_id);
  // Home leaves the cache only when nothing else can, and a background
  // preload never displaces it. On every chip: the P4 had no such rule, and
  // with its cache held at three grids a tap on a folder threw Home out, so
  // the swipe back built it anew (V2 log 2026-12-09: folder-switch 587 ms).
  static constexpr uint16_t kRootFolderId = 0;
  FolderCacheEntry* root_fallback = nullptr;

  for (size_t i = 0; i < g_folder_cache_slot_count; ++i) {
    FolderCacheEntry& entry = g_folder_cache[i];
    if (!entry.grid || &entry == g_active_cache ||
        entry.folder_id == requested_folder_id) {
      continue;
    }
    // Parent/back is the one target that must survive every lower-priority
    // preload and every normal child navigation. The active grid is excluded
    // above and becomes the new parent after entering a child.
    if (navigation_folder_is_parent(entry.folder_id)) continue;
    if (entry.folder_id == kRootFolderId) {
      root_fallback = &entry;
      continue;
    }

    const uint32_t age = now - entry.last_used_ms;
    const size_t priority = navigation_preload_priority(entry.folder_id);
    const bool outside_working_set =
        priority >= g_navigation_preload_target_count;

    // A background preload may replace stale/outside entries or a strictly
    // lower-priority target only. It must never evict an already resident
    // higher-priority target to make room for a later one.
    if (for_preload && !outside_working_set &&
        requested_priority < g_navigation_preload_target_count &&
        priority <= requested_priority) {
      continue;
    }

    bool prefer = !best;
    if (best) {
      if (outside_working_set != best_outside_working_set) {
        prefer = outside_working_set;
      } else if (!outside_working_set && priority != best_priority) {
        prefer = priority > best_priority;
      } else {
        prefer = age > best_age;
      }
    }
    if (!prefer) continue;
    best = &entry;
    best_outside_working_set = outside_working_set;
    best_priority = priority;
    best_age = age;
  }
  if (!best && !for_preload) return root_fallback;
  return best;
}

static bool evict_folder_cache_before_build(uint16_t requested_folder_id,
                                            bool for_preload = false) {
  FolderCacheEntry* victim =
      find_folder_cache_eviction_candidate(requested_folder_id, for_preload);
  if (!victim) return false;

  const uint16_t victim_id = victim->folder_id;
  const uint32_t started_ms = millis();
  const size_t resident_before = resident_folder_cache_count();
  const uint32_t int_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  const uint32_t largest_before =
      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  const uint32_t children_before = g_tiles_roots[0]
                                       ? lv_obj_get_child_count(g_tiles_roots[0])
                                       : 0;
  uint32_t lvgl_used_before = 0;
  if (lv_is_initialized()) {
    lv_mem_monitor_t monitor{};
    lv_mem_monitor(&monitor);
    lvgl_used_before = monitor.total_size - monitor.free_size;
  }

  reset_cache_entry(*victim);

  uint32_t lvgl_used_after = 0;
  if (lv_is_initialized()) {
    lv_mem_monitor_t monitor{};
    lv_mem_monitor(&monitor);
    lvgl_used_after = monitor.total_size - monitor.free_size;
  }
  Serial.printf(
      "[Tiles] folder-cache evict folder=%u before folder=%u mode=%s in %lu ms | "
      "resident=%u->%u | int=%lu->%lu KB largest=%lu->%lu KB | "
      "LVGL=%lu->%lu KB | root-children=%lu->%lu\n",
      static_cast<unsigned>(victim_id),
      static_cast<unsigned>(requested_folder_id),
      for_preload ? "preload" : "click",
      static_cast<unsigned long>(millis() - started_ms),
      static_cast<unsigned>(resident_before),
      static_cast<unsigned>(resident_folder_cache_count()),
      static_cast<unsigned long>(int_before / 1024),
      static_cast<unsigned long>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
      static_cast<unsigned long>(largest_before / 1024),
      static_cast<unsigned long>(
          heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
      static_cast<unsigned long>(lvgl_used_before / 1024),
      static_cast<unsigned long>(lvgl_used_after / 1024),
      static_cast<unsigned long>(children_before),
      static_cast<unsigned long>(g_tiles_roots[0]
                                     ? lv_obj_get_child_count(g_tiles_roots[0])
                                     : 0));
  return true;
}

static bool rebuild_folder_cache_index() {
  if (!ensure_folder_cache_storage()) return false;
  for (size_t i = 0; i < g_folder_cache_slot_count; ++i) {
    reset_cache_entry(g_folder_cache[i]);
  }
  return true;
}

static void snapshot_active_cache() {
  if (!g_active_cache) return;
  tile_renderer_snapshot_tab0(&g_active_cache->widgets);
  memcpy(g_active_cache->tile_objs, g_tiles_objs[static_cast<uint8_t>(GridType::TAB0)], sizeof(g_active_cache->tile_objs));
  g_active_cache->widgets_valid = true;
  g_active_cache->grid = g_tiles_grids[static_cast<uint8_t>(GridType::TAB0)];
  g_active_cache->loaded = (g_active_cache->grid != nullptr) && g_tiles_loaded[static_cast<uint8_t>(GridType::TAB0)];
  g_active_cache->grid_config = tileConfig.getActiveGrid();
  g_active_cache->grid_loaded = true;
  g_active_cache->last_used_ms = millis();
}

static void restore_active_cache(FolderCacheEntry& entry) {
  const uint8_t idx = static_cast<uint8_t>(GridType::TAB0);
  g_active_cache = &entry;
  g_tiles_grids[idx] = entry.grid;
  g_tiles_loaded[idx] = entry.loaded && (entry.grid != nullptr);
  memcpy(g_tiles_objs[idx], entry.tile_objs, sizeof(entry.tile_objs));
  if (entry.widgets_valid) {
    tile_renderer_restore_tab0(&entry.widgets);
  }
}

// A hidden page is built in steps: the loop, and with it touch and drawing,
// runs between them. In one piece the build held the panel for 52-186 ms on
// the V2 and 200-450 ms on the S3, page after page while it rests, and a tap
// had to wait for it.
struct PageBuild {
  uint16_t folder_id = kInvalidFolderId;  // the page under way
  uint8_t next = 0;                       // its next tile; TILES_PER_GRID: the rest
  uint32_t icon_generation = 0;           // when it began
  uint16_t steps = 0;
  uint32_t longest_us = 0;
  uint32_t us[7] = {};  // prepare, load, grid, tiles and their states, bar, layout, swaps
};
static PageBuild g_page_build;
#if defined(CONFIG_IDF_TARGET_ESP32P4)
static constexpr uint32_t kPageBuildStepUs = 8000;
#else
static constexpr uint32_t kPageBuildStepUs = 12000;
#endif

// Updates waiting for the shown page go to its widgets before the TAB0 tables
// hold a hidden page's: they are keyed by the tile's place only, and restoring
// the tables starts a new layout generation, which drops what is left.
static void process_waiting_tile_updates() {
  process_sensor_update_queue();
  process_switch_update_queue();
  process_climate_update_queue();
  process_cover_update_queue();
  process_binary_sensor_update_queue();
  process_weather_update_queue();
}

// Builds `entry` for `budget_us`, at least one tile. True when there is nothing
// left to do: the page is complete (entry.loaded) or it could not be built. A
// page that was changed meanwhile begins anew.
static bool advance_page_build(FolderCacheEntry& entry, GridType grid_type, uint32_t budget_us) {
  const uint8_t idx = static_cast<uint8_t>(grid_type);
  if (!g_tiles_roots[idx]) return true;
  const uint32_t t_start = micros();
  if (!ensure_cache_build_snapshot()) return true;
  PageBuild& build = g_page_build;
  const bool go_on = build.folder_id == entry.folder_id && entry.grid && entry.grid_loaded && !entry.loaded &&
                     !entry.dirty;
  uint32_t t = t_start;
  const auto took = [&t, &build](int part) {
    const uint32_t now = micros();
    build.us[part] += now - t;
    t = now;
  };

  process_waiting_tile_updates();
  if (!go_on) {
    build = PageBuild();
    build.icon_generation = g_tiles_icon_generation;
    clear_cache_entry(entry);
    took(0);
    if (!entry.grid_loaded || entry.dirty) {
      if (entry.folder_id == tileConfig.getActiveFolderId()) {
        entry.grid_config = tileConfig.getActiveGrid();
      } else if (!tileConfig.loadFolderGrid(entry.folder_id, entry.grid_config)) {
        Serial.printf("[Tiles] ERROR: Grid configuration for folder=%u not loaded\n",
                      static_cast<unsigned>(entry.folder_id));
        return true;
      }
      entry.grid_loaded = true;
    }
    took(1);
  }
  const TileGridConfig& config = entry.grid_config;

  tile_renderer_snapshot_tab0(g_cache_build_saved_widgets);
  // The hidden folder's widgets sit in the TAB0 arrays now, so its state
  // updates must resolve their tiles from this grid. Before, a preloaded
  // folder took the icon colors of the visible folder's tile at the same
  // index, and Binary sensors kept that color after the switch because the
  // unchanged payload is skipped there.
  if (go_on) {
    tile_renderer_restore_tab0(&entry.widgets);
    tile_renderer_set_build_grid(&config);
    took(6);
  } else {
    took(6);
    entry.grid = create_tiles_grid(g_tiles_roots[idx]);
    if (!entry.grid) {
      tile_renderer_restore_tab0(g_cache_build_saved_widgets);
      return true;
    }
    lv_obj_add_flag(entry.grid, LV_OBJ_FLAG_HIDDEN);
    tile_renderer_set_build_grid(&config);
    render_tile_grid_begin(entry.grid, config, grid_type, entry.tile_objs);
    entry.dirty = false;
    build.folder_id = entry.folder_id;
    took(2);
  }

  // Nothing of a hidden grid can be marked for drawing, but LVGL asks up the
  // tree for each of the 7,500 style changes of a page (callgrind on the Linux
  // build, 2026-12-23). What the shown page still has to lay out goes first:
  // the tiles below may lay out the screen, and a shown object that moves then
  // must be marked.
  lv_display_t* display = lv_obj_get_display(entry.grid);
  lv_obj_update_layout(g_tiles_roots[idx]);
  bool tile_built = false;
  while (build.next < TILES_PER_GRID) {
    if (display) lv_display_enable_invalidation(display, false);
    const bool shown = render_grid_tile(entry.grid, config, build.next, grid_type, g_tiles_scene_cbs[idx], entry.tile_objs);
    if (display) lv_display_enable_invalidation(display, true);
    if (shown) {
      // Warm hidden folder caches with lightweight states only. Media payloads
      // can include cover data and are applied when the folder becomes visible.
      enqueue_cached_tile_state(grid_type, config.tiles[build.next], build.next, false);
      process_waiting_tile_updates();
      tile_built = true;
    }
    ++build.next;
    if (shown && micros() - t_start >= budget_us) break;
  }
  took(3);
  // The bar and the layout come in this step, too, if there is time, and in the
  // next one in any case.
  const bool done = build.next >= TILES_PER_GRID && (!tile_built || micros() - t_start < budget_us);
  if (done) {
    if (display) lv_display_enable_invalidation(display, false);
    home_bar::build(entry.grid, entry.folder_id);
    if (display) lv_display_enable_invalidation(display, true);
    took(4);
  }
  tile_renderer_set_build_grid(nullptr);
  if (done) {
    lv_obj_update_layout(entry.grid);
    took(5);
  }
  tile_renderer_snapshot_tab0(&entry.widgets);
  tile_renderer_restore_tab0(g_cache_build_saved_widgets);
  took(6);
  ++build.steps;
  build.longest_us = std::max<uint32_t>(build.longest_us, micros() - t_start);
  if (!done) return false;

  entry.widgets_valid = true;
  entry.loaded = true;
  entry.icon_generation = build.icon_generation;
  entry.last_used_ms = millis();
  uint32_t total_us = 0;
  for (const uint32_t part : build.us) total_us += part;
  Serial.printf("[Tiles] cache build folder=%u us: prepare=%u load=%u grid=%u tiles=%u bar=%u layout=%u swaps=%u "
                "total=%u steps=%u longest=%u\n",
                static_cast<unsigned>(entry.folder_id), static_cast<unsigned>(build.us[0]),
                static_cast<unsigned>(build.us[1]), static_cast<unsigned>(build.us[2]),
                static_cast<unsigned>(build.us[3]), static_cast<unsigned>(build.us[4]),
                static_cast<unsigned>(build.us[5]), static_cast<unsigned>(build.us[6]),
                static_cast<unsigned>(total_us), static_cast<unsigned>(build.steps),
                static_cast<unsigned>(build.longest_us));
  build.folder_id = kInvalidFolderId;
  return true;
}

// The whole page now, or what is left of one under way: somebody waits for it.
static void build_folder_cache_entry(FolderCacheEntry& entry, GridType grid_type) {
  while (!advance_page_build(entry, grid_type, UINT32_MAX)) {
  }
}

// The next page beside the prepared ones (head bar layout): pages are reached
// by swiping, not through a Folder tile, so the folders behind the targets
// never found them (S3 b729/b730 logs: pages 20 and 23 were built at their
// first showing, 256 and 162 ms of waiting). Nearest to the shown page first.
// Icons outside the built-in set are read from the icon file at their first
// draw (S3 b731 log: four icons of a prepared page cost 7-8 ms each in its
// first frame). A grid built ahead reads them ahead too.
static uint32_t warm_icon_glyphs(lv_obj_t* obj) {
  uint32_t read = 0;
  if (lv_obj_check_type(obj, &lv_label_class)) {
    read += mdi_icon_cache::warm_text(lv_obj_get_style_text_font(obj, LV_PART_MAIN), lv_label_get_text(obj));
  }
  const uint32_t children = lv_obj_get_child_count(obj);
  for (uint32_t i = 0; i < children; ++i) read += warm_icon_glyphs(lv_obj_get_child(obj, static_cast<int32_t>(i)));
  return read;
}

static uint16_t further_page_candidate(uint16_t source) {
  const int page = grid_layout::head_bar() ? tile_layouts::page_number(source) : -1;
  if (page < 0) return kInvalidFolderId;
  uint16_t pages[tile_layouts::kMaxPages];
  const int count = static_cast<int>(tile_layouts::pages(pages));
  for (int distance = 1; distance <= count; ++distance) {
    for (const int neighbour : {page + distance, page - distance}) {
      if (neighbour < 0 || neighbour > count) continue;
      const uint16_t folder_id = neighbour == 0 ? TileConfig::rootFolderId() : pages[neighbour - 1];
      if (folder_id == kInvalidFolderId || folder_id == source || !tileConfig.folderExists(folder_id) ||
          navigation_preload_priority(folder_id) < g_navigation_preload_target_count) {
        continue;
      }
      const FolderCacheEntry* have = find_folder_cache(folder_id);
      if (have && have->grid && have->loaded && have->widgets_valid && !have->dirty) continue;
      return folder_id;
    }
  }
  return kInvalidFolderId;
}

// The next folder worth preparing while the panel rests: a page beside the
// prepared ones, then a folder behind a prepared target (a Folder tile of its
// grid that is not prepared yet). Only into a free slot; nothing is given up
// for it.
static bool add_further_navigation_target() {
  if (g_navigation_preload_target_count >= kNavigationPlanSlots) return false;
  if (resident_folder_cache_count() >= g_folder_cache_slot_count) return false;
#if !defined(CONFIG_IDF_TARGET_ESP32P4)
  if (resident_folder_cache_count() >= kMaxPreloadResidentGrids) return false;
#endif
  const uint16_t source = g_active_cache ? g_active_cache->folder_id : kInvalidFolderId;
  const uint16_t further_page = further_page_candidate(source);
  if (further_page != kInvalidFolderId) {
    if (folder_cache_requires_eviction_before_build()) return false;
    g_navigation_preload_targets[g_navigation_preload_target_count++] = further_page;
    Serial.printf("[Tiles] nav-preload further page folder=%u\n", static_cast<unsigned>(further_page));
    return true;
  }
  for (size_t i = 0; i < g_navigation_preload_target_count; ++i) {
    const FolderCacheEntry* from = find_folder_cache(g_navigation_preload_targets[i]);
    if (!from || !from->grid || !from->grid_loaded || from->dirty) continue;
    for (uint8_t t = 0; t < TILES_PER_GRID; ++t) {
      const Tile& tile = from->grid_config.tiles[t];
      if (tile.type != TILE_FOLDER) continue;
      const uint16_t folder_id = navigation_folder_id_from_tile(tile);
      if (folder_id == kInvalidFolderId || folder_id == source || !tileConfig.folderExists(folder_id) ||
          navigation_preload_priority(folder_id) < g_navigation_preload_target_count) {
        continue;
      }
      const FolderCacheEntry* have = find_folder_cache(folder_id);
      if (have && have->grid && have->loaded && have->widgets_valid && !have->dirty) continue;
      if (folder_cache_requires_eviction_before_build()) return false;
      g_navigation_preload_targets[g_navigation_preload_target_count++] = folder_id;
      Serial.printf("[Tiles] nav-preload further folder=%u behind folder=%u\n", static_cast<unsigned>(folder_id),
                    static_cast<unsigned>(from->folder_id));
      return true;
    }
  }
  return false;
}

// How long the page's graphs have not looked for a newer day: since the page
// was left or prepared, or since they were filled ahead. A day that came in
// that very millisecond counts as newer.
static uint32_t graphs_waited_ms(const FolderCacheEntry& entry, uint32_t now) {
  const uint32_t left_ms = entry.last_used_ms - 1;
  return now - (static_cast<int32_t>(entry.days_ms - left_ms) > 0 ? entry.days_ms : left_ms);
}

static void fill_hidden_graphs() {
  for (size_t i = 0; g_folder_cache && i < g_folder_cache_slot_count; ++i) {
    FolderCacheEntry& entry = g_folder_cache[i];
    if (&entry == g_active_cache || !entry.grid || !entry.loaded || !entry.widgets_valid || entry.dirty) continue;
    const uint32_t now = millis();
    tile_graph_fill_hidden(entry.grid_config, entry.widgets.sensors, graphs_waited_ms(entry, now));
    entry.days_ms = now - 1;  // one that comes in this millisecond is taken next time
  }
}

// The prepared pages' graphs and Settings are kept ready to show, once every
// page is prepared, under the same conditions and a part at a time. Looked
// after now and then only, they rarely change while they are not shown.
static void prepare_the_rest_while_resting() {
  constexpr uint32_t kLookMs = 2000;
  static uint32_t not_before_ms = 0;
  const uint32_t now = millis();
  if (static_cast<int32_t>(now - not_before_ms) < 0 || !g_navigation_further_closed ||
      g_navigation_preload_cursor < g_navigation_preload_target_count || g_folder_switch_pending ||
      powerManager.isInSleep() || is_image_screensaver_visible() ||
      now - displayManager.getLastActivityTime() < kNavigationPreloadIdleMs ||
      mqttInboundBusy(kNavigationPreloadQuietMs)) {
    return;
  }
  fill_hidden_graphs();
  const bool graph = sensor_graph_prepare_hidden();
  const bool settings = !graph && settings_prepare_ahead();
  not_before_ms = millis() + (graph ? 20 : settings ? kNavigationPreloadStepGapMs : kLookMs);
  if (graph || settings) {
    Serial.printf("[Tiles] %s ready ahead in %lu ms\n", graph ? "A graph's pictures" : "A part of Settings",
                  static_cast<unsigned long>(millis() - now));
  }
}

static void process_navigation_preload() {
  const bool plan_done = g_navigation_preload_cursor >= g_navigation_preload_target_count;
  if ((plan_done && g_navigation_further_closed) ||
      g_folder_switch_pending || powerManager.isInSleep() ||
      is_image_screensaver_visible()) {
    return;
  }

  const uint32_t now = millis();
  if (static_cast<int32_t>(now - g_navigation_preload_not_before_ms) < 0) {
    return;
  }
  if (now - displayManager.getLastActivityTime() < kNavigationPreloadIdleMs) {
    return;
  }
  // A hidden grid build takes the loop's time (S3: 200-450 ms). During a burst of
  // Bridge messages (start, snapshot) the inbound queue would overflow.
  if (mqttInboundBusy(kNavigationPreloadQuietMs)) {
    return;
  }
  if (plan_done && !add_further_navigation_target()) {
    g_navigation_further_closed = true;
    return;
  }

  while (g_navigation_preload_cursor < g_navigation_preload_target_count) {
    const uint16_t folder_id =
        g_navigation_preload_targets[g_navigation_preload_cursor];
    FolderCacheEntry* target = find_folder_cache(folder_id);
    // A grid built before Home Assistant's first icons would fetch them at
    // its first showing, 83-109 ms before anything is drawn (V2 log
    // 2026-12-09, pages preloaded during the start). It is built again
    // here, while nobody waits.
    const bool before_first_icons =
        target && g_tiles_first_icon_generation &&
        target->icon_generation < g_tiles_first_icon_generation;
    if (target && target->grid && target->loaded && target->widgets_valid &&
        target->grid_loaded && !target->dirty && !before_first_icons) {
      ++g_navigation_preload_cursor;
      continue;
    }

    if (!target) target = allocate_folder_cache(folder_id);
    if (!target) {
      if (evict_folder_cache_before_build(folder_id, true)) {
        g_navigation_preload_not_before_ms =
            millis() + kNavigationPreloadStepGapMs;
        return;
      }
      Serial.printf("[Tiles] nav-preload no slot for folder=%u\n",
                    static_cast<unsigned>(folder_id));
      // Later targets are lower priority and must not displace anything that
      // was kept for this one.
      g_navigation_preload_cursor = g_navigation_preload_target_count;
      return;
    }

    if (!target->grid && folder_cache_requires_eviction_before_build()) {
      if (evict_folder_cache_before_build(folder_id, true)) {
        g_navigation_preload_not_before_ms =
            millis() + kNavigationPreloadStepGapMs;
        return;
      }
      Serial.printf(
          "[Tiles] nav-preload stopped for folder=%u: no safe victim\n",
          static_cast<unsigned>(folder_id));
      g_navigation_preload_cursor = g_navigation_preload_target_count;
      return;
    }
#if !defined(CONFIG_IDF_TARGET_ESP32P4)
    if (!target->grid &&
        resident_folder_cache_count() >= kMaxPreloadResidentGrids) {
      if (evict_folder_cache_before_build(folder_id, true)) {
        g_navigation_preload_not_before_ms =
            millis() + kNavigationPreloadStepGapMs;
        return;
      }
      g_navigation_preload_cursor = g_navigation_preload_target_count;
      return;
    }
#endif
    if (!target->grid &&
        !folder_cache_post_build_reserve_ok(folder_cache_memory_snapshot())) {
      // Building first and rolling back would block the loop for nothing.
      const FolderCacheMemorySnapshot low = folder_cache_memory_snapshot();
      Serial.printf(
          "[Tiles] nav-preload paused for folder=%u: int=%lu KB largest=%lu KB dma=%lu KB\n",
          static_cast<unsigned>(folder_id),
          static_cast<unsigned long>(low.internal_free / 1024),
          static_cast<unsigned long>(low.internal_largest / 1024),
          static_cast<unsigned long>(low.dma_free / 1024));
      g_navigation_preload_cursor = g_navigation_preload_target_count;
      return;
    }

    // One step per loop pass; a touch in between pauses the build (the idle
    // time above).
    static FolderCacheMemorySnapshot memory_before;
    static uint32_t started_ms = 0;
    if (g_page_build.folder_id != folder_id || !target->grid) {
      memory_before = folder_cache_memory_snapshot();
      started_ms = millis();
    }
    if (!advance_page_build(*target, GridType::TAB0, kPageBuildStepUs)) return;
    const FolderCacheMemorySnapshot memory_after =
        folder_cache_memory_snapshot();
#if defined(CONFIG_IDF_TARGET_ESP32P4)
    observe_folder_cache_build_cost(memory_before, memory_after);
#endif
    if (target->grid && target->loaded && target->widgets_valid) {
      const uint32_t icons_started_ms = millis();
      const uint32_t icons_read = warm_icon_glyphs(target->grid);
      if (icons_read) {
        Serial.printf("[Tiles] nav-preload icons folder=%u: %lu read from the icon file in %lu ms\n",
                      static_cast<unsigned>(folder_id), static_cast<unsigned long>(icons_read),
                      static_cast<unsigned long>(millis() - icons_started_ms));
      }
      if (!folder_cache_post_build_reserve_ok(memory_after) ||
          folder_cache_build_shrank_largest_block(memory_before, memory_after)) {
        Serial.printf(
            "[Tiles] nav-preload rollback folder=%u: reserve below threshold | "
            "int=%lu KB dma=%lu KB largest_dma=%lu KB psram=%lu KB\n",
            static_cast<unsigned>(folder_id),
            static_cast<unsigned long>(memory_after.internal_free / 1024),
            static_cast<unsigned long>(memory_after.dma_free / 1024),
            static_cast<unsigned long>(memory_after.dma_largest / 1024),
            static_cast<unsigned long>(memory_after.psram_free / 1024));
        reset_cache_entry(*target);
        g_navigation_preload_cursor = g_navigation_preload_target_count;
        return;
      }
      Serial.printf(
          "[Tiles] nav-preload built folder=%u in %lu ms | resident=%u/%u "
          "int=%lu KB dma=%lu KB largest_dma=%lu KB cost=%lu/%lu KB\n",
          static_cast<unsigned>(folder_id),
          static_cast<unsigned long>(millis() - started_ms),
          static_cast<unsigned>(resident_folder_cache_count()),
          static_cast<unsigned>(g_folder_cache_slot_count),
          static_cast<unsigned long>(memory_after.internal_free / 1024),
          static_cast<unsigned long>(memory_after.dma_free / 1024),
          static_cast<unsigned long>(memory_after.dma_largest / 1024),
          static_cast<unsigned long>(
              (memory_before.internal_free > memory_after.internal_free
                   ? memory_before.internal_free - memory_after.internal_free
                   : 0) /
              1024),
          static_cast<unsigned long>(
              (memory_before.dma_free > memory_after.dma_free
                   ? memory_before.dma_free - memory_after.dma_free
                   : 0) /
              1024));
    } else {
      Serial.printf("[Tiles] nav-preload build failed for folder=%u\n",
                    static_cast<unsigned>(folder_id));
      reset_cache_entry(*target);
    }
    ++g_navigation_preload_cursor;
    g_navigation_preload_not_before_ms =
        millis() + kNavigationPreloadStepGapMs;
    return;  // At most one expensive hidden-grid build per loop iteration.
  }
}

#if !defined(CONFIG_IDF_TARGET_ESP32P4)
// S3: when internal RAM runs low at runtime, give back one hidden grid (Back
// and Home stay as long as anything else can go). It is rebuilt on its next
// visit.
static void release_folder_cache_under_pressure() {
  static uint32_t last_check_ms = 0;
  const uint32_t now = millis();
  if (last_check_ms != 0 && now - last_check_ms < 2000UL) return;
  last_check_ms = now;
  if (g_folder_switch_pending || resident_folder_cache_count() <= 1) return;
  const uint32_t internal_free =
      heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  const uint32_t largest =
      heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  if (internal_free >= kFolderCachePressureInternalBytes &&
      largest >= kFolderCachePressureLargestBytes) {
    return;
  }
  Serial.printf(
      "[Tiles] folder-cache memory pressure int=%lu KB largest=%lu KB: "
      "releasing a hidden grid\n",
      static_cast<unsigned long>(internal_free / 1024),
      static_cast<unsigned long>(largest / 1024));
  evict_folder_cache_before_build(kInvalidFolderId, false);
}
#endif

/* === Create tiles grid === */
static lv_obj_t* create_tiles_grid(lv_obj_t* parent) {
  if (!parent) return nullptr;
  lv_obj_t* grid = lv_obj_create(parent);
  lv_obj_set_style_bg_color(grid, lv_color_hex(ui_theme::screen()), 0);
  lv_obj_set_style_bg_opa(grid, LV_OPA_COVER, 0);
  // Square, so the grid answers LVGL's cover search for every band and the
  // backgrounds under it are left out (UIManager::buildUI).
  lv_obj_set_style_radius(grid, 0, 0);
  lv_obj_set_style_border_width(grid, 0, 0);
  lv_obj_set_style_pad_left(grid, GRID_PAD_LEFT, 0);
  lv_obj_set_style_pad_right(grid, GRID_PAD_RIGHT, 0);
  lv_obj_set_style_pad_top(grid, GRID_PAD_TOP, 0);
  lv_obj_set_style_pad_bottom(grid, GRID_PAD_BOTTOM, 0);
  lv_obj_remove_flag(grid, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(grid, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_pad_column(grid, GAP, 0);
  lv_obj_set_style_pad_row(grid, GAP, 0);

  // The shown grid's tracks (grid_layout.h), fixed for this boot; an upright
  // layout's half row is a last track half a cell high (a half-height tile
  // there, tile_geometry::extent).
  static lv_coord_t col_dsc[GRID_SPACE_COLS + 1];
  static lv_coord_t row_dsc[GRID_SPACE_ROWS + 1];
  static bool dsc_ready = false;
  if (!dsc_ready) {
    build_grid_track_descriptors(col_dsc, GRID_SHOWN_COLS, GRID_CELL_W);
    build_grid_track_descriptors(row_dsc, GRID_SHOWN_ROWS, GRID_CELL_H);
    if (grid_layout::shown().half_row) {
      row_dsc[GRID_SHOWN_ROWS] = tile_geometry::extent(GRID_SHOWN_ROWS, 0.5f, GRID_CELL_H, GAP);
      row_dsc[GRID_SHOWN_ROWS + 1] = LV_GRID_TEMPLATE_LAST;
    }
    dsc_ready = true;
  }
  lv_obj_set_layout(grid, LV_LAYOUT_GRID);
  lv_obj_set_grid_dsc_array(grid, col_dsc, row_dsc);
  return grid;
}

// Tiles of the visible grid whose rule entity (tile_icon_source.h) changed;
// the loop task reapplies their rules from the entity cache. MQTT dispatch
// only sets bits here and never touches LVGL.
static std::atomic<uint64_t> g_icon_source_pending{0};

// True when the tile's enabled rules take their color from `entity_id` (its
// own entity or another one). The record is read in place, so MQTT dispatch
// allocates nothing.
static bool tile_icon_source_matches(const Tile& tile, const char* entity_id) {
  if (!tileTypeHasIconColors(tile.type) || !tile.icon_colors.length()) return false;
  const tile_icon_colors::Source layer = tile_icon_colors::source_of(tile.icon_colors.c_str());
  if (layer.mode == tile_icon_colors::SourceMode::None || !layer.enabled) return false;
  if (layer.self) return tile.sensor_entity.equalsIgnoreCase(entity_id);
  return strlen(entity_id) == layer.entity_len && strncasecmp(layer.entity, entity_id, layer.entity_len) == 0;
}

void tiles_request_rule_refresh(GridType grid_type, uint8_t index) {
  if (grid_type == GridType::TAB0 && index < TILES_PER_GRID) {
    g_icon_source_pending.fetch_or(uint64_t{1} << index);
  }
}

void process_icon_source_updates() {
  uint64_t pending = g_icon_source_pending.exchange(0);
  if (!pending) return;
  const uint8_t idx = static_cast<uint8_t>(GridType::TAB0);
  if (!g_tiles_loaded[idx]) return;
  const TileGridConfig& config = getGridConfig(GridType::TAB0);
  for (uint8_t i = 0; i < TILES_PER_GRID && pending; ++i) {
    const uint64_t bit = uint64_t{1} << i;
    if (!(pending & bit)) continue;
    pending &= ~bit;
    tile_icon_source::refresh_card(g_tiles_objs[idx][i], config.tiles[i]);
  }
}

// Hidden cache builds omit Media until its widgets become visible.
static inline void enqueue_cached_tile_state(GridType grid_type, const Tile& tile,
                                             uint8_t index, bool include_media) {
  if (!tileTypeUsesCachedEntityState(tile.type)) return;
  if (!include_media && tile.type == TILE_MEDIA) return;
  if (tile.sensor_entity.length() == 0) return;
  if (tileTypeIsEditableValue(tile.type)) { refresh_editable_tile(grid_type, index); return; }

  String payload;
  if (!get_cached_or_initial_payload(tile, payload)) return;

  if (tile.type == TILE_SENSOR || tile.type == TILE_ENERGY) {
    String unit = resolve_tile_sensor_unit(tile);
    const char* unit_cstr = unit.length() > 0 ? unit.c_str() : nullptr;
    queue_sensor_tile_update(grid_type, index, payload.c_str(), unit_cstr);
  } else if (tile.type == TILE_SWITCH) {
    queue_switch_tile_update(grid_type, index, payload.c_str());
  } else if (tile.type == TILE_WEATHER) {
    queue_weather_tile_update(grid_type, index, payload.c_str());
  } else if (tile.type == TILE_MEDIA) {
    queue_media_tile_update(grid_type, index, payload.c_str());
  } else if (tile.type == TILE_CLIMATE) {
    queue_climate_tile_update(grid_type, index, payload.c_str());
  } else if (tile.type == TILE_COVER) {
    queue_cover_tile_update(grid_type, index, payload.c_str());
  } else if (tile.type == TILE_BINARY_SENSOR) {
    queue_binary_sensor_tile_update(grid_type, index, payload.c_str());
  }
}

static void apply_cached_states(GridType grid_type, const TileGridConfig& config, bool include_media) {
  uint64_t icon_sources = 0;
  for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
    enqueue_cached_tile_state(grid_type, config.tiles[i], i, include_media);
    if (tileTypeHasIconColors(config.tiles[i].type) && config.tiles[i].icon_colors.length()) {
      icon_sources |= uint64_t{1} << i;
    }
  }
  // Visible grids (the only callers that include Media) reapply the rules
  // from the latest states; hidden cache builds take them from the cache
  // while rendering (render_tile).
  if (include_media && grid_type == GridType::TAB0 && icon_sources) {
    g_icon_source_pending.fetch_or(icon_sources);
  }
}

void tiles_refresh_visible_from_cache() {
  g_visible_cache_refresh_requested = false;
  const GridType grid_type = GridType::TAB0;
  const uint8_t idx = static_cast<uint8_t>(grid_type);
  if (idx >= 3 || !g_tiles_grids[idx] || !g_tiles_loaded[idx]) return;

  const TileGridConfig& config = getGridConfig(grid_type);
  // Include media as on folder navigation below, using the same cache
  // application and queue processing. Previously, false skipped media tiles
  // until the normal loop after waking, causing a visible delayed update
  // that this cache refresh should complete before the display wakes.
  apply_cached_states(grid_type, config, true);
  // update_sensor_tile_value()/update_switch_tile_state()/update_weather_tile_state()
  // (called from these three queues) all update a specific tile's widgets via
  // lv_label_set_text()/lv_arc_set_value()/etc., which already mark just that
  // widget's own small area dirty -- no other code in tile_renderer.cpp calls
  // lv_obj_invalidate() directly. The blanket lv_obj_invalidate(whole grid)
  // that used to sit here forced a full 35-tile redraw+flush on every single
  // bridge value update, even when only 1-2 tiles actually changed -- visible
  // as the whole screen "blocking with all the tiles" every time a bridge
  // update landed. Let each widget's own targeted invalidate do its job.
  process_sensor_update_queue();
  process_switch_update_queue();
  process_climate_update_queue();
  process_cover_update_queue();
  process_binary_sensor_update_queue();
  process_weather_update_queue();
  process_media_update_queue();
}

void tiles_request_visible_cache_refresh() {
  g_visible_cache_refresh_requested = true;
}

void tiles_process_visible_cache_refresh(bool allow_now) {
  // A sensor update the full queue overwrote is still in the entity cache:
  // repair the visible grid from it locally, at most every 5 s.
  static uint32_t last_overflow_repair_ms = 0;
  if (!g_visible_cache_refresh_requested &&
      (last_overflow_repair_ms == 0 ||
       millis() - last_overflow_repair_ms >= 5000UL) &&
      tile_renderer_take_sensor_queue_overflow()) {
    last_overflow_repair_ms = millis();
    g_visible_cache_refresh_requested = true;
  }
  if (!g_visible_cache_refresh_requested || !allow_now) return;
  tiles_refresh_visible_from_cache();
}

// Time-sliced Bridge cache refresh.
// The entire active-grid/all-folder refresh previously ran in one loop
// pass, measured at 671-733 ms continuously in the bridge_cache [LoopGap]
// bucket and visibly slowing 30 fps animations. Now each pass processes
// one step: the active grid first, then one background folder per pass.
// lv_timer_handler() renders normally between steps.
// Folders use TileConfig's PSRAM entity cache, so flash reads (~20 ms per
// folder) occur only on the first refresh or after grid changes.
// Timing counters: work = active processing across all steps; wall =
// elapsed start-to-finish time; load = slot acquisition from cache/flash;
// lookup = index lookups; store = entity-cache upsert, including the
// 280-slot linear scan in cache_entity_payload_at suspected of the
// previously unexplained ~280 ms remainder; other = remaining work.
static bool g_bridge_cache_refresh_active = false;
static size_t g_bridge_cache_refresh_step = 0;
static uint32_t g_bridge_cache_active_snapshot_ms = 0;
static constexpr size_t kBridgeRefreshMaxFolders = 64;
static uint16_t g_bridge_cache_folder_ids[kBridgeRefreshMaxFolders];
static size_t g_bridge_cache_folder_count = 0;
static uint32_t g_bridge_cache_wall_start_ms = 0;
static uint32_t g_bridge_cache_work_ms = 0;
static uint32_t g_bridge_cache_load_ms = 0;
static uint32_t g_bridge_cache_lookup_ms = 0;
static uint32_t g_bridge_cache_store_ms = 0;

static void refresh_cache_from_grid_config(const TileGridConfig& config, uint32_t snapshot_ms) {
  for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& tile = config.tiles[i];
    if (!tileTypeUsesCachedEntityState(tile.type)) continue;
    if (!tile.sensor_entity.length()) continue;

    uint32_t t_lookup0 = millis();
    String payload = haBridgeConfig.findSensorInitialValue(tile.sensor_entity);
    uint32_t t_store0 = millis();
    g_bridge_cache_lookup_ms += t_store0 - t_lookup0;
    if (!payload.length()) continue;
    cache_entity_payload_from_bridge(tile.sensor_entity.c_str(), payload.c_str(), snapshot_ms);
    g_bridge_cache_store_ms += millis() - t_store0;
  }
}

// Like refresh_cache_from_grid_config(), using the PSRAM cache view for
// background folders: type and entity ID only, without Arduino Strings.
static void refresh_cache_from_entity_views(const FolderEntitySlotView* slots, size_t count, uint32_t snapshot_ms) {
  for (size_t i = 0; i < count; ++i) {
    const FolderEntitySlotView& slot = slots[i];
    if (!tileTypeUsesCachedEntityState(slot.type)) continue;
    if (!slot.entity[0]) continue;

    uint32_t t_lookup0 = millis();
    String payload = haBridgeConfig.findSensorInitialValue(slot.entity);
    uint32_t t_store0 = millis();
    g_bridge_cache_lookup_ms += t_store0 - t_lookup0;
    if (!payload.length()) continue;
    cache_entity_payload_from_bridge(slot.entity, payload.c_str(), snapshot_ms);
    g_bridge_cache_store_ms += millis() - t_store0;
  }
}

static void bridge_cache_refresh_begin() {
  g_bridge_cache_refresh_active = true;
  g_bridge_cache_refresh_step = 0;
  g_bridge_cache_active_snapshot_ms =
      g_bridge_cache_refresh_snapshot_ms ? g_bridge_cache_refresh_snapshot_ms : millis();
  g_bridge_cache_wall_start_ms = millis();
  g_bridge_cache_work_ms = 0;
  g_bridge_cache_load_ms = 0;
  g_bridge_cache_lookup_ms = 0;
  g_bridge_cache_store_ms = 0;

  // Snapshot folder IDs because refresh spans several loop passes, during
  // which Web operations may add/delete folders and rebuild getFolders()'s
  // vector. Iterate IDs rather than live iterators. A folder deleted in
  // the meantime is skipped by the cache access folderExists check.
  g_bridge_cache_folder_count = 0;
  const uint16_t active_id = tileConfig.getActiveFolderId();
  for (const auto& folder : tileConfig.getFolders()) {
    if (folder.id == active_id) continue;
    if (g_bridge_cache_folder_count >= kBridgeRefreshMaxFolders) break;
    g_bridge_cache_folder_ids[g_bridge_cache_folder_count++] = folder.id;
  }
}

static void bridge_cache_refresh_finish() {
  g_bridge_cache_refresh_active = false;
  // Reset snapshot time only if no newer request, carrying a fresh
  // timestamp, arrived during processing.
  if (!g_bridge_cache_refresh_requested) {
    g_bridge_cache_refresh_snapshot_ms = 0;
  }

  const uint32_t accounted = g_bridge_cache_load_ms + g_bridge_cache_lookup_ms + g_bridge_cache_store_ms;
  const uint32_t other = (g_bridge_cache_work_ms > accounted) ? (g_bridge_cache_work_ms - accounted) : 0;
  Serial.printf("[Bridge] cache refresh split: work=%ums wall=%ums steps=%u load=%ums lookup=%ums store=%ums other=%ums\n",
                (unsigned)g_bridge_cache_work_ms,
                (unsigned)(millis() - g_bridge_cache_wall_start_ms),
                (unsigned)(g_bridge_cache_folder_count + 1),
                (unsigned)g_bridge_cache_load_ms,
                (unsigned)g_bridge_cache_lookup_ms,
                (unsigned)g_bridge_cache_store_ms,
                (unsigned)other);
  tiles_request_visible_cache_refresh();
}

void tiles_request_bridge_cache_refresh() {
  g_bridge_cache_refresh_requested = true;
  g_bridge_cache_refresh_snapshot_ms = millis();
}

void tiles_process_bridge_cache_refresh(bool allow_now) {
  if (!allow_now) return;
  if (!g_bridge_cache_refresh_active) {
    if (!g_bridge_cache_refresh_requested) return;
    g_bridge_cache_refresh_requested = false;
    bridge_cache_refresh_begin();
  }

  const uint32_t t_step0 = millis();
  if (g_bridge_cache_refresh_step == 0) {
    refresh_cache_from_grid_config(tileConfig.getActiveGrid(), g_bridge_cache_active_snapshot_ms);
  } else {
    const size_t folder_idx = g_bridge_cache_refresh_step - 1;
    if (folder_idx < g_bridge_cache_folder_count) {
      const uint16_t folder_id = g_bridge_cache_folder_ids[folder_idx];
      FolderEntitySlotView slots[TILES_PER_GRID];
      uint32_t t_load0 = millis();
      const bool loaded = tileConfig.getFolderEntitiesCached(folder_id, slots, TILES_PER_GRID);
      g_bridge_cache_load_ms += millis() - t_load0;
      if (loaded) {
        refresh_cache_from_entity_views(slots, TILES_PER_GRID, g_bridge_cache_active_snapshot_ms);
      }
    }
  }
  g_bridge_cache_work_ms += millis() - t_step0;
  ++g_bridge_cache_refresh_step;

  if (g_bridge_cache_refresh_step > g_bridge_cache_folder_count) {
    bridge_cache_refresh_finish();
  }
}

static void apply_cached_state_for_index(GridType grid_type, const TileGridConfig& config, uint8_t index) {
  if (index >= TILES_PER_GRID) return;
  enqueue_cached_tile_state(grid_type, config.tiles[index], index, true);
}

// Build the unified tiles tab.
void build_tiles_tab(lv_obj_t *parent, GridType grid_type, scene_publish_cb_t scene_cb) {
  uint8_t idx = (uint8_t)grid_type;
  if (!tile_renderer_init_cold_storage()) {
    Serial.println("[Tiles/Mem] ERROR: Renderer state unavailable");
    return;
  }
  if (grid_type == GridType::TAB0) {
    // Allocate before folder grids so PSRAM use and the freed internal bytes are
    // deterministic in the cache-build measurements below.
    ensure_entity_cache_storage();
  }
  g_tiles_scene_cbs[idx] = scene_cb;

  lv_obj_set_style_bg_color(parent, lv_color_hex(ui_theme::screen()), 0);
  lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
  lv_obj_set_scroll_dir(parent, LV_DIR_VER);
  lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLL_ELASTIC);
  lv_obj_remove_flag(parent, LV_OBJ_FLAG_SCROLL_MOMENTUM);
  lv_obj_set_scrollbar_mode(parent, LV_SCROLLBAR_MODE_OFF);
  lv_obj_set_style_anim_duration(parent, 0, 0);
  lv_obj_set_style_pad_all(parent, OUTER, 0);

  g_tiles_roots[idx] = parent;
  g_tiles_grids[idx] = nullptr;
  g_tiles_loaded[idx] = false;

  if (grid_type == GridType::TAB0) {
    const uint32_t preload_heap_before = ESP.getFreeHeap();
    const uint32_t preload_psram_before = ESP.getFreePsram();
    size_t preloaded_folder_count = 0;
    if (!rebuild_folder_cache_index()) return;
    g_active_cache = allocate_folder_cache(tileConfig.getActiveFolderId());
    if (g_active_cache) {
      build_folder_cache_entry(*g_active_cache, grid_type);
      restore_active_cache(*g_active_cache);
      if (g_tiles_grids[idx]) {
        lv_obj_clear_flag(g_tiles_grids[idx], LV_OBJ_FLAG_HIDDEN);
        apply_cached_states(grid_type, g_active_cache->grid_config);
        process_sensor_update_queue();
        process_switch_update_queue();
        process_climate_update_queue();
        process_cover_update_queue();
        process_binary_sensor_update_queue();
        process_weather_update_queue();
        process_media_update_queue();
        g_active_cache->last_used_ms = millis();
        preloaded_folder_count = 1;
        // Back and the visible Folder tiles warm in the background once the
        // panel is idle (both chips). The S3 used to build the first folders
        // in configuration order here, behind a 384 KB heap gate it never
        // reached (b255 log: "preload stopped heap=127 KB").
        schedule_navigation_preload(g_active_cache->folder_id,
                                    tileConfig.getActiveGrid(),
                                    kNavigationPreloadInitialDelayMs);
      }
    }
    Serial.printf("[Tiles] TAB0 folder preload cached %u/%u folders (heap %lu -> %lu KB, psram %lu -> %lu KB)\n",
                  static_cast<unsigned>(preloaded_folder_count),
                  static_cast<unsigned>(tileConfig.getFolders().size()),
                  preload_heap_before / 1024, ESP.getFreeHeap() / 1024,
                  preload_psram_before / 1024, ESP.getFreePsram() / 1024);
    if (g_tiles_grids[idx]) {
      schedule_preview_load(grid_type);
    }
  } else {
    g_tiles_grids[idx] = create_tiles_grid(parent);
    g_tiles_loaded[idx] = (g_tiles_grids[idx] != nullptr);
    if (g_tiles_grids[idx]) {
      tiles_reload_layout(grid_type);
    }
  }
}

/* === Reload layout (unified) === */
void tiles_reload_layout(GridType grid_type) {
  const uint32_t reload_started_ms = millis();
  // The visible popup's tile, reopened from its new tile at the end.
  const uint16_t reopen_popup_tile =
      grid_type == GridType::TAB0 ? viewNavigationVisiblePopupTile() : 0;
  // A light popup is bound to a concrete grid slot. Close it before replacing
  // that slot so later entity updates cannot target a stale widget binding.
  hide_light_popup();
  uint8_t idx = (uint8_t)grid_type;
  if (grid_type == GridType::TAB0 && g_active_cache) {
    g_tiles_grids[idx] = g_active_cache->grid;
  }
  if (!g_tiles_grids[idx]) return;

  // displayManager.debugFlushNext(40);

  lv_display_t* disp = lv_obj_get_display(g_tiles_grids[idx]);
  if (disp) {
    lv_display_enable_invalidation(disp, false);
  }

  reset_sensor_widgets(grid_type);
  reset_switch_widgets(grid_type);
  reset_climate_widgets(grid_type);
  reset_cover_widgets(grid_type);
  reset_binary_sensor_widgets(grid_type);
  reset_weather_widgets(grid_type);
  reset_weather_widgets(grid_type);
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    g_tiles_objs[idx][i] = nullptr;
  }
  lv_obj_clean(g_tiles_grids[idx]);
  // The head bar layout's head (grid_layout.h), above the tiles.
  if (grid_type == GridType::TAB0) {
    home_bar::build(g_tiles_grids[idx], g_active_cache ? g_active_cache->folder_id : tileConfig.getActiveFolderId());
  }

  const TileGridConfig& config = getGridConfig(grid_type);
  bool occupied[GRID_SPACE_ROWS][GRID_SPACE_COLS] = {};
  struct TileLayout {
    float col = 0;
    float row = 0;
    float span_w = 1;
    float span_h = 1;
    bool valid = false;
  };
  TileLayout layouts[TILES_PER_GRID]{};

  for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& tile = config.tiles[i];
    if (tile.type == TILE_EMPTY) continue;
    float col = 0;
    float row = 0;
    float span_w = 1;
    float span_h = 1;
    if (!get_tile_layout(tile, col, row, span_w, span_h)) continue;
    layouts[i] = {col, row, span_w, span_h, true};
    mark_occupied(occupied, col, row, span_w, span_h);
  }

  // The empty cells of the shown grid (grid_layout.h).
  for (uint8_t r = 0; r < GRID_SHOWN_ROWS; ++r) {
    for (uint8_t c = 0; c < GRID_SHOWN_COLS; ++c) {
      if (!occupied[r][c]) {
        render_empty_tile(g_tiles_grids[idx], c, r);
      }
    }
    yield();
  }

  size_t render_count = 0;
  for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
    if (!layouts[i].valid) continue;
    Tile layout_tile = config.tiles[i];
    layout_tile.col = layouts[i].col;
    layout_tile.row = layouts[i].row;
    layout_tile.span_w = layouts[i].span_w;
    layout_tile.span_h = layouts[i].span_h;
    g_tiles_objs[idx][i] = render_tile(g_tiles_grids[idx], layouts[i].col, layouts[i].row, layout_tile, i, grid_type, g_tiles_scene_cbs[idx]);
    // Yield after every tile instead of only every GRID_COLS tiles. A full
    // reload previously blocked for more than 200 ms in the worst case
    // (LoopGap), overflowing the SDIO receive queue under Wi-Fi load.
    // Frequent short yields let the Wi-Fi task run without noticeably
    // slowing reload. Keep delay(1) less frequent to avoid unnecessary delay.
    yield();
    if ((++render_count % GRID_COLS) == 0) {
      delay(1);
    }
  }

  g_tiles_loaded[idx] = true;
  apply_cached_states(grid_type, config);
  process_sensor_update_queue();
  process_switch_update_queue();
  process_climate_update_queue();
  process_cover_update_queue();
  process_binary_sensor_update_queue();
  process_weather_update_queue();
  process_media_update_queue();
  if (disp) {
    lv_display_enable_invalidation(disp, true);
    lv_obj_invalidate(g_tiles_grids[idx]);
    lv_refr_now(disp);
  }
  if (grid_type == GridType::TAB0 && g_active_cache) {
    g_active_cache->grid = g_tiles_grids[idx];
    g_active_cache->loaded = g_tiles_loaded[idx];
    g_active_cache->grid_config = tileConfig.getActiveGrid();
    g_active_cache->grid_loaded = true;
    tile_renderer_snapshot_tab0(&g_active_cache->widgets);
    memcpy(g_active_cache->tile_objs, g_tiles_objs[idx], sizeof(g_active_cache->tile_objs));
    g_active_cache->widgets_valid = true;
    g_active_cache->dirty = false;
    g_active_cache->icon_generation = g_tiles_icon_generation;
    g_active_cache->last_used_ms = millis();
  }
  Serial.printf("[%s] Layout reloaded in %lu ms\n", getGridName(grid_type),
                static_cast<unsigned long>(millis() - reload_started_ms));
  // A popup opened from a replaced tile reads the tile's new colors and
  // options (regression: they appeared only after closing and reopening).
  viewNavigationReopenPopup(reopen_popup_tile);
  schedule_preview_load(grid_type);
  if (grid_type == GridType::TAB0 && g_active_cache) {
    schedule_navigation_preload(g_active_cache->folder_id,
                                tileConfig.getActiveGrid());
  }
}

void tiles_release_layout(GridType grid_type) {
  uint8_t idx = (uint8_t)grid_type;
  if (!g_tiles_grids[idx] || !g_tiles_loaded[idx]) return;

  if (grid_type == GridType::TAB0 && g_active_cache) {
    reset_media_widgets(grid_type);
    reset_climate_widgets(grid_type);
    reset_cover_widgets(grid_type);
    reset_binary_sensor_widgets(grid_type);
    clear_cache_entry(*g_active_cache);
    g_active_cache = nullptr;
    g_tiles_grids[idx] = nullptr;
    g_tiles_loaded[idx] = false;
    return;
  }

  reset_sensor_widgets(grid_type);
  reset_switch_widgets(grid_type);
  reset_climate_widgets(grid_type);
  reset_cover_widgets(grid_type);
  reset_binary_sensor_widgets(grid_type);
  reset_media_widgets(grid_type);
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    g_tiles_objs[idx][i] = nullptr;
  }
  lv_obj_clean(g_tiles_grids[idx]);
  g_tiles_loaded[idx] = false;

  Serial.printf("[%s] Layout released\n", getGridName(grid_type));
}

void tiles_release_all() {
  clear_navigation_preload_plan();
  // Invalidate queued TAB0 Binary Sensor work and clear its LVGL bindings
  // before the folder-cache grids that own those objects are deleted.
  reset_binary_sensor_widgets(GridType::TAB0);
  for (size_t i = 0; i < g_folder_cache_slot_count; ++i) {
    reset_cache_entry(g_folder_cache[i]);
  }
  g_active_cache = nullptr;
  g_tiles_grids[0] = nullptr;
  g_tiles_loaded[0] = false;
  tiles_release_layout(GridType::TAB0);
  tiles_release_layout(GridType::TAB1);
  tiles_release_layout(GridType::TAB2);
}

bool tiles_is_loaded(GridType grid_type) {
  uint8_t idx = (uint8_t)grid_type;
  if (idx >= 3) return false;
  return g_tiles_loaded[idx];
}

void tiles_request_reload(GridType grid_type) {
  uint8_t idx = (uint8_t)grid_type;
  if (idx >= 3) return;
  g_tiles_reload_requested[idx] = true;
  g_tiles_reload_only_if_loaded[idx] = false;
}

void tiles_request_reload_if_loaded(GridType grid_type) {
  uint8_t idx = (uint8_t)grid_type;
  if (idx >= 3) return;
  if (!g_tiles_reload_requested[idx]) {
    g_tiles_reload_only_if_loaded[idx] = true;
  }
  g_tiles_reload_requested[idx] = true;
}

void tiles_apply_screen_color() {
  const lv_color_t screen = lv_color_hex(ui_theme::screen());
  for (uint8_t i = 0; i < 3; ++i) {
    if (g_tiles_roots[i]) lv_obj_set_style_bg_color(g_tiles_roots[i], screen, 0);
    if (g_tiles_grids[i]) lv_obj_set_style_bg_color(g_tiles_grids[i], screen, 0);
  }
  if (g_active_cache && g_active_cache->grid) lv_obj_set_style_bg_color(g_active_cache->grid, screen, 0);
}

void tiles_request_reload_all() {
  for (uint8_t i = 0; i < 3; ++i) {
    if (!g_tiles_reload_requested[i]) {
      g_tiles_reload_only_if_loaded[i] = true;
    }
    g_tiles_reload_requested[i] = true;
  }
}

void tiles_request_icon_refresh() {
  ++g_tiles_icon_generation;
  if (g_tiles_icon_generation == 0) g_tiles_icon_generation = 1;
  if (!g_tiles_first_icon_generation) {
    g_tiles_first_icon_generation = g_tiles_icon_generation;
    // The pages preloaded so far are looked at again (process_navigation_preload).
    g_navigation_preload_cursor = 0;
  }
  g_tiles_icon_refresh_requested = true;
  // The screensaver's tiles are no grid of their own here.
  image_screensaver_icons_changed();
}

void tiles_request_release(GridType grid_type) {
  uint8_t idx = (uint8_t)grid_type;
  if (idx >= 3) return;
  g_tiles_release_requested[idx] = true;
}

void tiles_request_release_all() {
  for (uint8_t i = 0; i < 3; ++i) {
    g_tiles_release_requested[i] = true;
  }
}

void tiles_switch_to_folder(uint16_t folder_id) {
  g_switch_requested_us = micros();
  viewNavigationClosePopups();
  // A page turn under the open overview keeps it (user 2026-10-13), any
  // other folder closes it.
  page_preview::follow(folder_id);
  const uint8_t idx = static_cast<uint8_t>(GridType::TAB0);
  if (!g_tiles_roots[idx] || !tileConfig.folderExists(folder_id)) {
    uiManager.finishFolderSwitch(folder_id, false);
    return;
  }

  // Do not block an LVGL event callback while switching.
  stop_preview_timer();
  g_pending_folder_id = folder_id;
  g_folder_switch_pending = true;
  // The new page is drawn right after this pass of LVGL. What that would still
  // draw of the old one, such as the tile the finger came down on, is never
  // seen and held every such page turn up by 20 to 43 ms (Guition S3 b22, b26).
  if (tiles_folder_ready(folder_id)) {
    lv_display_t* display = displayManager.getDisplay();
    if (lv_timer_t* refresh = display ? lv_display_get_refr_timer(display) : nullptr) lv_timer_reset(refresh);
  }
}

void tiles_cancel_folder_switch(uint16_t folder_id) {
  if (!g_folder_switch_pending || g_pending_folder_id != folder_id) return;
  g_folder_switch_pending = false;
  g_pending_folder_id = kInvalidFolderId;
}

void tiles_invalidate_folder(uint16_t folder_id) {
  // Called from the web-server task. Do NOT touch g_folder_cache or LVGL here:
  // iterating the cache and deleting LVGL objects would race the render loop
  // (and previously crashed). Just flag it; the loop drops the stale caches in
  // process_folder_cache_invalidation(). Coarse (all non-active caches) is fine
  // -- they simply reload from NVS the next time they are opened.
  (void)folder_id;
  g_folder_cache_invalidate_requested = true;
}

void tiles_invalidate_folder_only(uint16_t folder_id) {
  for (size_t i = 0; i < g_folder_only_invalidation_count; ++i) {
    if (g_folder_only_invalidations[i] == folder_id) return;
  }
  if (g_folder_only_invalidation_count >= kMaxFolderOnlyInvalidations) {
    g_folder_cache_invalidate_requested = true;
    return;
  }
  g_folder_only_invalidations[g_folder_only_invalidation_count++] = folder_id;
}

static void rebuild_tile_at_index(GridType grid_type, uint8_t index);

// A Web Admin edit changes a few tiles: unchanged tiles stay, moved tiles take
// their new cells, and only changed, new or removed tiles are built or deleted
// (rebuild_tile_at_index), instead of the whole grid being rebuilt
// (tiles_reload_layout, about 340 ms on the V2; user 2026-10-02: moving,
// resizing and recoloring must all be fast). False, with nothing changed,
// when the grid holds anything unexpected; the caller then rebuilds as before.
static bool update_active_layout() {
  const uint8_t idx = static_cast<uint8_t>(GridType::TAB0);
  lv_obj_t* grid = g_tiles_grids[idx];
  if (!grid || !g_active_cache || !g_active_cache->grid_loaded) return false;
  const TileGridConfig& shown = g_active_cache->grid_config;
  const TileGridConfig& next = tileConfig.getActiveGrid();

  float col = 0;
  float row = 0;
  float span_w = 1;
  float span_h = 1;
  bool rebuilds = false;
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& after = next.tiles[i];
    // A tile the head bar layout does not show (grid_layout.h) is fine here;
    // otherwise no layout means invalid data and a full rebuild.
    if (after.type != TILE_EMPTY && !get_tile_layout(after, col, row, span_w, span_h) &&
        !grid_layout::head_bar()) {
      return false;
    }
    if (shown.tiles[i].type == TILE_EMPTY && after.type == TILE_EMPTY) continue;
    if (!tileContentEquals(shown.tiles[i], after) || !g_tiles_objs[idx][i]) rebuilds = true;
  }
  // Only tiles and the empty cell placeholders (render_empty_tile) live in
  // the grid; anything else rebuilds.
  lv_obj_t* placeholders[GRID_SPACE_ROWS * GRID_SPACE_COLS] = {};
  size_t placeholder_count = 0;
  const uint32_t child_count = lv_obj_get_child_count(grid);
  for (uint32_t c = 0; c < child_count; ++c) {
    lv_obj_t* child = lv_obj_get_child(grid, static_cast<int32_t>(c));
    if (home_bar::is_bar(child)) continue;
    bool is_tile = false;
    for (size_t i = 0; i < TILES_PER_GRID && !is_tile; ++i) is_tile = g_tiles_objs[idx][i] == child;
    if (is_tile) continue;
    if (lv_obj_get_child_count(child) != 0 || placeholder_count >= GRID_SPACE_ROWS * GRID_SPACE_COLS) return false;
    placeholders[placeholder_count++] = child;
  }

  const uint32_t started_ms = millis();
  // Only the tiles that move, change or go are drawn again, at their old and
  // new places: redrawing the whole grid took about 140 ms on the V2 even when
  // nothing changed (user 2026-10-02). Their old places are marked before
  // anything changes, as a rebuilt tile's renderer may update the layout;
  // LVGL keeps those marks until the next frame.
  bool redraw[TILES_PER_GRID] = {};
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& before = shown.tiles[i];
    const Tile& after = next.tiles[i];
    if (before.type == TILE_EMPTY && after.type == TILE_EMPTY) continue;
    lv_obj_t* obj = g_tiles_objs[idx][i];
    const bool same = after.type != TILE_EMPTY && obj && tileContentEquals(before, after);
    if (same && before.col == after.col && before.row == after.row) continue;
    redraw[i] = true;
    if (obj) lv_obj_invalidate(obj);
  }
  // A popup reopened from a rebuilt tile (rebuild_tile_at_index) is drawn whole.
  const bool popup_open = viewNavigationVisiblePopupTile() != 0;
  // A light popup is bound to a grid slot (tiles_reload_layout).
  if (rebuilds) hide_light_popup();
  lv_display_t* disp = lv_obj_get_display(grid);
  if (disp) lv_display_enable_invalidation(disp, false);
  for (size_t p = 0; p < placeholder_count; ++p) lv_obj_delete(placeholders[p]);
  bool occupied[GRID_SPACE_ROWS][GRID_SPACE_COLS] = {};
  unsigned moved = 0;
  unsigned rebuilt = 0;
  // The rebuilt slots, for the log: an unchanged tile must never be among them.
  char rebuilt_slots[48] = "";
  auto note_rebuilt = [&](size_t slot) {
    ++rebuilt;
    const size_t used = strlen(rebuilt_slots);
    if (used + 6 < sizeof(rebuilt_slots)) {
      snprintf(rebuilt_slots + used, sizeof(rebuilt_slots) - used, used ? ",%u" : " (slots %u",
               static_cast<unsigned>(slot));
    }
  };
  bool folders_changed = false;
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& before = shown.tiles[i];
    const Tile& after = next.tiles[i];
    if (before.type == TILE_EMPTY && after.type == TILE_EMPTY) continue;
    if (before.type == TILE_FOLDER || after.type == TILE_FOLDER) {
      folders_changed = folders_changed || !tileContentEquals(before, after);
    }
    if (after.type == TILE_EMPTY) {
      // Removed: its widgets go with it, as in rebuild_tile_at_index.
      if (g_tiles_objs[idx][i]) lv_obj_delete(g_tiles_objs[idx][i]);
      g_tiles_objs[idx][i] = nullptr;
      reset_sensor_widget(GridType::TAB0, static_cast<uint8_t>(i));
      reset_switch_widget(GridType::TAB0, static_cast<uint8_t>(i));
      reset_climate_widget(GridType::TAB0, static_cast<uint8_t>(i));
      reset_cover_widget(GridType::TAB0, static_cast<uint8_t>(i));
      reset_binary_sensor_widget(GridType::TAB0, static_cast<uint8_t>(i));
      reset_weather_widget(GridType::TAB0, static_cast<uint8_t>(i));
      note_rebuilt(i);
      continue;
    }
    if (!get_tile_layout(after, col, row, span_w, span_h)) {
      // Not shown with the head bar (outside the grid, Settings, Back): a
      // tile shown before goes like a removed one.
      if (g_tiles_objs[idx][i]) {
        lv_obj_delete(g_tiles_objs[idx][i]);
        g_tiles_objs[idx][i] = nullptr;
        reset_sensor_widget(GridType::TAB0, static_cast<uint8_t>(i));
        reset_switch_widget(GridType::TAB0, static_cast<uint8_t>(i));
        reset_climate_widget(GridType::TAB0, static_cast<uint8_t>(i));
        reset_cover_widget(GridType::TAB0, static_cast<uint8_t>(i));
        reset_binary_sensor_widget(GridType::TAB0, static_cast<uint8_t>(i));
        reset_weather_widget(GridType::TAB0, static_cast<uint8_t>(i));
        note_rebuilt(i);
      }
      continue;
    }
    mark_occupied(occupied, col, row, span_w, span_h);
    if (!tileContentEquals(before, after) || !g_tiles_objs[idx][i]) {
      rebuild_tile_at_index(GridType::TAB0, static_cast<uint8_t>(i));
      note_rebuilt(i);
      continue;
    }
    if (before.col == after.col && before.row == after.row) continue;
    Tile layout_tile = after;
    layout_tile.col = col;
    layout_tile.row = row;
    layout_tile.span_w = span_w;
    layout_tile.span_h = span_h;
    // Whole cells follow the grid layout, half steps sit at a fixed position
    // (place_tile_card, as render_tile placed them).
    lv_obj_remove_flag(g_tiles_objs[idx][i], LV_OBJ_FLAG_IGNORE_LAYOUT);
    place_tile_card(g_tiles_objs[idx][i], static_cast<int>(col), static_cast<int>(row), layout_tile);
    ++moved;
  }
  for (uint8_t r = 0; r < GRID_SHOWN_ROWS; ++r) {
    for (uint8_t c = 0; c < GRID_SHOWN_COLS; ++c) {
      if (occupied[r][c]) continue;
      // Behind the tiles, as tiles_reload_layout creates them first.
      lv_obj_move_to_index(render_empty_tile(grid, c, r), 0);
    }
  }
  if (rebuilt_slots[0]) strncat(rebuilt_slots, ")", sizeof(rebuilt_slots) - strlen(rebuilt_slots) - 1);
  if (rebuilt) {
    // Rebuilt tiles take their cached values before the frame, as after
    // tiles_reload_layout; otherwise they showed empty for a moment (user
    // 2026-10-02: the Weather tile blinked).
    process_sensor_update_queue();
    process_switch_update_queue();
    process_climate_update_queue();
    process_cover_update_queue();
    process_binary_sensor_update_queue();
    process_weather_update_queue();
    process_media_update_queue();
  }
  if (disp) {
    lv_obj_update_layout(grid);
    lv_display_enable_invalidation(disp, true);
    bool changed = false;
    for (size_t i = 0; i < TILES_PER_GRID; ++i) {
      if (!redraw[i]) continue;
      changed = true;
      if (g_tiles_objs[idx][i]) lv_obj_invalidate(g_tiles_objs[idx][i]);
    }
    if (popup_open && rebuilt) {
      lv_obj_invalidate(lv_screen_active());
      lv_obj_invalidate(lv_layer_top());
    }
    if (changed) lv_refr_now(disp);
  }
  g_active_cache->grid_config = next;
  memcpy(g_active_cache->tile_objs, g_tiles_objs[idx], sizeof(g_active_cache->tile_objs));
  tile_renderer_snapshot_tab0(&g_active_cache->widgets);
  g_active_cache->last_used_ms = millis();
  Serial.printf("[%s] Layout updated: %u moved, %u rebuilt%s in %lu ms\n", getGridName(GridType::TAB0),
                moved, rebuilt, rebuilt_slots, static_cast<unsigned long>(millis() - started_ms));
  if (rebuilt) schedule_preview_load(GridType::TAB0);
  // New or changed Folder tiles warm their targets, as after a rebuild.
  if (folders_changed) schedule_navigation_preload(g_active_cache->folder_id, next);
  return true;
}

bool tiles_show_active_layout_now() {
  const uint8_t idx = static_cast<uint8_t>(GridType::TAB0);
  if (!g_active_cache || !g_active_cache->grid || !g_tiles_loaded[idx] ||
      g_active_cache->folder_id != tileConfig.getActiveFolderId()) {
    return false;
  }
  if (!update_active_layout()) tiles_reload_layout(GridType::TAB0);
  g_tiles_reload_requested[idx] = false;
  return true;
}

lv_obj_t* tiles_visible_grid() { return g_tiles_grids[static_cast<uint8_t>(GridType::TAB0)]; }

void tiles_rebuild_heads(bool draw_now) {
  page_preview::close();
  const uint8_t idx = static_cast<uint8_t>(GridType::TAB0);
  bool active_done = false;
  for (size_t i = 0; i < g_folder_cache_slot_count; ++i) {
    FolderCacheEntry& entry = g_folder_cache[i];
    if (!entry.grid) continue;
    home_bar::rebuild(entry.grid, entry.folder_id);
    active_done = active_done || entry.grid == g_tiles_grids[idx];
  }
  if (g_tiles_grids[idx] && !active_done) home_bar::rebuild(g_tiles_grids[idx], tileConfig.getActiveFolderId());
  lv_display_t* disp = g_tiles_grids[idx] ? lv_obj_get_display(g_tiles_grids[idx]) : nullptr;
  if (draw_now && disp) lv_refr_now(disp);
}

// Loop-only: actually drop the cached folder grids so they rebuild from NVS.
static void process_folder_cache_invalidation() {
  if (!g_folder_cache_invalidate_requested) {
    // Only the hidden caches of the changed folders; the visible one was
    // refreshed by the caller.
    for (size_t n = 0; n < g_folder_only_invalidation_count; ++n) {
      for (size_t i = 0; i < g_folder_cache_slot_count; ++i) {
        FolderCacheEntry& entry = g_folder_cache[i];
        if (&entry == g_active_cache ||
            entry.folder_id != g_folder_only_invalidations[n]) {
          continue;
        }
        reset_cache_entry(entry);
      }
      // Its picture shows the grid before the change.
      forget_page_picture(g_folder_only_invalidations[n]);
      rewind_navigation_preload(g_folder_only_invalidations[n]);
    }
    g_folder_only_invalidation_count = 0;
    return;
  }
  g_folder_cache_invalidate_requested = false;
  g_folder_only_invalidation_count = 0;
  clear_navigation_preload_plan();
  for (size_t i = 0; i < g_folder_cache_slot_count; ++i) {
    FolderCacheEntry& entry = g_folder_cache[i];
    entry.dirty = true;
    entry.grid_loaded = false;
    if (&entry != g_active_cache) {
      reset_cache_entry(entry);
    }
  }
  forget_page_pictures();
}

// While the panel rests (no touch for 3 s, no Web Admin, nothing to build),
// one page without a picture gets it from its stored grid, at most one a
// second: the overview then opens at once from the start on.
static void prefill_page_picture() {
  static uint32_t last_ms = 0;
  if (!grid_layout::head_bar() || g_folder_switch_pending || page_preview::is_open()) return;
  if (lv_display_get_inactive_time(nullptr) < 3000 || millis() - last_ms < 1000) return;
  // The navigation preload goes first: a page it is about to build is read
  // live, so a picture from storage for it would be work done twice (b839:
  // 297 + 327 + 492 ms right after the start).
  if (g_navigation_preload_cursor < g_navigation_preload_target_count || !g_navigation_further_closed) return;
  uint16_t pages[tile_layouts::kMaxPages];
  const size_t count = tile_layouts::pages(pages);
  for (size_t i = 0; i <= count; ++i) {
    const uint16_t folder_id = i == 0 ? TileConfig::rootFolderId() : pages[i - 1];
    // A built grid is read live (and leaves its picture when let go).
    const FolderCacheEntry* built = find_folder_cache(folder_id);
    if (find_page_picture(folder_id) || (built && built->grid) ||
        (g_active_cache && g_active_cache->folder_id == folder_id)) {
      continue;
    }
    last_ms = millis();
    std::unique_ptr<TileGridConfig> stored(new (std::nothrow) TileGridConfig{});
    const uint32_t started = millis();
    if (!stored || !tileConfig.loadFolderGrid(folder_id, *stored)) return;
    keep_page_picture(folder_id, *stored, nullptr);
    Serial.printf("[Pages] Picture of folder %u from storage in %lu ms\n", static_cast<unsigned>(folder_id),
                  static_cast<unsigned long>(millis() - started));
    return;
  }
}

void tiles_process_reload_requests() {
  ui_surface_style::process_pending_updates();
  bool did_reload = false;

  process_folder_cache_invalidation();

  if (g_folder_switch_pending) {
    const uint16_t folder_id = g_pending_folder_id;
    const uint8_t idx = static_cast<uint8_t>(GridType::TAB0);

    if (!g_tiles_roots[idx] || !tileConfig.folderExists(folder_id)) {
      g_folder_switch_pending = false;
      g_pending_folder_id = kInvalidFolderId;
      uiManager.finishFolderSwitch(folder_id, false);
      return;
    }

    if (g_active_cache && g_active_cache->folder_id == folder_id &&
        g_active_cache->grid) {
      g_folder_switch_pending = false;
      g_pending_folder_id = kInvalidFolderId;
      uiManager.finishFolderSwitch(folder_id, true);
      return;
    }

    if (g_tiles_roots[idx]) {
      FolderCacheEntry* target = find_folder_cache(folder_id);
      if (!target) {
        target = allocate_folder_cache(folder_id);
      }
      if (!target) {
        if (g_folder_cache_slot_count == 1 && g_active_cache &&
            g_active_cache->grid) {
          // Last-resort mode for a device where only one internal slot could
          // be allocated: reuse the visible grid in place. There is no hidden
          // victim to evict because the sole slot is necessarily active.
          g_folder_switch_pending = false;
          g_pending_folder_id = kInvalidFolderId;
          if (!tileConfig.setActiveFolder(folder_id)) {
            uiManager.finishFolderSwitch(folder_id, false);
            return;
          }
          g_active_cache->folder_id = folder_id;
          g_active_cache->grid_config = tileConfig.getActiveGrid();
          g_active_cache->grid_loaded = true;
          g_active_cache->dirty = false;
          tiles_reload_layout(GridType::TAB0);
          log_folder_switch_memory("folder-switch-single-slot", folder_id);
          uiManager.finishFolderSwitch(folder_id, true);
          return;
        }
        if (evict_folder_cache_before_build(folder_id)) {
          // Keep the request pending and build on the next loop iteration. This
          // avoids combining a full LVGL delete and a full grid render in one
          // long input-service gap.
          return;
        }
        g_folder_switch_pending = false;
        g_pending_folder_id = kInvalidFolderId;
        Serial.printf("[Tiles] ERROR: No cache slot for folder=%u\n",
                      static_cast<unsigned>(folder_id));
        uiManager.finishFolderSwitch(folder_id, false);
        return;
      }

      FolderCacheEntry* previous = g_active_cache;
      const bool can_reuse = target->grid && target->loaded && target->widgets_valid &&
                             target->grid_loaded && !target->dirty;

      if (!can_reuse && !target->grid &&
          folder_cache_requires_eviction_before_build() &&
          evict_folder_cache_before_build(folder_id)) {
        // Delete and render stay in separate loop iterations.
        return;
      }

      g_folder_switch_pending = false;
      g_pending_folder_id = kInvalidFolderId;
      switch_steps_begin();
      snapshot_active_cache();
      switch_step("snapshot");

      if (can_reuse) {
        if (!tileConfig.setActiveFolderCached(folder_id, target->grid_config)) {
          if (target != previous) reset_cache_entry(*target);
          if (previous && previous->grid) {
            restore_active_cache(*previous);
            lv_obj_clear_flag(previous->grid, LV_OBJ_FLAG_HIDDEN);
          }
          uiManager.finishFolderSwitch(folder_id, false);
          return;
        }
        restore_active_cache(*target);
        switch_step("restored");
        // Hidden folder grids may have been built before Home Assistant sent
        // its icon metadata. Refresh a stale cache while it is still hidden so
        // automatically resolved light/switch icons are present on first draw.
        refresh_active_folder_icons_if_stale(*target);
        switch_step("icons");
        apply_cached_states(GridType::TAB0, target->grid_config);
        switch_step("states");
        process_sensor_update_queue();
        switch_step("sensor");
        process_switch_update_queue();
        switch_step("switch");
        process_climate_update_queue();
        process_cover_update_queue();
        process_binary_sensor_update_queue();
        switch_step("other");
        process_weather_update_queue();
        switch_step("weather");
        process_media_update_queue();
        switch_step("media");
        if (previous && previous != target && previous->grid) {
          lv_obj_add_flag(previous->grid, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_clear_flag(target->grid, LV_OBJ_FLAG_HIDDEN);
        power_flow_shown(target->grid);
        switch_step("show");
        home_bar::shown(target->grid, folder_id, previous ? previous->folder_id : kInvalidFolderId);
        switch_step("bar");
        // The regular path is followed by the normal LVGL refresh. The
        // post-input fast path refreshes once after this function returns, so
        // never nest a full-screen refresh inside the cache transaction.
        lv_obj_invalidate(target->grid);
        // Since the page was left (snapshot_active_cache) or prepared.
        const uint32_t hidden_ms = target == previous ? 0 : graphs_waited_ms(*target, millis());
        target->last_used_ms = millis();
        // Graph tiles whose day came while this page was hidden take it
        // before the page's first frame; one that has none asks again.
        tile_graph_show_kept_days(hidden_ms);
        tile_graph_request_soon();
        schedule_preview_load(GridType::TAB0);
        schedule_navigation_preload(folder_id, tileConfig.getActiveGrid());
        switch_step("schedule");
        log_folder_switch_memory("folder-switch-cached", folder_id);
        switch_step("log");
        uiManager.finishFolderSwitch(folder_id, true);
        switch_step("finish");
        switch_steps_log(folder_id);
        return;
      }

      build_folder_cache_entry(*target, GridType::TAB0);
      if (!target->grid || !target->loaded || !target->widgets_valid) {
        if (previous && previous->grid) {
          restore_active_cache(*previous);
          lv_obj_clear_flag(previous->grid, LV_OBJ_FLAG_HIDDEN);
        }
        uiManager.finishFolderSwitch(folder_id, false);
        return;
      }
      if (!tileConfig.setActiveFolderCached(folder_id, target->grid_config)) {
        if (target != previous) reset_cache_entry(*target);
        if (previous && previous->grid) {
          restore_active_cache(*previous);
          lv_obj_clear_flag(previous->grid, LV_OBJ_FLAG_HIDDEN);
        }
        uiManager.finishFolderSwitch(folder_id, false);
        return;
      }

      restore_active_cache(*target);
      if (target->grid) {
        refresh_active_folder_icons_if_stale(*target);
        apply_cached_states(GridType::TAB0, target->grid_config);
        process_sensor_update_queue();
        process_switch_update_queue();
        process_climate_update_queue();
        process_cover_update_queue();
        process_binary_sensor_update_queue();
        process_weather_update_queue();
        process_media_update_queue();
        if (previous && previous != target && previous->grid) {
          lv_obj_add_flag(previous->grid, LV_OBJ_FLAG_HIDDEN);
        }
        lv_obj_clear_flag(target->grid, LV_OBJ_FLAG_HIDDEN);
        power_flow_shown(target->grid);
        home_bar::shown(target->grid, folder_id, previous ? previous->folder_id : kInvalidFolderId);
        lv_obj_invalidate(target->grid);
        target->last_used_ms = millis();
        schedule_preview_load(GridType::TAB0);
        schedule_navigation_preload(folder_id, tileConfig.getActiveGrid());
        log_folder_switch_memory("folder-switch-built", folder_id);
        uiManager.finishFolderSwitch(folder_id, true);
      } else if (previous && previous->grid) {
        restore_active_cache(*previous);
        lv_obj_clear_flag(previous->grid, LV_OBJ_FLAG_HIDDEN);
        uiManager.finishFolderSwitch(folder_id, false);
      }
    }
    return;
  }

  for (uint8_t i = 0; i < 3; ++i) {
    if (!g_tiles_release_requested[i]) continue;
    g_tiles_release_requested[i] = false;
    GridType grid_type = static_cast<GridType>(i);
    if (g_tiles_grids[i] && g_tiles_loaded[i]) {
      tiles_release_layout(grid_type);
    }
    return;  // Release at most one grid per loop pass.
  }

  if (webAdminRecentlyActive(1000)) {
    return;
  }

  for (uint8_t i = 0; i < 3; ++i) {
    if (!g_tiles_reload_requested[i]) continue;
    GridType grid_type = static_cast<GridType>(i);
    bool only_if_loaded = g_tiles_reload_only_if_loaded[i];
    if (only_if_loaded && !g_tiles_loaded[i]) {
      g_tiles_reload_requested[i] = false;
      g_tiles_reload_only_if_loaded[i] = true;
      continue;
    }
    g_tiles_reload_requested[i] = false;
    g_tiles_reload_only_if_loaded[i] = true;
    if (g_tiles_grids[i]) {
      tiles_reload_layout(grid_type);
    }
    did_reload = true;
    break;  // Reload at most one grid per loop pass.
  }

  if (g_tiles_icon_refresh_requested && !did_reload) {
    g_tiles_icon_refresh_requested = false;
    for (uint8_t i = 0; i < 3; ++i) {
      GridType grid_type = static_cast<GridType>(i);
      if (!g_tiles_grids[i] || !g_tiles_loaded[i]) continue;
      if (grid_type == GridType::TAB0 && g_active_cache &&
          g_active_cache->icon_generation == g_tiles_icon_generation) {
        continue;
      }
      const uint32_t started_ms = millis();
      tiles_refresh_icons_for_grid(grid_type);
      if (grid_type == GridType::TAB0 && g_active_cache) {
        g_active_cache->icon_generation = g_tiles_icon_generation;
        Serial.printf("[Tiles] folder-icons refreshed after the frame folder=%u generation=%lu in %lu ms\n",
                      static_cast<unsigned>(g_active_cache->folder_id),
                      static_cast<unsigned long>(g_tiles_icon_generation),
                      static_cast<unsigned long>(millis() - started_ms));
      }
    }
  }

#if !defined(CONFIG_IDF_TARGET_ESP32P4)
  release_folder_cache_under_pressure();
#endif
  // Sidecar files are read ahead one per pass while nobody touches the panel;
  // the hidden builds below then find them cached.
  if (!did_reload && !g_folder_switch_pending && lv_display_get_inactive_time(nullptr) >= 1000 &&
      tileConfig.warmSidecarTextStep()) {
    return;
  }
  if (!did_reload) process_navigation_preload();
  if (!did_reload) prepare_the_rest_while_resting();
  if (!did_reload) prefill_page_picture();
}

size_t tiles_page_schematic(uint16_t folder_id, PageTileRect* out, size_t max) {
  const TileGridConfig* config = nullptr;
  lv_obj_t* const* objs = nullptr;
  std::unique_ptr<TileGridConfig> stored;
  FolderCacheEntry* entry = find_folder_cache(folder_id);
  if (g_active_cache && g_active_cache->folder_id == folder_id && g_active_cache->grid) {
    config = &tileConfig.getActiveGrid();
    objs = g_tiles_objs[static_cast<uint8_t>(GridType::TAB0)];
  } else if (entry && entry->grid && entry->grid_loaded && entry->widgets_valid && !entry->dirty) {
    config = &entry->grid_config;
    objs = entry->tile_objs;
  } else if (const PagePicture* picture = find_page_picture(folder_id)) {
    // Not built: its kept picture, no read from storage.
    const size_t count = std::min<size_t>(picture->count, max);
    memcpy(out, picture->rects, count * sizeof(PageTileRect));
    return count;
  } else {
    stored.reset(new (std::nothrow) TileGridConfig{});
    if (!stored || !tileConfig.loadFolderGrid(folder_id, *stored)) return 0;
    config = stored.get();
  }
  keep_page_picture(folder_id, *config, objs);
  return page_schematic_from(*config, objs, out, max);
}

void tiles_process_pending_folder_switch() {
  page_slide::service();
  if (!g_folder_switch_pending) {
    // The switch ran in the loop's own reload pass: a tab that waited for it.
    uiManager.showTilesAfterFolderSwitch();
    return;
  }

  // Touch callbacks run inside lv_timer_handler(). Commit only after that
  // handler has returned, before unrelated Web/MQTT work can delay navigation.
  tiles_process_reload_requests();
  if (g_folder_switch_pending) return;
  // Asked for from another tab (Settings): the tiles' tab comes with its
  // new page, never with the one it was left on.
  uiManager.showTilesAfterFolderSwitch();

  // The cache transaction invalidates the new grid and the PIN completion
  // invalidates its overlay. Flush both together so the old folder is never
  // exposed between a correct PIN and the requested folder.
  if (lv_display_t* display = displayManager.getDisplay()) {
    yield();
    page_slide::before_draw();
    lv_refr_now(display);
    page_slide::drawn();
    yield();
  }
}

static void tiles_refresh_all_image_previews(GridType grid_type, bool only_missing) {
  uint8_t idx = static_cast<uint8_t>(grid_type);
  if (!g_tiles_grids[idx]) return;
  if (!g_tiles_loaded[idx]) return;
  if (idx < 3) {
    uint32_t now = millis();
    if (g_preview_block_until_ms[idx] != 0 &&
        (int32_t)(now - g_preview_block_until_ms[idx]) < 0) {
      return;
    }
  }

  g_preview_next_index = 0;
  while (!process_preview_step(grid_type, only_missing, TILES_PER_GRID)) {
    // continue until all previews in this grid are processed
  }
}

static bool apply_preview_for_tile(GridType, uint8_t, bool, bool) {
  return false;
}

static bool process_preview_step(GridType grid_type, bool only_missing, uint8_t max_loads) {
  if (max_loads < 1) max_loads = 1;
  uint8_t loaded = 0;
  while (g_preview_next_index < TILES_PER_GRID) {
    if (apply_preview_for_tile(grid_type, g_preview_next_index, only_missing, false)) {
      ++loaded;
      ++g_preview_next_index;
      if (loaded >= max_loads) {
        return false;
      }
      continue;
    }
    ++g_preview_next_index;
  }
  return true;
}

void tiles_refresh_image_previews_for_key(GridType, const String&) {
}

static void hide_preview_images(GridType grid_type) {
  uint8_t idx = static_cast<uint8_t>(grid_type);
  if (!g_tiles_grids[idx]) return;
  if (!g_tiles_loaded[idx]) return;

  for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
    lv_obj_t* btn = g_tiles_objs[idx][i];
    if (!btn) continue;
    lv_obj_t* img = find_preview_image_child(btn);
    if (!img) continue;
    lv_obj_add_flag(img, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(img, LV_OBJ_FLAG_USER_2);
  }
}

static void rebuild_tile_at_index(GridType grid_type, uint8_t index) {
  uint8_t idx = static_cast<uint8_t>(grid_type);
  if (!g_tiles_grids[idx] || !g_tiles_loaded[idx]) return;
  if (index >= TILES_PER_GRID) return;

  const TileGridConfig& config = getGridConfig(grid_type);
  const Tile& tile = config.tiles[index];
  if (tile.type == TILE_EMPTY) return;

  float col = 0;
  float row = 0;
  float span_w = 1;
  float span_h = 1;
  if (!get_tile_layout(tile, col, row, span_w, span_h)) return;

  // A popup opened from this tile reopens from the new tile (tiles_reload_layout).
  const uint16_t visible_popup_tile = grid_type == GridType::TAB0 ? viewNavigationVisiblePopupTile() : 0;
  const uint16_t reopen_popup_tile = visible_popup_tile == tile.view_id ? visible_popup_tile : 0;
  if (g_tiles_objs[idx][index]) {
    lv_obj_del(g_tiles_objs[idx][index]);
    g_tiles_objs[idx][index] = nullptr;
  }
  reset_sensor_widget(grid_type, index);
  reset_switch_widget(grid_type, index);
  reset_climate_widget(grid_type, index);
  reset_cover_widget(grid_type, index);
  reset_binary_sensor_widget(grid_type, index);
  reset_weather_widget(grid_type, index);

  Tile layout_tile = tile;
  layout_tile.col = col;
  layout_tile.row = row;
  layout_tile.span_w = span_w;
  layout_tile.span_h = span_h;
  g_tiles_objs[idx][index] = render_tile(g_tiles_grids[idx], col, row, layout_tile, index, grid_type, g_tiles_scene_cbs[idx]);

  apply_cached_state_for_index(grid_type, config, index);
  viewNavigationReopenPopup(reopen_popup_tile);
}

static void tiles_refresh_icons_for_grid(GridType grid_type) {
  uint8_t idx = static_cast<uint8_t>(grid_type);
  if (!g_tiles_grids[idx] || !g_tiles_loaded[idx]) return;

  const TileGridConfig& config = getGridConfig(grid_type);
  for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& tile = config.tiles[i];
    if (!tileTypeRefreshesEntityIcon(tile.type)) continue;
    lv_obj_t* tile_obj = g_tiles_objs[idx][i];
    if (!tile_obj) continue;

    String icon_name = tile.icon_name;
    bool icon_disabled = isMdiIconDisabled(icon_name);
    icon_name = normalizeMdiIconName(icon_name);
    // Climate tiles with an empty icon field use Home Assistant's entity icon
    // as their base and only override it for an active HVAC action. Recompute
    // that visual here as well so a live bridge icon refresh can never hide
    // the Climate label or replace an active flame/snowflake with stale meta.
    if (tile.type == TILE_CLIMATE && !icon_disabled && !icon_name.length()) {
      const String base_icon = climate_tile_base_icon(tile);
      ClimateState* states = tile_renderer_get_climate_states(grid_type);
      icon_name =
          states && states[i].valid
              ? climate_visual_icon(states[i], base_icon)
              : base_icon;
    }
    if (!icon_disabled && !icon_name.length()) {
      if (tile.type == TILE_COVER) {
        CoverState* states = tile_renderer_get_cover_states(grid_type);
        CoverTileWidgets* widgets =
            tile_renderer_get_cover_widgets(grid_type);
        bool dynamic_icon = false;
        icon_name = cover_resolve_icon(
            tile, states ? states[i] : CoverState{}, &dynamic_icon);
        if (widgets) widgets[i].dynamic_icon = dynamic_icon;
      } else if (tile.type == TILE_BINARY_SENSOR) {
        BinarySensorState* states =
            tile_renderer_get_binary_sensor_states(grid_type);
        BinarySensorTileWidgets* widgets =
            tile_renderer_get_binary_sensor_widgets(grid_type);
        bool dynamic_icon = false;
        icon_name = binary_sensor_resolve_icon(
            tile, states ? states[i] : BinarySensorState{}, &dynamic_icon);
        if (widgets) widgets[i].dynamic_icon = dynamic_icon;
      } else if (tile.type == TILE_SCENE) {
        if (sceneTarget(tile).length()) {
          String scene_entity = haBridgeConfig.findSceneEntity(sceneTarget(tile));
          if (scene_entity.length()) {
            icon_name = normalizeMdiIconName(haBridgeConfig.findEntityIcon(scene_entity));
          }
        }
      } else if (tile.type == TILE_ENERGY) {
        icon_name = normalizeMdiIconName(energy_source_icon(tile.sensor_entity));
      } else if (tile.sensor_entity.length()) {
        icon_name = normalizeMdiIconName(haBridgeConfig.findEntityIcon(tile.sensor_entity));
      }
    }

    if (tile.type == TILE_COVER) {
      refresh_cover_popup_for_tile(grid_type, i);
    }
    // A media tile keeps its player's state form (media/state_icon.h); a
    // paused player sends no report that would bring it back.
    if (tile.type == TILE_MEDIA && !icon_disabled && icon_name.length()) {
      MediaTileWidgets* widgets = tile_renderer_get_media_widgets(grid_type);
      if (widgets) icon_name = media_state_icon::name(icon_name, static_cast<media_state_icon::Form>(widgets[i].icon_form));
    }

    String iconChar;
    if (icon_name.length() > 0 && FONT_MDI_ICONS != nullptr) {
      iconChar = getMdiChar(icon_name);
    }

    lv_obj_t* icon_lbl = find_mdi_label_child(tile_obj);
    if (!icon_lbl) {
      if (!icon_disabled && iconChar.length()) {
        rebuild_tile_at_index(grid_type, i);
      }
      continue;
    }

    // A tile icon may sit on a disc: hide and show both together.
    if (icon_disabled || !icon_name.length()) {
      tile_icon_disc::set_icon_hidden(icon_lbl, true);
      continue;
    }

    if (!iconChar.length()) {
      tile_icon_disc::set_icon_hidden(icon_lbl, true);
      continue;
    }

    // A rule's own icon stays until its rule ends (tile_rule_icon.h).
    tile_rule_icon::set_glyph(icon_lbl, iconChar.c_str());
    tile_icon_disc::set_icon_hidden(icon_lbl, false);
    lv_obj_invalidate(icon_lbl);
  }
}

/* === Update single tile (unified) === */
void tiles_update_tile(GridType grid_type, uint8_t index) {
  uint8_t idx = (uint8_t)grid_type;
  if (!g_tiles_grids[idx]) return;
  if (!g_tiles_loaded[idx]) return;
  if (index >= TILES_PER_GRID) return;

  // Layout changes (position/span) require a full rebuild to keep placeholders in sync.
  tiles_reload_layout(grid_type);
}

/* === Update sensor by entity (unified) === */
void tiles_update_sensor_by_entity(GridType grid_type, const char* entity_id, const char* value) {
  if (!entity_id || !value) return;

  // The Bridge repeats unchanged states (minute snapshot, reconnects). They
  // still go through the queues below (cheap, and a changed unit or decimal
  // setting must reach the label), but only a new payload is logged; the
  // renderers skip identical texts and colors.
  const bool changed = cache_entity_payload(entity_id, value);
  // The screensaver's tiles read the cache too (refresh_slot_values).
  if (changed) image_screensaver_entity_changed(entity_id);
  // Power flow tiles read every node from the cache; they redraw in the
  // loop (types/power_flow), and a node's open Sensor popup follows.
  if (grid_type == GridType::TAB0 && power_flow_entity_changed(entity_id)) {
    const String unit = haBridgeConfig.findSensorUnit(entity_id);
    queue_sensor_popup_value(entity_id, value, unit.length() ? unit.c_str() : nullptr);
  }
  // Previously, returning immediately during sleep cached only the latest
  // state and left UI queues empty. Waking then required a special
  // catch-up in tiles_refresh_visible_from_cache(), which could omit tile
  // types, as happened with Media. Queue continuously instead: the sleep
  // loop processes inbound MQTT and drains these queues too, keeping
  // widget state current throughout sleep. The paused refresh timer
  // prevents rendering to the sleeping panel; a label change only marks
  // its small region dirty.
  if (!tiles_is_loaded(grid_type)) return;

  const TileGridConfig& config = getGridConfig(grid_type);
  bool popup_queued = false;
  uint64_t switch_indices = 0;
  uint64_t binary_sensor_indices = 0;
  uint64_t icon_source_indices = 0;
  bool binary_popup_queued = false;

  // Find tile with matching sensor_entity
  for (uint8_t i = 0; i < TILES_PER_GRID; i++) {
    const Tile& tile = config.tiles[i];
    if ((tile.type == TILE_SENSOR || tile.type == TILE_ENERGY) &&
        tile.sensor_entity.equalsIgnoreCase(entity_id)) {
      String unit = resolve_tile_sensor_unit(tile);
      const char* unit_cstr = unit.length() > 0 ? unit.c_str() : nullptr;
      queue_sensor_tile_update(grid_type, i, value, unit_cstr);
      if (changed && tile_queue_log_due(grid_type, i)) {
        Serial.printf("[%s] %s %s@%u queued: %s %s\n",
                      getGridName(grid_type),
                      tile.type == TILE_ENERGY ? "Energy" : "Sensor",
                      entity_id, i, value, unit_cstr ? unit_cstr : "");
      }
      // Sensor popups have their own live queue. Energy popups update from
      // the energy period cache and must not accidentally take the sensor
      // popup path here.
      if (tile.type == TILE_SENSOR && !popup_queued) {
        queue_sensor_popup_value(entity_id, value, unit.length() ? unit.c_str() : nullptr, tile.sensor_decimals);
        popup_queued = true;
      }
    }
    if (tile.type == TILE_SWITCH && tile.sensor_entity.equalsIgnoreCase(entity_id)) {
      switch_indices |= uint64_t{1} << i;
    }
    if (tile_icon_source_matches(tile, entity_id)) {
      icon_source_indices |= uint64_t{1} << i;
    }
    if (tile.type == TILE_MEDIA && tile.sensor_entity.equalsIgnoreCase(entity_id)) {
      queue_media_tile_update(grid_type, i, value);
      if (changed && tile_queue_log_due(grid_type, i)) {
        Serial.printf("[%s] Media %s@%u queued\n", getGridName(grid_type), entity_id, i);
      }
    }
    if (tile.type == TILE_CLIMATE && tile.sensor_entity.equalsIgnoreCase(entity_id)) {
      queue_climate_tile_update(grid_type, i, value);
      if (changed && tile_queue_log_due(grid_type, i)) {
        Serial.printf("[%s] Climate %s@%u queued\n",
                      getGridName(grid_type), entity_id, i);
      }
    }
    if (tile.type == TILE_COVER && tile.sensor_entity.equalsIgnoreCase(entity_id)) {
      queue_cover_tile_update(grid_type, i, value);
      if (changed && tile_queue_log_due(grid_type, i)) {
        Serial.printf("[%s] Cover %s@%u queued\n",
                      getGridName(grid_type), entity_id, i);
      }
    }
    // Weather tiles can show their current temperature/humidity from chosen
    // sensors; re-render them from the cached weather payload.
    if (tile.type == TILE_WEATHER && !powerManager.isInSleep() &&
        (tile.weather_temperature_sensor.equalsIgnoreCase(entity_id) ||
         tile.weather_humidity_sensor.equalsIgnoreCase(entity_id))) {
      String weather_payload;
      if (get_cached_or_initial_payload(tile, weather_payload)) {
        queue_weather_tile_update(grid_type, i, weather_payload.c_str());
      }
      queue_weather_popup_sensor_refresh(entity_id);
    }
    if (tile.type == TILE_BINARY_SENSOR &&
        tile.sensor_entity.equalsIgnoreCase(entity_id)) {
      binary_sensor_indices |= uint64_t{1} << i;
      if (!binary_popup_queued) {
        const BinarySensorState state = parse_binary_sensor_payload(value);
        if (state.valid) {
          const String icon = binary_sensor_visual_icon(
              state, haBridgeConfig.findEntityIcon(entity_id));
          queue_binary_sensor_popup_state(
              entity_id, binary_sensor_state_name(state.value),
              state.available, state.device_class,
              state.has_last_changed ? state.last_changed : 0, icon);
          binary_popup_queued = true;
        }
      }
    }
  }

  // One entity state can feed several tiles. Keep one queue payload and parse
  // it once in the render loop, then fan the parsed state out to every slot.
  if (switch_indices != 0) {
    queue_switch_tile_updates(grid_type, switch_indices, value);
  }
  if (binary_sensor_indices != 0) {
    queue_binary_sensor_tile_updates(
        grid_type, binary_sensor_indices, value);
  }
  if (icon_source_indices != 0 && grid_type == GridType::TAB0) {
    g_icon_source_pending.fetch_or(icon_source_indices);
  }
}

// The Weather tiles draw the next hours (and today, and day or night) from the
// payload they have: with each new hour they are filled again from the cache.
// Nothing is drawn where nothing changed (update_weather_tile_state).
void process_weather_hour() {
  static uint32_t checked_ms = 0;
  static int shown_hour = -1;
  if (millis() - checked_ms < 1000) return;
  checked_ms = millis();
  char today[11];
  int hour = 0;
  if (powerManager.isInSleep() || !weather_hours::now(today, hour) || hour == shown_hour) return;
  shown_hour = hour;
  for (GridType grid_type : {GridType::TAB0, GridType::TAB1, GridType::TAB2}) {
    if (!tiles_is_loaded(grid_type)) continue;
    const TileGridConfig& config = getGridConfig(grid_type);
    for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
      if (config.tiles[i].type == TILE_WEATHER) enqueue_cached_tile_state(grid_type, config.tiles[i], i, false);
    }
  }
}

void tiles_update_weather_by_entity(GridType grid_type, const char* entity_id, const char* payload) {
  if (!entity_id || !payload) return;

  const bool changed = cache_entity_payload(entity_id, payload);
  // During sleep, cache only the latest state; leave UI queues empty.
  if (powerManager.isInSleep()) return;
  if (!tiles_is_loaded(grid_type)) return;

  const TileGridConfig& config = getGridConfig(grid_type);

  for (uint8_t i = 0; i < TILES_PER_GRID; i++) {
    const Tile& tile = config.tiles[i];
    if (tile.type == TILE_WEATHER && tile.sensor_entity.equalsIgnoreCase(entity_id)) {
      queue_weather_tile_update(grid_type, i, payload);
      queue_weather_popup_payload(entity_id, payload);
      if (changed && tile_queue_log_due(grid_type, i)) {
        Serial.printf("[%s] Weather %s@%u queued\n", getGridName(grid_type), entity_id, i);
      }
    }
  }
}

uint16_t tiles_view_id_for_object(lv_obj_t* object) {
  while (object) {
    for (size_t i = 0; i < TILES_PER_GRID; ++i) {
      if (g_tiles_objs[0][i] == object) return tileConfig.getActiveGrid().tiles[i].view_id;
    }
    object = lv_obj_get_parent(object);
  }
  return 0;
}

bool tiles_folder_switch_pending() { return g_folder_switch_pending; }

bool tiles_folder_ready(uint16_t folder_id) {
  const FolderCacheEntry* entry = find_folder_cache(folder_id);
  return entry && entry->grid && entry->loaded && entry->widgets_valid && entry->grid_loaded && !entry->dirty;
}

bool tiles_open_view_popup(uint16_t view_id) {
  if (!view_id || !g_tiles_loaded[0] || g_folder_switch_pending ||
      g_tiles_reload_requested[0]) return false;
  const auto& grid = tileConfig.getActiveGrid();
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& tile = grid.tiles[i];
    if (tile.view_id != view_id || !g_tiles_objs[0][i]) continue;
    lv_obj_t* object = g_tiles_objs[0][i];
    // Media and Camera open on a tap; Weather follows its popup mode like the
    // other types (types/weather/renderer.cpp), so a long-press Weather tile
    // gets a long press.
    const lv_event_code_t event =
        tile.type == TILE_MEDIA || tile.type == TILE_CAMERA ||
        getTilePopupOpenMode(tile) == TILE_POPUP_OPEN_SHORT_PRESS
            ? LV_EVENT_SHORT_CLICKED : LV_EVENT_LONG_PRESSED;
    // Deliver the same popup-only release gesture as a local user. Switches
    // register their toggle action on the other gesture, never on this one.
    viewNavigationSource(object);
    lv_obj_send_event(object, LV_EVENT_PRESSED, nullptr);
    lv_obj_send_event(object, event, nullptr);
    return true;
  }
  return false;
}
