#include "src/types/camera/picture.h"
#include "src/devices/hidden_ui_frame.h"
#include "src/types/media/artwork_scale.h"
#include "src/types/media/artwork_payload.h"
#include "src/types/media/content_layout.h"
#include "src/types/media/controls.h"
#include "src/types/media/update_schedule.h"
#include "src/types/media/update_service.h"
#include "src/types/media/media_position.h"
#include "src/tiles/runtime/tile_graph_days.h"
#include "src/types/media/renderer.h"
#include "src/types/media/state_icon.h"
#include "src/types/media/state_label.h"
#include "src/types/media/tile_extras.h"
#include "src/tiles/runtime/tile_renderer.h"
#include "src/devices/device.h"
#include "src/core/json_scan.h"
#include "src/network/bridge/ha_bridge_config.h"
#include "src/network/bridge/bridge_images.h"
#include "src/network/network_manager.h"
#include "src/network/mqtt/mqtt_handlers.h"
#include "src/tiles/config/tile_config.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/types/climate/visuals.h"
#include "src/types/weather/weather_icons.h"
#include "src/ui/shared/theme_schedule.h"
#include "src/ui/shared/value_unit.h"
#include "src/types/weather/tile_layout.h"
#include "src/types/weather/weather_sensors.h"
#include "src/types/weather/hourly.h"
#include "src/tiles/runtime/tile_header.h"
#include "src/types/climate/renderer.h"
#include "src/types/binary_sensor/renderer.h"
#include "src/types/switch/renderer.h"
#include "src/ui/ui_manager.h"
#include "src/ui/popups/light/light_popup.h"
#include "src/ui/popups/sensor/sensor_popup.h"
#include "src/types/sensor/look_view.h"
#include "src/ui/popups/media/media_popup.h"
#include "src/ui/popups/climate/climate_popup.h"
#include "src/types/types_registry.h"
#include "src/tiles/runtime/tile_renderer_fonts.h"
#include "src/tiles/runtime/tile_renderer_shared.h"
#include "src/core/diagnostics/tile_frame_probe.h"
#include "src/core/memory/psram_static.h"
#include "src/tiles/runtime/tile_icon_disc.h"
#include "src/tiles/runtime/tile_icon_color_rules.h"
#include "src/tiles/runtime/tile_icon_source.h"
#include "src/ui/screensaver/image_screensaver.h"
#include "src/tiles/config/tile_icon_colors.h"
#include "src/types/media/cover_color.h"
#include "src/core/config/config_manager.h"
#include "src/core/display/dma2d_arbiter.h"
#include "src/core/i18n/i18n.h"
#include "src/web/server/web_admin.h"
#include "src/ui/screensaver/screensaver_config.h"
#include "src/ui/shared/ui_surface_style.h"
#include "src/ui/shared/rounded_corners.h"
#include <Arduino.h>
#include <HTTPClient.h>
#include <Network.h>
#include <NetworkClientSecure.h>
#include <cstring>
#include <esp_heap_caps.h>
#include <ctype.h>
#include <freertos/FreeRTOS.h>
#include <freertos/idf_additions.h>
#include <freertos/queue.h>
#include <freertos/task.h>
#include <libb64/cdecode.h>
#include <libs/tjpgd/tjpgd.h>
#if defined(CONFIG_IDF_TARGET_ESP32P4)
#include <driver/jpeg_decode.h>
#include <soc/soc_caps.h>
#endif
#include <math.h>
#include <new>
#include <stdlib.h>
#include <sys/time.h>
#include <time.h>
#include <vector>

// LVGL 9.5 no longer exports lv_image_cache_drop() through lvgl.h;
// its declaration is only in the instance header.
#include <misc/cache/instance/lv_image_cache.h>
#include "src/ui/shared/ui_theme.h"

/* === Layout constants === */

/* === Global update state === */
// Per-slot renderer bookkeeping of every grid lives in one PSRAM block
// (TileRendererStorage below); these names point into it once
// tile_renderer_init_cold_storage() ran in setup().
SensorTileWidgets* g_tab0_sensors = nullptr;
SensorTileWidgets* g_tab1_sensors = nullptr;
SensorTileWidgets* g_tab2_sensors = nullptr;
SensorTileWidgets* g_screensaver_sensors = nullptr;

SwitchTileWidgets* g_tab0_switches = nullptr;
SwitchTileWidgets* g_tab1_switches = nullptr;
SwitchTileWidgets* g_tab2_switches = nullptr;
SwitchTileWidgets* g_screensaver_switches = nullptr;

static constexpr uint8_t SWITCH_GRID_COUNT = 4;
static uint32_t g_switch_layout_generation[SWITCH_GRID_COUNT] = {1, 1, 1, 1};

static uint32_t switch_layout_generation(GridType grid_type) {
  const uint8_t index = static_cast<uint8_t>(grid_type);
  return index < SWITCH_GRID_COUNT ? g_switch_layout_generation[index] : 0;
}

static void advance_switch_layout_generation(GridType grid_type) {
  const uint8_t index = static_cast<uint8_t>(grid_type);
  if (index >= SWITCH_GRID_COUNT) return;
  if (++g_switch_layout_generation[index] == 0) {
    g_switch_layout_generation[index] = 1;
  }
}

static void invalidate_queued_switch_slot(GridType grid_type,
                                          uint8_t grid_index);

WeatherTileWidgets* g_tab0_weather = nullptr;
WeatherTileWidgets* g_tab1_weather = nullptr;
WeatherTileWidgets* g_tab2_weather = nullptr;

MediaTileWidgets* g_tab0_media = nullptr;
MediaTileWidgets* g_tab1_media = nullptr;
MediaTileWidgets* g_tab2_media = nullptr;
MediaTileWidgets* g_screensaver_media = nullptr;

SwitchState* g_tab0_switch_states = nullptr;
SwitchState* g_tab1_switch_states = nullptr;
SwitchState* g_tab2_switch_states = nullptr;
SwitchState* g_screensaver_switch_states = nullptr;

CoverTileWidgets* g_tab0_covers = nullptr;
CoverTileWidgets* g_tab1_covers = nullptr;
CoverTileWidgets* g_tab2_covers = nullptr;
CoverTileWidgets* g_screensaver_covers = nullptr;
CoverState* g_tab0_cover_states = nullptr;
CoverState* g_tab1_cover_states = nullptr;
CoverState* g_tab2_cover_states = nullptr;
CoverState* g_screensaver_cover_states = nullptr;

ClimateTileWidgets* g_tab0_climate = nullptr;
ClimateTileWidgets* g_tab1_climate = nullptr;
ClimateTileWidgets* g_tab2_climate = nullptr;

// The slot state changes only with tile state updates, so PSRAM is fast
// enough, and internal RAM is scarce on both P4 and S3. Index 3 is the
// screensaver grid; Weather and Climate exist only on the three tab grids.
struct TileRendererStorage {
  SensorTileWidgets sensors[4][TILES_PER_GRID];
  SwitchTileWidgets switches[4][TILES_PER_GRID];
  SwitchState switch_states[4][TILES_PER_GRID];
  CoverTileWidgets covers[4][TILES_PER_GRID];
  CoverState cover_states[4][TILES_PER_GRID];
  ClimateTileWidgets climate[3][TILES_PER_GRID];
  WeatherTileWidgets weather[3][TILES_PER_GRID];
  MediaTileWidgets media[4][TILES_PER_GRID];
};
static TileRendererStorage* g_renderer_storage = nullptr;
static bool g_cold_state_init_attempted = false;

static ClimateState* g_tab0_climate_states = nullptr;
static ClimateState* g_tab1_climate_states = nullptr;
static ClimateState* g_tab2_climate_states = nullptr;
static uint32_t g_climate_state_alloc_failures = 0;

// Returns nullptr when neither PSRAM nor internal RAM has room. Callers then
// skip the Climate state; the next access retries the allocation.
static ClimateState* allocate_climate_states(const char* grid_name) {
  void* memory = heap_caps_malloc(
      sizeof(ClimateState) * TILES_PER_GRID,
      MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  bool internal_fallback = false;
  if (!memory) {
    memory = heap_caps_malloc(
        sizeof(ClimateState) * TILES_PER_GRID,
        MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    internal_fallback = memory != nullptr;
  }
  if (!memory) {
    if ((g_climate_state_alloc_failures++ % 50) == 0) {
      Serial.printf("[Climate] ERROR: No state storage for %s (%u bytes)\n",
                    grid_name ? grid_name : "?",
                    static_cast<unsigned>(sizeof(ClimateState) *
                                          TILES_PER_GRID));
    }
    return nullptr;
  }
  ClimateState* states = static_cast<ClimateState*>(memory);
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    new (&states[i]) ClimateState();
  }
  if (internal_fallback) {
    Serial.printf(
        "[Climate] WARN: %s state uses %u bytes of internal RAM\n",
        grid_name ? grid_name : "?",
        static_cast<unsigned>(sizeof(ClimateState) * TILES_PER_GRID));
  }
  return states;
}

bool tile_renderer_init_cold_storage() {
  if (g_renderer_storage) return binary_sensor_init_storage();
  if (g_cold_state_init_attempted) return false;
  g_cold_state_init_attempted = true;

  void* memory = heap_caps_malloc(sizeof(TileRendererStorage),
                                  MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!memory) {
    Serial.printf(
        "[Tiles/Mem] ERROR: Renderer state (%u bytes) not allocated in PSRAM\n",
        static_cast<unsigned>(sizeof(TileRendererStorage)));
    return false;
  }
  auto* storage = new (memory) TileRendererStorage();

  g_tab0_sensors = storage->sensors[0];
  g_tab1_sensors = storage->sensors[1];
  g_tab2_sensors = storage->sensors[2];
  g_screensaver_sensors = storage->sensors[3];
  g_tab0_switches = storage->switches[0];
  g_tab1_switches = storage->switches[1];
  g_tab2_switches = storage->switches[2];
  g_screensaver_switches = storage->switches[3];
  g_tab0_switch_states = storage->switch_states[0];
  g_tab1_switch_states = storage->switch_states[1];
  g_tab2_switch_states = storage->switch_states[2];
  g_screensaver_switch_states = storage->switch_states[3];
  g_tab0_covers = storage->covers[0];
  g_tab1_covers = storage->covers[1];
  g_tab2_covers = storage->covers[2];
  g_screensaver_covers = storage->covers[3];
  g_tab0_cover_states = storage->cover_states[0];
  g_tab1_cover_states = storage->cover_states[1];
  g_tab2_cover_states = storage->cover_states[2];
  g_screensaver_cover_states = storage->cover_states[3];
  g_tab0_climate = storage->climate[0];
  g_tab1_climate = storage->climate[1];
  g_tab2_climate = storage->climate[2];
  g_tab0_weather = storage->weather[0];
  g_tab1_weather = storage->weather[1];
  g_tab2_weather = storage->weather[2];
  g_tab0_media = storage->media[0];
  g_tab1_media = storage->media[1];
  g_tab2_media = storage->media[2];
  g_screensaver_media = storage->media[3];
  g_renderer_storage = storage;
  Serial.printf("[Tiles/Mem] Renderer state=%u bytes in PSRAM\n",
                static_cast<unsigned>(sizeof(TileRendererStorage)));
  return binary_sensor_init_storage();
}

SensorTileWidgets* tile_renderer_get_sensor_widgets(GridType grid_type) {
  if (grid_type == GridType::SCREENSAVER) return g_screensaver_sensors;
  if (grid_type == GridType::TAB1) return g_tab1_sensors;
  if (grid_type == GridType::TAB2) return g_tab2_sensors;
  return g_tab0_sensors;
}

SwitchTileWidgets* tile_renderer_get_switch_widgets(GridType grid_type) {
  if (grid_type == GridType::SCREENSAVER) return g_screensaver_switches;
  if (grid_type == GridType::TAB1) return g_tab1_switches;
  if (grid_type == GridType::TAB2) return g_tab2_switches;
  return g_tab0_switches;
}

WeatherTileWidgets* tile_renderer_get_weather_widgets(GridType grid_type) {
  if (!tile_renderer_init_cold_storage()) return nullptr;
  if (grid_type == GridType::TAB1) return g_tab1_weather;
  if (grid_type == GridType::TAB2) return g_tab2_weather;
  return g_tab0_weather;
}

MediaTileWidgets* tile_renderer_get_media_widgets(GridType grid_type) {
  if (!tile_renderer_init_cold_storage()) return nullptr;
  if (grid_type == GridType::SCREENSAVER) return g_screensaver_media;
  if (grid_type == GridType::TAB1) return g_tab1_media;
  if (grid_type == GridType::TAB2) return g_tab2_media;
  return g_tab0_media;
}

void tile_renderer_forget_media_widgets(const MediaCoverRef* ref) {
  if (!ref) return;
  MediaTileWidgets* const grids[] = {
      g_tab0_media, g_tab1_media, g_tab2_media, g_screensaver_media};
  for (MediaTileWidgets* grid : grids) {
    if (!grid) continue;
    for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
      if (grid[i].cover_ref == ref) {
        // Every lv_obj pointer in this slot belongs to the same card and is
        // invalid after its deletion. Reset the complete entry.
        grid[i] = MediaTileWidgets{};
      }
    }
  }
}

SwitchState* tile_renderer_get_switch_states(GridType grid_type) {
  if (grid_type == GridType::SCREENSAVER) return g_screensaver_switch_states;
  if (grid_type == GridType::TAB1) return g_tab1_switch_states;
  if (grid_type == GridType::TAB2) return g_tab2_switch_states;
  return g_tab0_switch_states;
}

CoverTileWidgets* tile_renderer_get_cover_widgets(GridType grid_type) {
  if (grid_type == GridType::SCREENSAVER) return g_screensaver_covers;
  if (grid_type == GridType::TAB1) return g_tab1_covers;
  if (grid_type == GridType::TAB2) return g_tab2_covers;
  return g_tab0_covers;
}

CoverState* tile_renderer_get_cover_states(GridType grid_type) {
  if (grid_type == GridType::SCREENSAVER) return g_screensaver_cover_states;
  if (grid_type == GridType::TAB1) return g_tab1_cover_states;
  if (grid_type == GridType::TAB2) return g_tab2_cover_states;
  return g_tab0_cover_states;
}

ClimateTileWidgets* tile_renderer_get_climate_widgets(GridType grid_type) {
  if (grid_type == GridType::TAB1) return g_tab1_climate;
  if (grid_type == GridType::TAB2) return g_tab2_climate;
  return g_tab0_climate;
}

ClimateState* tile_renderer_get_climate_states(GridType grid_type) {
  if (grid_type == GridType::TAB1) {
    if (!g_tab1_climate_states) {
      g_tab1_climate_states = allocate_climate_states("TAB1");
    }
    return g_tab1_climate_states;
  }
  if (grid_type == GridType::TAB2) {
    if (!g_tab2_climate_states) {
      g_tab2_climate_states = allocate_climate_states("TAB2");
    }
    return g_tab2_climate_states;
  }
  // A page brings its own (tile_renderer_use_tables()).
  if (g_tab0_climate_states) return g_tab0_climate_states;
  static ClimateState* own = nullptr;
  if (!own) own = allocate_climate_states("TAB0");
  return own;
}

static const TileGridConfig* g_build_grid = nullptr;

void tile_renderer_set_build_grid(const TileGridConfig* grid) {
  g_build_grid = grid;
}

const Tile* tile_renderer_get_tile_config(GridType grid_type, uint8_t index) {
  if (index >= TILES_PER_GRID) return nullptr;
  if (grid_type == GridType::SCREENSAVER) {
    return screensaverConfig.tile(index);
  }
  if (g_build_grid) return &g_build_grid->tiles[index];
  return &tileConfig.getActiveGrid().tiles[index];
}


bool is_light_entity_id(const String& entity_id);

static void clear_sensor_widgets(GridType grid_type) {
  SensorTileWidgets* target = g_tab0_sensors;
  if (grid_type == GridType::SCREENSAVER) target = g_screensaver_sensors;
  else if (grid_type == GridType::TAB1) target = g_tab1_sensors;
  else if (grid_type == GridType::TAB2) target = g_tab2_sensors;
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    target[i].value_label = nullptr;
    target[i].icon_label = nullptr;
    target[i].unit_label = nullptr;
    target[i].gauge = nullptr;
    target[i].gauge_min = 0;
    target[i].gauge_max = 100;
    target[i].chart = nullptr;
    target[i].series = nullptr;
    target[i].look = nullptr;
    target[i].editable_hash = 0;
  }
}

void reset_sensor_widget(GridType grid_type, uint8_t grid_index) {
  if (grid_index >= TILES_PER_GRID) return;
  SensorTileWidgets* target = g_tab0_sensors;
  if (grid_type == GridType::SCREENSAVER) target = g_screensaver_sensors;
  else if (grid_type == GridType::TAB1) target = g_tab1_sensors;
  else if (grid_type == GridType::TAB2) target = g_tab2_sensors;
  target[grid_index] = {};
}

void reset_sensor_widgets(GridType grid_type) {
  clear_sensor_widgets(grid_type);
}

static void clear_switch_widgets(GridType grid_type) {
  advance_switch_layout_generation(grid_type);
  SwitchTileWidgets* target = g_tab0_switches;
  SwitchState* state_target = g_tab0_switch_states;
  if (grid_type == GridType::SCREENSAVER) {
    target = g_screensaver_switches;
    state_target = g_screensaver_switch_states;
  } else if (grid_type == GridType::TAB1) {
    target = g_tab1_switches;
    state_target = g_tab1_switch_states;
  } else if (grid_type == GridType::TAB2) {
    target = g_tab2_switches;
    state_target = g_tab2_switch_states;
  }
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    target[i].icon_label = nullptr;
    target[i].title_label = nullptr;
    target[i].view = nullptr;
    state_target[i] = {};
  }
}

void reset_switch_widget(GridType grid_type, uint8_t grid_index) {
  if (grid_index >= TILES_PER_GRID) return;
  invalidate_queued_switch_slot(grid_type, grid_index);
  SwitchTileWidgets* target = g_tab0_switches;
  SwitchState* state_target = g_tab0_switch_states;
  if (grid_type == GridType::SCREENSAVER) {
    target = g_screensaver_switches;
    state_target = g_screensaver_switch_states;
  } else if (grid_type == GridType::TAB1) {
    target = g_tab1_switches;
    state_target = g_tab1_switch_states;
  } else if (grid_type == GridType::TAB2) {
    target = g_tab2_switches;
    state_target = g_tab2_switch_states;
  }
  target[grid_index] = {};
  state_target[grid_index] = {};
}

void reset_switch_widgets(GridType grid_type) {
  clear_switch_widgets(grid_type);
}

void reset_cover_widget(GridType grid_type, uint8_t grid_index) {
  if (grid_index >= TILES_PER_GRID) return;
  tile_renderer_get_cover_widgets(grid_type)[grid_index] = {};
  tile_renderer_get_cover_states(grid_type)[grid_index] = {};
}

void reset_cover_widgets(GridType grid_type) {
  CoverTileWidgets* widgets = tile_renderer_get_cover_widgets(grid_type);
  CoverState* states = tile_renderer_get_cover_states(grid_type);
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    widgets[i] = {};
    states[i] = {};
  }
}

void reset_climate_widget(GridType grid_type, uint8_t grid_index) {
  if (grid_index >= TILES_PER_GRID) return;
  ClimateTileWidgets* widgets = tile_renderer_get_climate_widgets(grid_type);
  ClimateState* states = tile_renderer_get_climate_states(grid_type);
  widgets[grid_index] = {};
  if (states) states[grid_index] = {};
}

void reset_climate_widgets(GridType grid_type) {
  ClimateTileWidgets* widgets = tile_renderer_get_climate_widgets(grid_type);
  ClimateState* states = tile_renderer_get_climate_states(grid_type);
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    widgets[i] = {};
    if (states) states[i] = {};
  }
}

static void clear_weather_widgets(GridType grid_type) {
  WeatherTileWidgets* target = g_tab0_weather;
  if (grid_type == GridType::TAB1) target = g_tab1_weather;
  else if (grid_type == GridType::TAB2) target = g_tab2_weather;
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    target[i] = {};
  }
}

void reset_weather_widget(GridType grid_type, uint8_t grid_index) {
  if (grid_index >= TILES_PER_GRID) return;
  WeatherTileWidgets* target = g_tab0_weather;
  if (grid_type == GridType::TAB1) target = g_tab1_weather;
  else if (grid_type == GridType::TAB2) target = g_tab2_weather;
  target[grid_index] = {};
}

void reset_weather_widgets(GridType grid_type) {
  clear_weather_widgets(grid_type);
}

static void clear_media_widgets(GridType grid_type) {
  MediaTileWidgets* target = tile_renderer_get_media_widgets(grid_type);
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    target[i] = {};
  }
}

void reset_media_widget(GridType grid_type, uint8_t grid_index) {
  if (grid_index >= TILES_PER_GRID) return;
  MediaTileWidgets* target = tile_renderer_get_media_widgets(grid_type);
  target[grid_index] = {};
}

void reset_media_widgets(GridType grid_type) {
  clear_media_widgets(grid_type);
}

// Until 2026-12-31 the tables were copied: the shown page's into its cache and
// the next one's out of it, 28 to 44 KB each way in PSRAM, and four times per
// step of a page that is prepared (S3 "cache build": swaps=106 ms a page).
TileWidgetCache* tile_renderer_use_tables(TileWidgetCache* tables) {
  static TileWidgetCache* used = nullptr;
  TileWidgetCache* const before = used;
  if (tables == before || !g_renderer_storage) return before;
  used = tables;
  // What waits in the queues was meant for the tables that go.
  advance_switch_layout_generation(GridType::TAB0);
  TileRendererStorage& own = *g_renderer_storage;
  g_tab0_sensors = tables ? tables->sensors : own.sensors[0];
  g_tab0_switches = tables ? tables->switches : own.switches[0];
  g_tab0_switch_states = tables ? tables->switch_states : own.switch_states[0];
  g_tab0_climate = tables ? tables->climate : own.climate[0];
  g_tab0_climate_states = tables ? tables->climate_states : nullptr;
  g_tab0_covers = tables ? tables->covers : own.covers[0];
  g_tab0_cover_states = tables ? tables->cover_states : own.cover_states[0];
  g_tab0_weather = tables ? tables->weather : own.weather[0];
  g_tab0_media = tables ? tables->media : own.media[0];
  binary_sensor_use_tables(tables ? tables->binary_sensors : nullptr, tables ? tables->binary_sensor_states : nullptr);
  return before;
}

/* === Thread-safe update queue (MQTT -> main loop) === */
struct SensorUpdate {
  GridType grid_type;
  uint8_t grid_index;
  String value;
  String unit;
  uint32_t made_with;  // sensor_text_basis() as the unit was looked up
  bool valid;
};

// A full-grid cache application queues every Sensor tile of a grid at once
// (35 on the 7x5 layouts); the queue must hold that without dropping.
static constexpr uint8_t QUEUE_SIZE =
    TILES_PER_GRID + 8 > 32 ? static_cast<uint8_t>(TILES_PER_GRID + 8) : 32;
// In PSRAM, not in internal RAM: the S3 draw band gets what internal RAM
// leaves above its reserve (psram_static.h).
static SensorUpdate (&g_update_queue)[QUEUE_SIZE] = psram_static_array<SensorUpdate, QUEUE_SIZE>();

// Keep byte-sized queue cursors together to avoid padding before each aligned
// queue array. Array declarations and construction order remain unchanged.
static volatile uint8_t g_queue_head = 0;
static volatile uint8_t g_queue_tail = 0;
static volatile uint8_t g_switch_head = 0;
static volatile uint8_t g_switch_tail = 0;
static volatile uint8_t g_climate_head = 0;
static volatile uint8_t g_climate_tail = 0;
static volatile uint8_t g_weather_head = 0;
static volatile uint8_t g_weather_tail = 0;
static volatile uint8_t g_media_head = 0;
static volatile uint8_t g_media_tail = 0;

static uint32_t g_queue_overflow_count = 0;
static volatile bool g_queue_overflowed = false;

static uint8_t get_sensor_decimals(GridType grid_type, uint8_t grid_index) {
  if (grid_index >= TILES_PER_GRID) return 0xFF;
  const Tile* tile = tile_renderer_get_tile_config(grid_type, grid_index);
  return tile ? tile->sensor_decimals : 0xFF;
}

// Beside the state itself, a Sensor tile's text depends on the units of the
// Bridge, the tile's decimals and the language's decimal sign. Never 0.
static uint32_t sensor_text_basis(uint8_t decimals) {
  uint32_t basis = haBridgeConfig.unitsGeneration() * 256U + decimals;
  for (const char* c = configManager.getConfig().language; *c; ++c) {
    basis = basis * 31U + static_cast<uint8_t>(*c);
  }
  return basis ? basis : 1U;
}

static uint32_t fnv1a_hash(const char* data) {
  if (!data) return 0;
  uint32_t hash = 2166136261u;
  const unsigned char* ptr = reinterpret_cast<const unsigned char*>(data);
  while (*ptr) {
    hash ^= static_cast<uint32_t>(*ptr++);
    hash *= 16777619u;
  }
  return hash;
}

static const lv_font_t* get_sensor_value_font(const Tile& tile) {
  switch (tile.sensor_value_font) {
    case 1: return tile_layout::content_font_20();
    case 2: return tile_layout::content_font_24();
    case 3: return tile_layout::content_font_32();
    case 4: return tile_layout::content_font_40();
    case 5: return tile_layout::content_font_28();
    default: return FONT_VALUE;
  }
}

// A text such as "35:15" stays as it is (#165).
static void apply_decimals(String& value, uint8_t decimals) {
  value = i18n::format_decimals(configManager.getConfig().language, value, decimals);
}

static bool parse_sensor_number(const String& value, float& out) {
  String normalized = value;
  normalized.trim();
  if (!normalized.length()) return false;
  normalized.replace(",", ".");
  char* end = nullptr;
  float f = strtof(normalized.c_str(), &end);
  if (!end || end == normalized.c_str()) return false;
  if (isnan(f) || isinf(f)) return false;
  out = f;
  return true;
}

bool is_light_entity_id(const String& entity_id) {
  return entity_id.length() >= 6 && entity_id.startsWith("light.");
}

static int32_t map_gauge_arc_value(float numeric, float min_value, float max_value) {
  if (max_value <= min_value) {
    min_value = 0;
    max_value = 100;
  }
  const float span = max_value - min_value;
  float ratio = (numeric - min_value) / span;
  if (ratio < 0.0f) ratio = 0.0f;
  if (ratio > 1.0f) ratio = 1.0f;
  return static_cast<int32_t>(roundf(ratio * static_cast<float>(GAUGE_ARC_STEPS)));
}

// Called by the MQTT callback; thread-safe.
void queue_sensor_tile_update(GridType grid_type, uint8_t grid_index, const char* value, const char* unit) {
  if (grid_index >= TILES_PER_GRID || !value) {
    return;
  }

  // Replace an existing unprocessed update for the same tile.
  uint8_t idx = g_queue_tail;
  while (idx != g_queue_head) {
    SensorUpdate& pending = g_update_queue[idx];
    if (pending.valid &&
        pending.grid_type == grid_type &&
        pending.grid_index == grid_index) {
      pending.value = String(value);
      pending.unit = unit ? String(unit) : "";
      pending.made_with = sensor_text_basis(get_sensor_decimals(grid_type, grid_index));
      return;
    }
    idx = (idx + 1) % QUEUE_SIZE;
  }

  uint8_t next_head = (g_queue_head + 1) % QUEUE_SIZE;

  if (next_head == g_queue_tail) {
    // Queue full: discard and overwrite the oldest entry.
    if ((g_queue_overflow_count++ % 10) == 0) {
      Serial.println("[Queue] FULL! Oldest sensor update will be overwritten");
    }
    // The entity cache already holds the overwritten value; the visible grid
    // is repaired from it (tiles_process_visible_cache_refresh()).
    g_queue_overflowed = true;
    g_queue_tail = (g_queue_tail + 1) % QUEUE_SIZE;
  }

  g_update_queue[g_queue_head].grid_type = grid_type;
  g_update_queue[g_queue_head].grid_index = grid_index;
  g_update_queue[g_queue_head].value = String(value);
  g_update_queue[g_queue_head].unit = unit ? String(unit) : "";
  g_update_queue[g_queue_head].made_with = sensor_text_basis(get_sensor_decimals(grid_type, grid_index));
  g_update_queue[g_queue_head].valid = true;

  g_queue_head = next_head;
}

bool tile_renderer_take_sensor_queue_overflow() {
  if (!g_queue_overflowed) return false;
  g_queue_overflowed = false;
  return true;
}

// The main loop calls this BEFORE lv_timer_handler().
void process_sensor_update_queue(uint8_t max_updates) {
  uint8_t processed = 0;
  while (g_queue_tail != g_queue_head && (max_updates == 0 || processed < max_updates)) {
    SensorUpdate& upd = g_update_queue[g_queue_tail];

    if (upd.valid) {
      update_sensor_tile_value(upd.grid_type, upd.grid_index, upd.value.c_str(),
                              upd.unit.length() > 0 ? upd.unit.c_str() : nullptr);
      SensorTileWidgets& widgets = tile_renderer_get_sensor_widgets(upd.grid_type)[upd.grid_index];
      if (widgets.value_label) {
        widgets.shown_hash = fnv1a_hash(upd.value.c_str());
        widgets.shown_with = upd.made_with;
      }
      upd.valid = false;
      ++processed;
    }

    g_queue_tail = (g_queue_tail + 1) % QUEUE_SIZE;
  }
}

/* === Thread-safe switch update queue (MQTT -> main loop) === */
struct SwitchUpdate {
  GridType grid_type;
  uint64_t grid_indices;
  String entity_id;
  String payload;
  SwitchState parsed_state;
  uint32_t payload_hash = 0;
  uint32_t layout_generation = 0;
  bool require_entity_match = false;
  bool parsed = false;
  bool valid = false;
};

static_assert(TILES_PER_GRID <= 64,
              "Switch update masks require at most 64 tile slots");

static const uint8_t SWITCH_QUEUE_SIZE = 32;
// In PSRAM, not in internal RAM: the S3 draw band gets what internal RAM
// leaves above its reserve (psram_static.h).
static SwitchUpdate (&g_switch_queue)[SWITCH_QUEUE_SIZE] =
    psram_static_array<SwitchUpdate, SWITCH_QUEUE_SIZE>();
static uint32_t g_switch_overflow_count = 0;

static void invalidate_queued_switch_slot(GridType grid_type,
                                          uint8_t grid_index) {
  if (grid_index >= TILES_PER_GRID) return;
  const uint64_t bit = uint64_t{1} << grid_index;
  uint8_t index = g_switch_tail;
  while (index != g_switch_head) {
    SwitchUpdate& pending = g_switch_queue[index];
    if (pending.valid && pending.grid_type == grid_type) {
      pending.grid_indices &= ~bit;
    }
    index = (index + 1) % SWITCH_QUEUE_SIZE;
  }
}

static uint32_t clamp_rgb(int r, int g, int b) {
  auto clamp = [](int v) { return v < 0 ? 0 : (v > 255 ? 255 : v); };
  return (static_cast<uint32_t>(clamp(r)) << 16) |
         (static_cast<uint32_t>(clamp(g)) << 8) |
         static_cast<uint32_t>(clamp(b));
}

static bool parse_on_off(const String& text, bool& is_on) {
  String lower = text;
  lower.trim();
  lower.toLowerCase();
  if (lower == "on" || lower == "true" || lower == "1" || lower == "yes") {
    is_on = true;
    return true;
  }
  if (lower == "off" || lower == "false" || lower == "0" || lower == "no") {
    is_on = false;
    return true;
  }
  return false;
}

static bool parse_hex_color(const String& text, uint32_t& color) {
  String t = text;
  t.trim();
  if (t.startsWith("#")) t.remove(0, 1);
  if (t.startsWith("0x") || t.startsWith("0X")) t.remove(0, 2);
  if (t.length() != 6) return false;
  char* end = nullptr;
  long val = strtol(t.c_str(), &end, 16);
  if (!end || end == t.c_str() || *end != '\0') return false;
  color = static_cast<uint32_t>(val) & 0xFFFFFF;
  return true;
}

static bool parse_rgb_list(const String& list, int& r, int& g, int& b) {
  const char* ptr = list.c_str();
  char* end = nullptr;
  long vals[3];
  for (int i = 0; i < 3; ++i) {
    while (*ptr && (*ptr == ' ' || *ptr == ',')) ++ptr;
    if (!*ptr) return false;
    vals[i] = strtol(ptr, &end, 10);
    if (!end || end == ptr) return false;
    ptr = end;
  }
  r = static_cast<int>(vals[0]);
  g = static_cast<int>(vals[1]);
  b = static_cast<int>(vals[2]);
  return true;
}

static bool parse_hs_list(const String& list, float& h, float& s) {
  const char* ptr = list.c_str();
  char* end = nullptr;
  float vals[2];
  for (int i = 0; i < 2; ++i) {
    while (*ptr && (*ptr == ' ' || *ptr == ',')) ++ptr;
    if (!*ptr) return false;
    vals[i] = strtof(ptr, &end);
    if (!end || end == ptr) return false;
    ptr = end;
  }
  h = vals[0];
  s = vals[1];
  return true;
}

static uint32_t hs_to_rgb(float h, float s) {
  float hh = fmodf(h, 360.0f);
  if (hh < 0) hh += 360.0f;
  float sat = s / 100.0f;
  float c = sat;
  float x = c * (1.0f - fabsf(fmodf(hh / 60.0f, 2.0f) - 1.0f));
  float m = 1.0f - c;
  float r1 = 0, g1 = 0, b1 = 0;
  if (hh < 60.0f) { r1 = c; g1 = x; b1 = 0; }
  else if (hh < 120.0f) { r1 = x; g1 = c; b1 = 0; }
  else if (hh < 180.0f) { r1 = 0; g1 = c; b1 = x; }
  else if (hh < 240.0f) { r1 = 0; g1 = x; b1 = c; }
  else if (hh < 300.0f) { r1 = x; g1 = 0; b1 = c; }
  else { r1 = c; g1 = 0; b1 = x; }
  int r = static_cast<int>((r1 + m) * 255.0f);
  int g = static_cast<int>((g1 + m) * 255.0f);
  int b = static_cast<int>((b1 + m) * 255.0f);
  return clamp_rgb(r, g, b);
}

// Lenient variants kept on purpose: unlike hometiles_json::stringSpan these
// accept the first quoted run after the colon and treat an empty result as a
// miss. Several callers rely on that for payloads that mix quoted and bare
// values. Do not merge them into the shared header without checking every
// caller.
static bool extract_json_string_field(const String& src, const char* key, String& out) {
  const int idx = hometiles_json::keyOffset(src.c_str(), static_cast<int>(src.length()), key);
  if (idx < 0) return false;
  int colon = src.indexOf(':', idx);
  if (colon < 0) return false;
  int q1 = src.indexOf('"', colon);
  if (q1 < 0) return false;
  int q2 = src.indexOf('"', q1 + 1);
  if (q2 < 0) return false;
  out = src.substring(q1 + 1, q2);
  out.trim();
  return out.length() > 0;
}

static bool extract_json_string_field_cstr(const char* src, const char* key, String& out) {
  const char* colon = hometiles_json::colonBehindKey(src, key);
  if (!colon) return false;
  const char* q1 = strchr(colon, '"');
  if (!q1) return false;
  const char* q2 = q1 + 1;
  bool escaped = false;
  while (*q2) {
    if (*q2 == '"' && !escaped) break;
    escaped = (*q2 == '\\' && !escaped);
    if (*q2 != '\\') escaped = false;
    ++q2;
  }
  if (*q2 != '"') return false;

  out = "";
  out.reserve(q2 - q1 - 1);
  for (const char* p = q1 + 1; p < q2; ++p) {
    out += *p;
  }
  out.trim();
  return out.length() > 0;
}

static bool extract_json_array_field(const String& src, const char* key, String& out) {
  const int idx = hometiles_json::keyOffset(src.c_str(), static_cast<int>(src.length()), key);
  if (idx < 0) return false;
  int start = src.indexOf('[', idx);
  int end = src.indexOf(']', start);
  if (start < 0 || end < start) return false;
  out = src.substring(start + 1, end);
  out.trim();
  return out.length() > 0;
}

static bool extract_json_number_field(const String& src, const char* key, float& out) {
  return hometiles_json::number(src.c_str(), src.length(), key, &out);
}

static bool extract_json_number_field_cstr(const char* src, const char* key, float& out) {
  const char* colon = hometiles_json::colonBehindKey(src, key);
  if (!colon) return false;
  const char* start = colon + 1;
  while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') {
    ++start;
  }
  bool quoted = *start == '"';
  if (quoted) ++start;
  char* end = nullptr;
  float val = strtof(start, &end);
  if (!end || end == start) return false;
  if (quoted && *end != '"') return false;
  out = val;
  return true;
}

static bool extract_json_bool_field_cstr(const char* src, const char* key, bool& out) {
  const char* colon = hometiles_json::colonBehindKey(src, key);
  if (!colon) return false;
  const char* start = colon + 1;
  while (*start == ' ' || *start == '\t' || *start == '\r' || *start == '\n') {
    ++start;
  }
  if (strncmp(start, "true", 4) == 0) {
    out = true;
    return true;
  }
  if (strncmp(start, "false", 5) == 0) {
    out = false;
    return true;
  }
  if (*start == '"' && strncmp(start + 1, "true", 4) == 0) {
    out = true;
    return true;
  }
  if (*start == '"' && strncmp(start + 1, "false", 5) == 0) {
    out = false;
    return true;
  }
  return false;
}

static bool extract_json_object_field(const String& src, const char* key, String& out) {
  int begin = 0;
  int end = 0;
  if (!hometiles_json::objectSpan(src.c_str(), src.length(), key, &begin, &end)) {
    return false;
  }
  out = src.substring(begin, end);
  return true;
}

static bool extract_json_number_or_string_field(const String& src, const char* key, float& out) {
  // Most payloads carry only some of the fields: an absent key ends here.
  const int found = hometiles_json::keyOffset(src.c_str(), static_cast<int>(src.length()), key);
  if (found < 0) return false;
  if (hometiles_json::numberAt(src.c_str(), hometiles_json::valueBehindKey(src.c_str(), src.length(), found), &out)) {
    return true;
  }
  String text;
  if (!extract_json_string_field(src, key, text)) return false;
  text.trim();
  if (!text.length()) return false;
  text.replace(",", ".");
  char* end = nullptr;
  float val = strtof(text.c_str(), &end);
  if (!end || end == text.c_str()) return false;
  out = val;
  return true;
}

static String format_weather_temp(float temp, const String& unit) {
  String text = i18n::format_number(
      configManager.getConfig().language, temp, 1, true);
  if (unit.length()) {
    text += " ";
    text += unit;
  }
  return text;
}

static String format_weather_temp_value(float temp) {
  return i18n::format_number(
      configManager.getConfig().language, temp, 1, true);
}

static const char* weather_unit_gap() { return weather_tile::unit_gap(); }

static String format_weather_temp_unit(const String& unit) {
  return String(weather_unit_gap()) + (unit.length() ? unit : String("\xC2\xB0\x43"));
}

static const lv_font_t* weather_unit_font() {
#if defined(DEVICE_LAYOUT_1024X600)
  return LV_FONT_DEFAULT;
#else
  return FONT_SMALL;
#endif
}

static void position_tile_value_unit_centered(
    lv_obj_t* val_label, lv_obj_t* unit_label,
    lv_coord_t center_x, lv_coord_t y, lv_coord_t wrap_w) {
  lv_obj_update_layout(val_label);
  lv_obj_update_layout(unit_label);
  lv_coord_t val_w = lv_obj_get_width(val_label);
  lv_coord_t unit_w = lv_obj_get_width(unit_label);
  lv_coord_t total_w = val_w + unit_w;
  lv_coord_t x = center_x - (total_w / 2);
  if (x < 0) x = 0;
  if (x + total_w > wrap_w) x = wrap_w - total_w;
  lv_obj_set_pos(val_label, x, y);
  // The compact unit fonts share the value's top edge; a baseline-style
  // offset made the 480x480 pair look low below the day icon.
  lv_obj_set_pos(unit_label, x + val_w, y + weather_tile::kUnitYOffset);
}

static void decode_basic_json_escapes(String& text) {
  if (!text.length()) return;
  auto is_hex_digit = [](char c) -> bool {
    return (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
  };
  auto hex_value = [](char c) -> uint8_t {
    if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(10 + (c - 'a'));
    if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(10 + (c - 'A'));
    return 0;
  };
  auto append_utf8 = [](String& out, uint32_t codepoint) {
    if (codepoint <= 0x7F) {
      out += static_cast<char>(codepoint);
    } else if (codepoint <= 0x7FF) {
      out += static_cast<char>(0xC0 | (codepoint >> 6));
      out += static_cast<char>(0x80 | (codepoint & 0x3F));
    } else if (codepoint <= 0xFFFF) {
      out += static_cast<char>(0xE0 | (codepoint >> 12));
      out += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (codepoint & 0x3F));
    } else {
      out += static_cast<char>(0xF0 | (codepoint >> 18));
      out += static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F));
      out += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
      out += static_cast<char>(0x80 | (codepoint & 0x3F));
    }
  };

  String out;
  out.reserve(text.length());
  for (size_t i = 0; i < text.length(); ++i) {
    char c = text.charAt(i);
    if (c != '\\' || i + 1 >= text.length()) {
      out += c;
      continue;
    }

    char esc = text.charAt(i + 1);
    if (esc == 'u' && i + 5 < text.length() &&
        is_hex_digit(text.charAt(i + 2)) &&
        is_hex_digit(text.charAt(i + 3)) &&
        is_hex_digit(text.charAt(i + 4)) &&
        is_hex_digit(text.charAt(i + 5))) {
      uint16_t code = (static_cast<uint16_t>(hex_value(text.charAt(i + 2))) << 12) |
                      (static_cast<uint16_t>(hex_value(text.charAt(i + 3))) << 8) |
                      (static_cast<uint16_t>(hex_value(text.charAt(i + 4))) << 4) |
                      static_cast<uint16_t>(hex_value(text.charAt(i + 5)));
      i += 5;

      if (code >= 0xD800 && code <= 0xDBFF &&
          i + 6 < text.length() &&
          text.charAt(i + 1) == '\\' &&
          text.charAt(i + 2) == 'u' &&
          is_hex_digit(text.charAt(i + 3)) &&
          is_hex_digit(text.charAt(i + 4)) &&
          is_hex_digit(text.charAt(i + 5)) &&
          is_hex_digit(text.charAt(i + 6))) {
        uint16_t low = (static_cast<uint16_t>(hex_value(text.charAt(i + 3))) << 12) |
                       (static_cast<uint16_t>(hex_value(text.charAt(i + 4))) << 8) |
                       (static_cast<uint16_t>(hex_value(text.charAt(i + 5))) << 4) |
                       static_cast<uint16_t>(hex_value(text.charAt(i + 6)));
        if (low >= 0xDC00 && low <= 0xDFFF) {
          uint32_t codepoint = 0x10000 + (((code - 0xD800) << 10) | (low - 0xDC00));
          append_utf8(out, codepoint);
          i += 6;
          continue;
        }
      }

      append_utf8(out, code);
      continue;
    }

    switch (esc) {
      case '"': out += '"'; break;
      case '\\': out += '\\'; break;
      case '/': out += '/'; break;
      case 'b': out += '\b'; break;
      case 'f': out += '\f'; break;
      case 'n': out += '\n'; break;
      case 'r': out += '\r'; break;
      case 't': out += '\t'; break;
      default: out += esc; break;
    }
    ++i;
  }
  text = out;
}

static String weather_icon_from_condition(const String& condition) {
  String key = condition;
  key.trim();
  key.toLowerCase();
  if (!key.length()) return "";
  if (key == "clear-night") return "mdi:weather-night";
  if (key == "cloudy") return "mdi:weather-cloudy";
  if (key == "exceptional") return "mdi:alert-circle-outline";
  if (key == "fog") return "mdi:weather-fog";
  if (key == "hail") return "mdi:weather-hail";
  if (key == "lightning") return "mdi:weather-lightning";
  if (key == "lightning-rainy") return "mdi:weather-lightning-rainy";
  if (key == "partlycloudy") return "mdi:weather-partly-cloudy";
  if (key == "pouring") return "mdi:weather-pouring";
  if (key == "rainy") return "mdi:weather-rainy";
  if (key == "snowy") return "mdi:weather-snowy";
  if (key == "snowy-rainy") return "mdi:weather-snowy-rainy";
  if (key == "sunny") return "mdi:weather-sunny";
  if (key == "windy") return "mdi:weather-windy";
  if (key == "windy-variant") return "mdi:weather-windy-variant";
  return "";
}

static String weather_condition_display_label(const String& condition) {
  return i18n::weather_condition_label(configManager.getConfig().language, condition);
}

static String short_date_from_iso(const String& iso) {
  int dash1 = iso.indexOf('-');
  if (dash1 < 0) return "";
  int dash2 = iso.indexOf('-', dash1 + 1);
  if (dash2 < 0) return "";
  String mm = iso.substring(dash1 + 1, dash2);
  if (dash2 + 2 > iso.length()) return "";
  String dd = iso.substring(dash2 + 1, dash2 + 3);
  if (!dd.length() || !mm.length()) return "";
  return dd + "." + mm;
}

static bool parse_iso_date(const String& iso, int& y, int& m, int& d) {
  if (iso.length() < 10) return false;
  if (iso.charAt(4) != '-' || iso.charAt(7) != '-') return false;
  y = iso.substring(0, 4).toInt();
  m = iso.substring(5, 7).toInt();
  d = iso.substring(8, 10).toInt();
  return (y > 0 && m >= 1 && m <= 12 && d >= 1 && d <= 31);
}

static String weekday_from_iso(const String& iso) {
  return i18n::weather_weekday_short(configManager.getConfig().language, iso);
  int y = 0, m = 0, d = 0;
  if (!parse_iso_date(iso, y, m, d)) return "";
  int mm = m;
  int yy = y;
  if (mm < 3) {
    mm += 12;
    yy -= 1;
  }
  int K = yy % 100;
  int J = yy / 100;
  int h = (d + (13 * (mm + 1)) / 5 + K + (K / 4) + (J / 4) + (5 * J)) % 7;
  // h: 0=Saturday, 1=Sunday, 2=Monday, ...
  int dow = (h + 6) % 7;  // 0=Sunday, 1=Monday, ...
  static const char* kDaysDe[] = {"So", "Mo", "Di", "Mi", "Do", "Fr", "Sa"};
  if (dow < 0 || dow > 6) return "";
  return String(kDaysDe[dow]);
}

// The short "today" like the popup's buttons (French "Auj."): the day's
// texts set how many days fit (weather_forecast_text_width()).
static const char* weather_today_tile_label() {
  return i18n::weather_today_button_label(configManager.getConfig().language);
}

static bool get_local_today_date(String& date_out) {
  time_t now = time(nullptr);
  if (now < 1704067200) return false;

  struct tm local_tm;
  if (!localtime_r(&now, &local_tm)) return false;

  char date_buf[11];
  if (strftime(date_buf, sizeof(date_buf), "%Y-%m-%d", &local_tm) == 0) return false;
  date_out = date_buf;
  return true;
}

static String iso_date_add_days(const String& iso, int day_offset) {
  int y = 0, m = 0, d = 0;
  if (!parse_iso_date(iso, y, m, d)) return "";

  struct tm date_tm = {};
  date_tm.tm_year = y - 1900;
  date_tm.tm_mon = m - 1;
  date_tm.tm_mday = d + day_offset;
  date_tm.tm_hour = 12;

  time_t date_value = mktime(&date_tm);
  if (date_value < 0) return "";

  struct tm normalized_tm;
  if (!localtime_r(&date_value, &normalized_tm)) return "";

  char date_buf[11];
  if (strftime(date_buf, sizeof(date_buf), "%Y-%m-%d", &normalized_tm) == 0) return "";
  return date_buf;
}

static int iso_date_day_offset(const String& base_iso, const String& target_iso) {
  int base_y = 0, base_m = 0, base_d = 0;
  int target_y = 0, target_m = 0, target_d = 0;
  if (!parse_iso_date(base_iso, base_y, base_m, base_d) ||
      !parse_iso_date(target_iso, target_y, target_m, target_d)) {
    return -32768;
  }

  struct tm base_tm = {};
  base_tm.tm_year = base_y - 1900;
  base_tm.tm_mon = base_m - 1;
  base_tm.tm_mday = base_d;
  base_tm.tm_hour = 12;

  struct tm target_tm = {};
  target_tm.tm_year = target_y - 1900;
  target_tm.tm_mon = target_m - 1;
  target_tm.tm_mday = target_d;
  target_tm.tm_hour = 12;

  time_t base_value = mktime(&base_tm);
  time_t target_value = mktime(&target_tm);
  if (base_value < 0 || target_value < 0) return -32768;

  return static_cast<int>((target_value - base_value) / 86400);
}

static bool list_contains_mode(String list, const char* mode) {
  if (!mode || !*mode) return false;
  list.toLowerCase();
  list.replace("\"", "");
  int start = 0;
  while (start < list.length()) {
    int comma = list.indexOf(',', start);
    if (comma < 0) comma = list.length();
    String token = list.substring(start, comma);
    token.trim();
    if (token == mode) return true;
    start = comma + 1;
  }
  return false;
}

static bool is_color_mode(const String& mode) {
  return mode == "hs" ||
         mode == "rgb" ||
         mode == "xy" ||
         mode == "rgbw" ||
         mode == "rgbww";
}

static LightPopupInit build_popup_init_from_state(
    GridType grid_type,
    uint8_t tile_index,
    const Tile& tile,
    const SwitchState& state) {
  LightPopupInit init;
  init.entity_id = tile.sensor_entity;
  init.title = tile.title;
  String icon_name = tile.icon_name;
  bool icon_disabled = isMdiIconDisabled(icon_name);
  icon_name = normalizeMdiIconName(icon_name);
  if (!icon_disabled && !icon_name.length() && tile.sensor_entity.length()) {
    icon_name = normalizeMdiIconName(haBridgeConfig.findEntityIcon(tile.sensor_entity));
  }
  init.icon_name = icon_name;
  init.is_light = is_light_entity_id(tile.sensor_entity);
  init.available = state.available;
  init.keep_icon_white = false;
  init.has_tile_ref = true;
  init.tile_grid = static_cast<uint8_t>(grid_type);
  init.tile_index = tile_index;
  init.has_state = state.has_state;
  init.has_color = state.has_color;
  init.has_brightness = state.has_brightness;
  init.has_color_temp = state.has_color_temp;
  init.has_hs = state.has_hs;
  init.hs_h = state.hs_h;
  init.hs_s = state.hs_s;
  init.color_temp_kelvin = state.color_temp_kelvin;
  init.min_color_temp_kelvin = state.min_color_temp_kelvin;
  init.max_color_temp_kelvin = state.max_color_temp_kelvin;

  if (state.has_state) {
    init.is_on = state.is_on;
  } else if (state.has_brightness) {
    init.is_on = state.brightness_pct > 0;
  } else {
    init.is_on = true;
  }

  if (init.is_light) {
    init.supports_color = state.supports_color;
    init.supports_brightness = state.supports_brightness || state.supports_color;
    init.supports_temperature = state.supports_temperature;
  } else {
    init.supports_color = false;
    init.supports_brightness = false;
    init.supports_temperature = false;
  }

  if (state.has_color) {
    init.color = state.color;
  }
  if (state.has_brightness) {
    init.brightness_pct = state.brightness_pct;
  } else if (state.has_state && !state.is_on) {
    init.brightness_pct = 0;
  } else {
    init.brightness_pct = 100;
  }

  return init;
}

static SwitchState parse_switch_payload(const char* payload) {
  SwitchState out;
  if (!payload) return out;
  String text = payload;
  text.trim();
  if (!text.length()) return out;

  auto set_color_temp_kelvin = [&out](float raw_kelvin) {
    if (!isfinite(raw_kelvin) || raw_kelvin <= 0.0f) return;
    int kelvin = static_cast<int>(roundf(raw_kelvin));
    if (kelvin < 1) kelvin = 1;
    if (kelvin > 65535) kelvin = 65535;
    out.has_color_temp = true;
    out.color_temp_kelvin = static_cast<uint16_t>(kelvin);
    if (!out.supported_modes_known) out.supports_temperature = true;
  };

  auto set_color_temp_range = [&out](float raw_min_kelvin, float raw_max_kelvin) {
    if (!isfinite(raw_min_kelvin) || raw_min_kelvin <= 0.0f) {
      raw_min_kelvin = 2000.0f;
    }
    if (!isfinite(raw_max_kelvin) || raw_max_kelvin <= 0.0f) {
      raw_max_kelvin = 6535.0f;
    }
    int min_kelvin = static_cast<int>(roundf(raw_min_kelvin));
    int max_kelvin = static_cast<int>(roundf(raw_max_kelvin));
    if (min_kelvin < 1) min_kelvin = 1;
    if (max_kelvin < 1) max_kelvin = 1;
    if (min_kelvin > 65535) min_kelvin = 65535;
    if (max_kelvin > 65535) max_kelvin = 65535;
    if (min_kelvin > max_kelvin) {
      const int tmp = min_kelvin;
      min_kelvin = max_kelvin;
      max_kelvin = tmp;
    }
    out.min_color_temp_kelvin = static_cast<uint16_t>(min_kelvin);
    out.max_color_temp_kelvin = static_cast<uint16_t>(max_kelvin);
    if (!out.supported_modes_known) out.supports_temperature = true;
  };

  auto try_extract_color_temp = [&set_color_temp_kelvin](const String& source) {
    float color_temp_kelvin = 0.0f;
    if (extract_json_number_or_string_field(source, "color_temp_kelvin", color_temp_kelvin) ||
        extract_json_number_or_string_field(source, "kelvin", color_temp_kelvin)) {
      set_color_temp_kelvin(color_temp_kelvin);
      return true;
    }

    float color_temp_mired = 0.0f;
    if (extract_json_number_or_string_field(source, "color_temp", color_temp_mired)) {
      if (color_temp_mired > 0.0f) {
        set_color_temp_kelvin(floorf(1000000.0f / color_temp_mired));
        return true;
      }
    }

    return false;
  };

  auto try_extract_color_temp_range = [&set_color_temp_range](const String& source) {
    float min_kelvin = 2000.0f;
    float max_kelvin = 6535.0f;
    bool has_min_kelvin =
        extract_json_number_or_string_field(source, "min_color_temp_kelvin", min_kelvin);
    bool has_max_kelvin =
        extract_json_number_or_string_field(source, "max_color_temp_kelvin", max_kelvin);

    float min_mired = 0.0f;
    float max_mired = 0.0f;
    const bool has_min_mired =
        extract_json_number_or_string_field(source, "min_mireds", min_mired);
    const bool has_max_mired =
        extract_json_number_or_string_field(source, "max_mireds", max_mired);
    if (!has_min_kelvin && has_max_mired && max_mired > 0.0f) {
      min_kelvin = floorf(1000000.0f / max_mired);
      has_min_kelvin = true;
    }
    if (!has_max_kelvin && has_min_mired && min_mired > 0.0f) {
      max_kelvin = floorf(1000000.0f / min_mired);
      has_max_kelvin = true;
    }
    if (has_min_kelvin || has_max_kelvin) {
      set_color_temp_range(min_kelvin, max_kelvin);
      return true;
    }

    return false;
  };

  if (text.startsWith("{")) {
    bool state_unavailable = false;
    String state;
    if (extract_json_string_field(text, "state", state)) {
      String normalized_state = state;
      normalized_state.trim();
      normalized_state.toLowerCase();
      if (normalized_state == "unavailable") {
        state_unavailable = true;
        out.available = false;
      } else if (normalized_state == "unknown") {
        out.unknown = true;
      } else {
        out.has_state = parse_on_off(state, out.is_on);
      }
    }
    bool available = true;
    if (extract_json_bool_field_cstr(
            text.c_str(), "available", available)) {
      out.available = available;
    }
    if (state_unavailable) out.available = false;

    String supported_modes;
    if (extract_json_array_field(text, "supported_color_modes", supported_modes)) {
      out.supported_modes_known = true;
      bool has_brightness = list_contains_mode(supported_modes, "brightness");
      bool has_color = list_contains_mode(supported_modes, "hs") ||
                       list_contains_mode(supported_modes, "rgb") ||
                       list_contains_mode(supported_modes, "xy") ||
                       list_contains_mode(supported_modes, "rgbw") ||
                       list_contains_mode(supported_modes, "rgbww");
      bool has_temperature = list_contains_mode(supported_modes, "color_temp");
      bool has_onoff = list_contains_mode(supported_modes, "onoff");
      // In Home Assistant, every color and color-temperature mode is also
      // dimmable. The explicit capability list is authoritative; converted
      // state attributes such as rgb_color/hs_color are only current values.
      out.supports_brightness = has_brightness || has_color || has_temperature;
      out.supports_color = has_color;
      out.supports_temperature = has_temperature;
      out.supported_onoff_only =
          has_onoff && !has_brightness && !has_color && !has_temperature;
    }

    String color_mode;
    if (extract_json_string_field(text, "color_mode", color_mode)) {
      String mode = color_mode;
      mode.toLowerCase();
      // color_mode describes the currently active mode, not the complete
      // feature set. Use it only as a legacy fallback when HA did not provide
      // supported_color_modes.
      if (!out.supported_modes_known) {
        if (mode == "brightness") {
          out.supports_brightness = true;
          out.supported_onoff_only = false;
        }
        if (mode == "color_temp") {
          out.supports_temperature = true;
          out.supports_brightness = true;
          out.supported_onoff_only = false;
        }
        if (is_color_mode(mode)) {
          out.supports_color = true;
          out.supports_brightness = true;
          out.supported_onoff_only = false;
        }
        if (mode == "onoff") {
          out.supported_onoff_only = true;
        }
      }
    }

    float bright_pct = -1.0f;
    float bright_raw = -1.0f;
    if (extract_json_number_field(text, "brightness_pct", bright_pct)) {
      int pct = static_cast<int>(roundf(bright_pct));
      if (pct < 0) pct = 0;
      if (pct > 100) pct = 100;
      out.has_brightness = true;
      out.brightness_pct = static_cast<uint8_t>(pct);
    } else if (extract_json_number_field(text, "brightness", bright_raw)) {
      int pct = static_cast<int>(roundf((bright_raw / 255.0f) * 100.0f));
      if (pct < 0) pct = 0;
      if (pct > 100) pct = 100;
      out.has_brightness = true;
      out.brightness_pct = static_cast<uint8_t>(pct);
    }

    String color_text;
    if (extract_json_string_field(text, "color", color_text)) {
      uint32_t color = 0;
      if (parse_hex_color(color_text, color)) {
        out.has_color = true;
        out.color = color;
      }
    }

    if (!out.has_color) {
      String rgb_list;
      if (extract_json_array_field(text, "rgb_color", rgb_list)) {
        int r = 0, g = 0, b = 0;
        if (parse_rgb_list(rgb_list, r, g, b)) {
          out.has_color = true;
          out.color = clamp_rgb(r, g, b);
        }
      }
    }

    {
      String hs_list;
      if (extract_json_array_field(text, "hs_color", hs_list)) {
        float h = 0.0f, s = 0.0f;
        if (parse_hs_list(hs_list, h, s)) {
          out.has_hs = true;
          out.hs_h = h;
          out.hs_s = s;
          out.has_color = true;
          out.color = hs_to_rgb(h, s);
        }
      }
    }

    try_extract_color_temp(text);
    try_extract_color_temp_range(text);

    String attributes;
    if (extract_json_object_field(text, "attributes", attributes)) {
      if (extract_json_array_field(attributes, "supported_color_modes", supported_modes)) {
        out.supported_modes_known = true;
        bool has_brightness = list_contains_mode(supported_modes, "brightness");
        bool has_color = list_contains_mode(supported_modes, "hs") ||
                         list_contains_mode(supported_modes, "rgb") ||
                         list_contains_mode(supported_modes, "xy") ||
                         list_contains_mode(supported_modes, "rgbw") ||
                         list_contains_mode(supported_modes, "rgbww");
        bool has_temperature = list_contains_mode(supported_modes, "color_temp");
        bool has_onoff = list_contains_mode(supported_modes, "onoff");
        out.supports_brightness = has_brightness || has_color || has_temperature;
        out.supports_color = has_color;
        out.supports_temperature = has_temperature;
        out.supported_onoff_only =
            has_onoff && !has_brightness && !has_color && !has_temperature;
      }

      if (extract_json_string_field(attributes, "color_mode", color_mode)) {
        String mode = color_mode;
        mode.toLowerCase();
        if (!out.supported_modes_known) {
          if (mode == "brightness") {
            out.supports_brightness = true;
            out.supported_onoff_only = false;
          }
          if (mode == "color_temp") {
            out.supports_temperature = true;
            out.supports_brightness = true;
            out.supported_onoff_only = false;
          }
          if (is_color_mode(mode)) {
            out.supports_color = true;
            out.supports_brightness = true;
            out.supported_onoff_only = false;
          }
          if (mode == "onoff") {
            out.supported_onoff_only = true;
          }
        }
      }

      if (!out.has_brightness && extract_json_number_field(attributes, "brightness_pct", bright_pct)) {
        int pct = static_cast<int>(roundf(bright_pct));
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        out.has_brightness = true;
        out.brightness_pct = static_cast<uint8_t>(pct);
      } else if (!out.has_brightness && extract_json_number_field(attributes, "brightness", bright_raw)) {
        int pct = static_cast<int>(roundf((bright_raw / 255.0f) * 100.0f));
        if (pct < 0) pct = 0;
        if (pct > 100) pct = 100;
        out.has_brightness = true;
        out.brightness_pct = static_cast<uint8_t>(pct);
      }

      if (!out.has_color) {
        if (extract_json_string_field(attributes, "color", color_text)) {
          uint32_t color = 0;
          if (parse_hex_color(color_text, color)) {
            out.has_color = true;
            out.color = color;
          }
        }
      }

      if (!out.has_color) {
        String rgb_list;
        if (extract_json_array_field(attributes, "rgb_color", rgb_list)) {
          int r = 0, g = 0, b = 0;
          if (parse_rgb_list(rgb_list, r, g, b)) {
            out.has_color = true;
            out.color = clamp_rgb(r, g, b);
          }
        }
      }

      {
        String hs_list;
        if (extract_json_array_field(attributes, "hs_color", hs_list)) {
          float h = 0.0f, s = 0.0f;
          if (parse_hs_list(hs_list, h, s)) {
            out.has_hs = true;
            out.hs_h = h;
            out.hs_s = s;
            out.has_color = true;
            out.color = hs_to_rgb(h, s);
          }
        }
      }

      try_extract_color_temp(attributes);
      try_extract_color_temp_range(attributes);
    }
  }

  if (text.equalsIgnoreCase("unavailable")) {
    out.available = false;
  }
  if (!out.has_state) {
    out.has_state = parse_on_off(text, out.is_on);
  }

  if (!out.has_color) {
    uint32_t color = 0;
    if (parse_hex_color(text, color)) {
      out.has_color = true;
      out.color = color;
    } else if (text.startsWith("rgb(") && text.endsWith(")")) {
      String list = text.substring(4, text.length() - 1);
      int r = 0, g = 0, b = 0;
      if (parse_rgb_list(list, r, g, b)) {
        out.has_color = true;
        out.color = clamp_rgb(r, g, b);
      }
    }
  }

  if (!out.has_state && out.has_color) {
    out.has_state = true;
    out.is_on = true;
  }
  if (!out.has_state && out.has_brightness) {
    out.has_state = true;
    out.is_on = out.brightness_pct > 0;
  }
  if (!out.has_state && out.has_color_temp) {
    out.has_state = true;
    out.is_on = true;
  }

  // Legacy payloads did not always include supported_color_modes. Keep the
  // old value-based detection only for those payloads. Modern HA payloads can
  // contain converted rgb_color/hs_color values even for CCT-only lights.
  if (!out.supported_modes_known) {
    if (out.has_color || out.has_hs) {
      out.supports_color = true;
    }
    if (out.has_color_temp) {
      out.supports_temperature = true;
    }
    if (out.has_brightness || out.supports_color || out.supports_temperature) {
      out.supports_brightness = true;
      out.supported_onoff_only = false;
    }
  }
  if (out.supports_color) {
    out.supports_brightness = true;
    out.supported_onoff_only = false;
  }

  return out;
}

static bool switch_tile_visual_state_equal(const SwitchState& left,
                                           const SwitchState& right) {
  return left.available == right.available &&
         left.has_state == right.has_state &&
         left.is_on == right.is_on &&
         left.has_color == right.has_color &&
         (!left.has_color || left.color == right.color) &&
         left.has_color_temp == right.has_color_temp &&
         (!left.has_color_temp ||
          left.color_temp_kelvin == right.color_temp_kelvin) &&
         left.supports_color == right.supports_color &&
         left.supports_brightness == right.supports_brightness &&
         left.supports_temperature == right.supports_temperature &&
         left.supported_modes_known == right.supported_modes_known &&
         left.supported_onoff_only == right.supported_onoff_only &&
         left.unknown == right.unknown;
}

static bool switch_state_has_update(const SwitchState& state) {
  return !state.available || state.has_state || state.unknown || state.has_color ||
         state.has_brightness || state.has_color_temp || state.supports_color ||
         state.supports_brightness || state.supports_temperature;
}

// The Switch tile's icon color for a state: the light color (or the Kelvin
// color of CCT-only lights, else amber) while on, grey while off or
// unavailable.
uint32_t switch_state_icon_color(const SwitchState& state) {
  if (!state.available) return ui_theme::icon_unavailable();
  if (state.has_state && !state.is_on) return ui_theme::icon_off();
  uint32_t rgb = state.has_color ? state.color : 0xFFD54F;
  if (state.supports_temperature && !state.supports_color && state.has_color_temp) {
    rgb = lv_color_to_u32(light_color_from_temperature_kelvin(state.color_temp_kelvin)) & 0xFFFFFF;
  }
  // A light's color as Home Assistant shows it, the same on the tile and in
  // its popup, white light in its light grey (tone_color::ha_light_color):
  // the light theme since 2026-10-10 ("genau so wie in HA"), the dark theme
  // since 2026-10-26 (#130: below 40 % saturation raised to 40 %, so 4400 K
  // fills like 4000 K).
  return tone_color::ha_light_color(rgb);
}

bool switch_payload_icon_color(const char* payload, uint32_t& rgb, bool* active) {
  if (!payload || !*payload) return false;
  const SwitchState state = parse_switch_payload(payload);
  if (!state.available || !state.has_state) return false;
  rgb = switch_state_icon_color(state);
  if (active) *active = state.is_on;
  return true;
}

static void apply_switch_tile_state(GridType grid_type, uint8_t grid_index,
                                    SwitchState state) {
  if (grid_index >= TILES_PER_GRID) return;
  SwitchTileWidgets* target = g_tab0_switches;
  SwitchState* state_target = g_tab0_switch_states;
  if (grid_type == GridType::SCREENSAVER) {
    target = g_screensaver_switches;
    state_target = g_screensaver_switch_states;
  } else if (grid_type == GridType::TAB1) {
    target = g_tab1_switches;
    state_target = g_tab1_switch_states;
  } else if (grid_type == GridType::TAB2) {
    target = g_tab2_switches;
    state_target = g_tab2_switch_states;
  }

  SwitchState prev = state_target[grid_index];
  if (!state.supported_modes_known && prev.supported_modes_known) {
    state.supported_modes_known = true;
    state.supported_onoff_only = prev.supported_onoff_only;
    state.supports_color = prev.supports_color;
    state.supports_brightness = prev.supports_brightness;
    state.supports_temperature = prev.supports_temperature;
  }
  if (!state.supported_modes_known) {
    if (!state.supports_color && prev.supports_color) {
      state.supports_color = true;
    }
    if (!state.supports_brightness && prev.supports_brightness) {
      state.supports_brightness = true;
    }
    if (!state.supports_temperature && prev.supports_temperature) {
      state.supports_temperature = true;
    }
  }
  if (state.supports_color) {
    state.supports_brightness = true;
  }

  if (!state.has_color && prev.has_color && !state.supported_onoff_only) {
    state.has_color = true;
    state.color = prev.color;
  }

  const Tile* tile_ptr = tile_renderer_get_tile_config(grid_type, grid_index);
  if (!tile_ptr) return;
  const Tile& tile = *tile_ptr;
  const String& entity_id = tile.sensor_entity;
  const bool is_light_entity = is_light_entity_id(entity_id);
  if (is_light_entity) {
    if (state.supported_modes_known && state.supported_onoff_only) {
      state.supports_color = false;
      state.supports_brightness = false;
      state.supports_temperature = false;
    }
  }

  // Brightness-only state echoes do not alter an icon button. This matters
  // when the same entity is present several times: keep every state cache and
  // the bound popup current, but do not invalidate every duplicate tile.
  // Header layouts show the brightness in their state line and dimmer.
  SwitchTileWidgets& widgets = target[grid_index];
  // State colors follow the tile's surface (tile_surface, tile_icon_disc.h).
  const ui_theme::SurfaceScope surface = tile_surface::scope(widgets.icon_label ? widgets.icon_label : widgets.title_label);
  const bool shows_level = widgets.view != nullptr;
  const bool tile_visual_unchanged =
      switch_tile_visual_state_equal(prev, state) &&
      (!shows_level || (prev.has_brightness == state.has_brightness &&
                        (!state.has_brightness || prev.brightness_pct == state.brightness_pct)));
  state_target[grid_index] = state;

  if (tile.sensor_entity.length()) {
    LightPopupInit init = build_popup_init_from_state(grid_type, grid_index, tile, state);
    update_light_popup(init);
  }
  if (tile_visual_unchanged) return;
  if (!widgets.icon_label && !widgets.title_label && !widgets.view) return;

  // CCT-only lights use the same Kelvin color as the popup instead of the
  // fixed yellow default used for simple on/off lights. A held tile colors
  // its icon for its own on/off, like its bar.
  SwitchState shown = state;
  bool held_on = false;
  if (state.available && switch_tile_held_on(widgets, held_on)) {
    shown.has_state = true;
    shown.is_on = held_on;
  }
  switch_tile_show_state(widgets, tile, state, switch_state_icon_color(shown));
}

void update_switch_tile_state(GridType grid_type, uint8_t grid_index,
                              const char* payload) {
  if (grid_index >= TILES_PER_GRID || !payload) return;
  SwitchState state = parse_switch_payload(payload);
  if (!switch_state_has_update(state)) return;
  apply_switch_tile_state(grid_type, grid_index, state);
}

static uint64_t capture_switch_update_targets(GridType grid_type,
                                              uint64_t grid_indices,
                                              String& entity_id) {
  entity_id.remove(0);
  uint64_t verified_indices = 0;
  for (uint8_t grid_index = 0; grid_index < TILES_PER_GRID; ++grid_index) {
    const uint64_t bit = uint64_t{1} << grid_index;
    if ((grid_indices & bit) == 0) continue;

    const Tile* tile = tile_renderer_get_tile_config(grid_type, grid_index);
    if (!tile || tile->type != TILE_SWITCH || !tile->sensor_entity.length()) {
      continue;
    }
    if (!entity_id.length()) {
      entity_id = tile->sensor_entity;
    }
    if (!tile->sensor_entity.equalsIgnoreCase(entity_id)) {
      continue;
    }
    verified_indices |= bit;
  }
  return verified_indices;
}

static void enqueue_switch_update(GridType grid_type, uint64_t grid_indices,
                                  const String& entity_id,
                                  bool require_entity_match,
                                  const char* payload) {
  if (grid_indices == 0 || !payload) return;
  const uint32_t layout_generation = switch_layout_generation(grid_type);
  if (layout_generation == 0) return;

  uint8_t idx = g_switch_tail;
  while (idx != g_switch_head) {
    SwitchUpdate& pending = g_switch_queue[idx];
    const bool same_target =
        pending.require_entity_match == require_entity_match &&
        (require_entity_match
             ? pending.entity_id.equalsIgnoreCase(entity_id)
             : pending.grid_indices == grid_indices);
    if (pending.valid && pending.grid_type == grid_type && same_target) {
      // Replacing the complete target set also handles a partly applied
      // batch. Every currently bound duplicate receives only the newest
      // payload, parsed once when processing resumes.
      pending.grid_indices = grid_indices;
      pending.entity_id = entity_id;
      pending.payload = String(payload);
      pending.layout_generation = layout_generation;
      pending.parsed = false;
      return;
    }
    idx = (idx + 1) % SWITCH_QUEUE_SIZE;
  }

  uint8_t next_head = (g_switch_head + 1) % SWITCH_QUEUE_SIZE;
  if (next_head == g_switch_tail) {
    if ((g_switch_overflow_count++ % 10) == 0) {
      Serial.println("[Queue] Full; replacing the oldest switch update");
    }
    g_switch_queue[g_switch_tail].entity_id = static_cast<const char*>(nullptr);
    g_switch_queue[g_switch_tail].payload = static_cast<const char*>(nullptr);
    g_switch_queue[g_switch_tail].valid = false;
    g_switch_tail = (g_switch_tail + 1) % SWITCH_QUEUE_SIZE;
  }

  SwitchUpdate& update = g_switch_queue[g_switch_head];
  update.grid_type = grid_type;
  update.grid_indices = grid_indices;
  update.entity_id = entity_id;
  update.payload = String(payload);
  update.layout_generation = layout_generation;
  update.require_entity_match = require_entity_match;
  update.parsed = false;
  update.valid = true;
  g_switch_head = next_head;
}

void queue_switch_tile_updates(GridType grid_type, uint64_t grid_indices,
                               const char* payload) {
  if (grid_indices == 0 || !payload) return;

  String entity_id;
  grid_indices =
      capture_switch_update_targets(grid_type, grid_indices, entity_id);
  if (grid_indices == 0 || !entity_id.length()) return;
  enqueue_switch_update(grid_type, grid_indices, entity_id, true, payload);
}

void queue_switch_tile_update(GridType grid_type, uint8_t grid_index,
                              const char* payload) {
  if (grid_index >= TILES_PER_GRID || !payload) return;
  // Cache preloading can render a hidden folder while another folder remains
  // the active TileConfig. Preserve that established single-slot path instead
  // of resolving the entity through the active config. The captured layout
  // generation still prevents delivery after the widget array is replaced.
  enqueue_switch_update(grid_type, uint64_t{1} << grid_index, String(), false,
                        payload);
}

void process_switch_update_queue(uint8_t max_updates) {
  uint8_t processed = 0;
  while (g_switch_tail != g_switch_head) {
    if (max_updates != 0 && processed >= max_updates) return;

    SwitchUpdate& upd = g_switch_queue[g_switch_tail];
    if (!upd.valid) {
      g_switch_tail = (g_switch_tail + 1) % SWITCH_QUEUE_SIZE;
      continue;
    }

    if (upd.layout_generation != switch_layout_generation(upd.grid_type)) {
      // A full rebuild or cached-grid restore replaced the widget bindings
      // while this entry waited. Drop it before parsing or applying.
      upd.grid_indices = 0;
    }

    if (upd.grid_indices != 0 && !upd.parsed) {
      upd.parsed_state = parse_switch_payload(upd.payload.c_str());
      upd.payload_hash = fnv1a_hash(upd.payload.c_str());
      upd.parsed = true;
      if (!switch_state_has_update(upd.parsed_state)) {
        upd.grid_indices = 0;
      }
    }

    for (uint8_t grid_index = 0;
         grid_index < TILES_PER_GRID && upd.grid_indices != 0;
         ++grid_index) {
      const uint64_t bit = uint64_t{1} << grid_index;
      if ((upd.grid_indices & bit) == 0) continue;

      // Consume the bit even if it became stale. Layout/folder replacement
      // can happen while an entry is waiting; never apply the old entity's
      // state to the tile that now occupies the same slot.
      upd.grid_indices &= ~bit;
      if (upd.require_entity_match) {
        const Tile* tile =
            tile_renderer_get_tile_config(upd.grid_type, grid_index);
        if (!tile || tile->type != TILE_SWITCH ||
            !tile->sensor_entity.equalsIgnoreCase(upd.entity_id)) {
          continue;
        }
      }

      apply_switch_tile_state(upd.grid_type, grid_index, upd.parsed_state);
      SwitchTileWidgets& widgets = tile_renderer_get_switch_widgets(upd.grid_type)[grid_index];
      widgets.applied_hash = upd.payload_hash;
      widgets.applied = tile_renderer_get_switch_states(upd.grid_type)[grid_index];
      ++processed;
      if (max_updates != 0 && processed >= max_updates &&
          upd.grid_indices != 0) {
        // Keep this parsed entry at the queue tail. The next call resumes its
        // remaining slots without parsing or allocating the payload again.
        return;
      }
    }

    if (upd.grid_indices != 0) continue;
    upd.valid = false;
    upd.parsed = false;
    upd.require_entity_match = false;
    upd.layout_generation = 0;
    // Consumed slots are not a state cache. clear/remove and empty-string
    // assignments retain Arduino String capacity, including large HA payloads.
    upd.entity_id = static_cast<const char*>(nullptr);
    upd.payload = static_cast<const char*>(nullptr);
    g_switch_tail = (g_switch_tail + 1) % SWITCH_QUEUE_SIZE;
  }
}

static void climate_copy_text(char* dest, size_t dest_size, const String& value) {
  if (!dest || dest_size == 0) return;
  size_t len = value.length();
  if (len >= dest_size) len = dest_size - 1;
  memcpy(dest, value.c_str(), len);
  dest[len] = '\0';
}

static void climate_normalize_modes(String& modes) {
  modes.replace("[", "");
  modes.replace("]", "");
  modes.replace("\"", "");
  modes.replace("'", "");
  modes.replace(" ", "");
  modes.trim();
  modes.toLowerCase();
}

static uint8_t climate_modes_mask(const String& normalized_modes) {
  uint8_t mask = 0;
  int start = 0;
  while (start <= normalized_modes.length()) {
    int comma = normalized_modes.indexOf(',', start);
    if (comma < 0) comma = normalized_modes.length();
    const String mode = normalized_modes.substring(start, comma);
    if (mode == "off") mask |= CLIMATE_MODE_OFF;
    else if (mode == "heat") mask |= CLIMATE_MODE_HEAT;
    else if (mode == "cool") mask |= CLIMATE_MODE_COOL;
    else if (mode == "heat_cool") mask |= CLIMATE_MODE_HEAT_COOL;
    else if (mode == "auto") mask |= CLIMATE_MODE_AUTO;
    else if (mode == "dry") mask |= CLIMATE_MODE_DRY;
    else if (mode == "fan_only") mask |= CLIMATE_MODE_FAN_ONLY;
    if (comma >= normalized_modes.length()) break;
    start = comma + 1;
  }
  return mask;
}

static uint8_t climate_preset_id(String preset) {
  preset.trim();
  preset.toLowerCase();
  for (uint8_t id = 0; id < 8; ++id) {
    if (preset == climatePresetName(id)) return id;
  }
  return 0xFF;
}

static uint8_t climate_preset_modes_mask(const String& normalized_modes) {
  uint8_t mask = 0;
  int start = 0;
  while (start <= normalized_modes.length()) {
    int comma = normalized_modes.indexOf(',', start);
    if (comma < 0) comma = normalized_modes.length();
    const uint8_t id =
        climate_preset_id(normalized_modes.substring(start, comma));
    if (id < 8) mask |= (1U << id);
    if (comma >= normalized_modes.length()) break;
    start = comma + 1;
  }
  return mask;
}

// Keep every option Home Assistant lists (vendor modes such as "1" or
// "Silent" included); only the JSON array syntax is removed. Names keep inner
// spaces and are lowercased like the current mode. Options that do not fit
// the bounded buffer are left out.
static void climate_copy_mode_list(char* out, size_t out_size, String modes) {
  modes.replace("[", "");
  modes.replace("]", "");
  modes.replace("\"", "");
  String csv;
  int start = 0;
  while (start <= modes.length()) {
    int comma = modes.indexOf(',', start);
    if (comma < 0) comma = modes.length();
    String mode = modes.substring(start, comma);
    mode.trim();
    mode.toLowerCase();
    const size_t needed = csv.length() + mode.length() + (csv.length() ? 1 : 0);
    if (mode.length() && needed < out_size) {
      if (csv.length()) csv += ',';
      csv += mode;
    }
    if (comma >= modes.length()) break;
    start = comma + 1;
  }
  climate_copy_text(out, out_size, csv);
}

static ClimateState parse_climate_payload(const char* payload) {
  ClimateState out;
  if (!payload) return out;
  String json(payload);
  json.trim();
  if (!json.startsWith("{")) return out;

  auto parse_source = [&](const String& source) {
    String text;
    if (extract_json_string_field(source, "hvac_mode", text) ||
        extract_json_string_field(source, "state", text)) {
      text.trim();
      text.toLowerCase();
      climate_copy_text(out.hvac_mode, sizeof(out.hvac_mode), text);
    }
    if (extract_json_string_field(source, "hvac_action", text)) {
      text.trim();
      text.toLowerCase();
      climate_copy_text(out.hvac_action, sizeof(out.hvac_action), text);
    }
    if (extract_json_string_field(source, "preset_mode", text)) {
      out.preset_mode_id = climate_preset_id(text);
    }
    if (extract_json_string_field(source, "fan_mode", text)) {
      text.trim();
      text.toLowerCase();
      climate_copy_text(out.fan_mode, sizeof(out.fan_mode), text);
    }
    if (extract_json_string_field(source, "swing_mode", text)) {
      text.trim();
      text.toLowerCase();
      climate_copy_text(out.swing_mode, sizeof(out.swing_mode), text);
    }
    if (extract_json_string_field(source, "swing_horizontal_mode", text)) {
      text.trim();
      text.toLowerCase();
      climate_copy_text(
          out.swing_horizontal_mode, sizeof(out.swing_horizontal_mode), text);
    }
    if (extract_json_string_field(source, "temperature_unit", text) ||
        extract_json_string_field(source, "unit_of_measurement", text)) {
      text.trim();
      decode_basic_json_escapes(text);
      climate_copy_text(out.temperature_unit, sizeof(out.temperature_unit), text);
    }

    bool available = true;
    if (extract_json_bool_field_cstr(
            source.c_str(), "available", available)) {
      out.available = available;
    }

    String modes;
    if (extract_json_array_field(source, "hvac_modes", modes)) {
      climate_normalize_modes(modes);
      out.hvac_modes_mask = climate_modes_mask(modes);
    }
    if (extract_json_array_field(source, "preset_modes", modes)) {
      climate_normalize_modes(modes);
      out.preset_modes_mask = climate_preset_modes_mask(modes);
    }
    if (extract_json_array_field(source, "fan_modes", modes)) {
      climate_copy_mode_list(out.fan_modes, sizeof(out.fan_modes), modes);
    }
    if (extract_json_array_field(source, "swing_modes", modes)) {
      climate_copy_mode_list(out.swing_modes, sizeof(out.swing_modes), modes);
    }
    if (extract_json_array_field(source, "swing_horizontal_modes", modes)) {
      climate_copy_mode_list(out.swing_horizontal_modes,
                             sizeof(out.swing_horizontal_modes), modes);
    }

    float number = 0.0f;
    if (extract_json_number_or_string_field(
            source, "supported_features", number) &&
        isfinite(number) && number >= 0.0f) {
      out.has_supported_features = true;
      out.supported_features = static_cast<uint16_t>(
          number > 65535.0f ? 65535U : lroundf(number));
    }
    if (extract_json_number_or_string_field(source, "current_temperature", number)) {
      out.has_current_temperature = true;
      out.current_temperature = number;
    }
    if (extract_json_number_or_string_field(source, "current_humidity", number)) {
      out.has_current_humidity = true;
      out.current_humidity = number;
    }
    if (extract_json_number_or_string_field(source, "target_humidity", number) ||
        extract_json_number_or_string_field(source, "humidity", number)) {
      out.has_target_humidity = true;
      out.target_humidity = number;
    }
    if (extract_json_number_or_string_field(source, "temperature", number)) {
      out.has_target_temperature = true;
      out.target_temperature = number;
    }
    if (extract_json_number_or_string_field(source, "target_temp_low", number)) {
      out.has_target_range = true;
      out.target_temp_low = number;
    }
    if (extract_json_number_or_string_field(source, "target_temp_high", number)) {
      out.has_target_range = true;
      out.target_temp_high = number;
    }
    if (extract_json_number_or_string_field(source, "min_temp", number)) {
      out.min_temp = number;
    }
    if (extract_json_number_or_string_field(source, "max_temp", number)) {
      out.max_temp = number;
    }
    if (extract_json_number_or_string_field(source, "min_humidity", number)) {
      out.min_humidity = number;
    }
    if (extract_json_number_or_string_field(source, "max_humidity", number)) {
      out.max_humidity = number;
    }
    if (extract_json_number_or_string_field(source, "target_temp_step", number) ||
        extract_json_number_or_string_field(source, "precision", number)) {
      out.target_temp_step = number;
    }
    if (extract_json_number_or_string_field(
            source, "target_humidity_step", number)) {
      out.target_humidity_step = number;
    }
  };

  parse_source(json);
  String attributes;
  if (extract_json_object_field(json, "attributes", attributes)) {
    parse_source(attributes);
  }

  if (out.max_temp <= out.min_temp) {
    out.min_temp = 7.0f;
    out.max_temp = 35.0f;
  }
  if (out.target_temp_step <= 0.0f || out.target_temp_step > 10.0f) {
    out.target_temp_step = 0.5f;
  }
  if (out.target_humidity_step <= 0.0f ||
      out.target_humidity_step > 100.0f) {
    out.target_humidity_step = 1.0f;
  }
  if (out.max_humidity <= out.min_humidity) {
    out.min_humidity = 30.0f;
    out.max_humidity = 99.0f;
  }
  if (!out.temperature_unit[0]) {
    climate_copy_text(
        out.temperature_unit, sizeof(out.temperature_unit),
        String("\xC2\xB0") + "C");
  }
  if (strcmp(out.hvac_mode, "unavailable") == 0) {
    out.available = false;
  }
  out.valid = !out.available || out.hvac_mode[0] || out.hvac_action[0] ||
              out.has_current_temperature || out.has_target_temperature ||
              out.has_current_humidity || out.has_target_humidity ||
              out.has_target_range;
  return out;
}

String climate_tile_base_icon(const Tile& tile) {
  if (isMdiIconDisabled(tile.icon_name)) return "";
  String icon = normalizeMdiIconName(tile.icon_name);
  if (!icon.length() && tile.sensor_entity.length()) {
    icon = normalizeMdiIconName(
        haBridgeConfig.findEntityIcon(tile.sensor_entity));
  }
  if (!icon.length()) icon = "thermostat";
  return icon;
}

String climate_visual_icon(
    const ClimateState& state, const String& base_icon) {
  const char* action = state.hvac_action;
  if (strcmp(action, "heating") == 0 ||
      strcmp(action, "preheating") == 0) return "fire";
  if (strcmp(action, "cooling") == 0) return "snowflake";
  if (strcmp(action, "drying") == 0) return "water-percent";
  if (strcmp(action, "fan") == 0) return "fan";
  if (strcmp(action, "defrosting") == 0) return "snowflake-melt";

  String fallback = base_icon.length() ? base_icon : String("thermostat");
  if (strcmp(action, "idle") == 0) {
    if (strcmp(state.hvac_mode, "heat") == 0) return "fire";
    if (strcmp(state.hvac_mode, "cool") == 0) return "snowflake";
    if (strcmp(state.hvac_mode, "dry") == 0) return "water-percent";
    if (strcmp(state.hvac_mode, "fan_only") == 0) return "fan";
    if (strcmp(state.hvac_mode, "heat_cool") == 0) {
      return "sun-snowflake-variant";
    }
    if (strcmp(state.hvac_mode, "auto") == 0) return "thermostat-auto";
  }
  if (strcmp(action, "off") == 0 ||
      strcmp(state.hvac_mode, "off") == 0 || action[0]) {
    return fallback;
  }
  if (strcmp(state.hvac_mode, "heat") == 0) return "fire";
  if (strcmp(state.hvac_mode, "cool") == 0) return "snowflake";
  if (strcmp(state.hvac_mode, "dry") == 0) return "water-percent";
  if (strcmp(state.hvac_mode, "fan_only") == 0) return "fan";
  if (strcmp(state.hvac_mode, "heat_cool") == 0) {
    return "sun-snowflake-variant";
  }
  if (strcmp(state.hvac_mode, "auto") == 0) return "thermostat-auto";
  return fallback;
}

uint32_t climate_visual_color(const ClimateState& state) {
  // Unavailable: the light theme's faint grey, the dark theme's inactive one.
  if (!state.available) return ui_theme::light() ? ui_theme::icon_unavailable() : ui_theme::icon_inactive();
  return climate_visuals::state_foreground_color(
      state.hvac_mode, state.hvac_action);
}

bool climate_payload_icon_color(const char* payload, uint32_t& rgb, bool* active) {
  if (!payload || !*payload) return false;
  const ClimateState state = parse_climate_payload(payload);
  if (!state.valid || !state.available) return false;
  rgb = climate_visual_color(state);
  if (active) *active = climate_visuals::state_active(state.hvac_mode, state.hvac_action);
  return true;
}

static ClimatePopupInit build_climate_popup_init(
    GridType grid_type, uint8_t grid_index, const ClimateState& state) {
  ClimatePopupInit init;
  const Tile* tile = tile_renderer_get_tile_config(grid_type, grid_index);
  if (!tile) return init;
  init.entity_id = tile->sensor_entity;
  init.title = tile->title.length()
                   ? tile->title
                   : haBridgeConfig.findSensorName(tile->sensor_entity);
  if (!init.title.length()) init.title = tile->sensor_entity;
  String configured_icon = normalizeMdiIconName(tile->icon_name);
  init.icon_visible = !isMdiIconDisabled(tile->icon_name);
  init.dynamic_icon = init.icon_visible && !configured_icon.length();
  init.available = state.available;
  init.has_supported_features = state.has_supported_features;
  init.supported_features = state.supported_features;
  init.icon_name = climate_tile_base_icon(*tile);
  init.hvac_mode = state.hvac_mode;
  init.hvac_action = state.hvac_action;
  init.hvac_modes = climateHvacModesCsv(state.hvac_modes_mask);
  init.preset_mode = climatePresetName(state.preset_mode_id);
  init.preset_modes = climatePresetModesCsv(state.preset_modes_mask);
  init.fan_mode = state.fan_mode;
  init.fan_modes = state.fan_modes;
  init.swing_mode = state.swing_mode;
  init.swing_modes = state.swing_modes;
  init.swing_horizontal_mode = state.swing_horizontal_mode;
  init.swing_horizontal_modes = state.swing_horizontal_modes;
  init.temperature_unit = state.temperature_unit;
  init.current_temperature = state.current_temperature;
  init.current_humidity = state.current_humidity;
  init.target_temperature = state.target_temperature;
  init.target_humidity = state.target_humidity;
  init.target_temp_low = state.target_temp_low;
  init.target_temp_high = state.target_temp_high;
  init.min_temp = state.min_temp;
  init.max_temp = state.max_temp;
  init.min_humidity = state.min_humidity;
  init.max_humidity = state.max_humidity;
  init.target_temp_step = state.target_temp_step;
  init.target_humidity_step = state.target_humidity_step;
  init.has_current_temperature = state.has_current_temperature;
  init.has_current_humidity = state.has_current_humidity;
  init.has_target_temperature = state.has_target_temperature;
  init.has_target_humidity = state.has_target_humidity;
  init.has_target_range = state.has_target_range;
  return init;
}

static void update_climate_tile_state(
    GridType grid_type, uint8_t grid_index, const char* payload) {
  if (grid_index >= TILES_PER_GRID || !payload) return;
  ClimateTileWidgets* widgets = tile_renderer_get_climate_widgets(grid_type);
  ClimateState* states = tile_renderer_get_climate_states(grid_type);
  if (!states) return;
  ClimateTileWidgets& widget = widgets[grid_index];
  // State colors follow the tile's surface (tile_surface, tile_icon_disc.h).
  const ui_theme::SurfaceScope surface = tile_surface::scope(widget.icon_label ? widget.icon_label : widget.value_label);

  const uint32_t payload_hash = fnv1a_hash(payload);
  if (widget.last_payload_hash == payload_hash) {
    refresh_climate_tile_content(
        grid_type, grid_index, states[grid_index]);
    return;
  }

  ClimateState state = parse_climate_payload(payload);
  if (!state.valid) return;
  const bool kept_optimistic_target =
      reconcile_climate_mini_target_state(
          grid_type, grid_index, state);
  states[grid_index] = state;
  // Do not cache a stale payload whose target fields were replaced by the
  // local optimistic value. It must be parsed again after the protection
  // window if Home Assistant did not acknowledge the command.
  widget.last_payload_hash =
      kept_optimistic_target ? 0 : payload_hash;

  if (widget.value_label) {
    // The unit a step smaller after the number (value_unit.h).
    const String value = state.has_current_temperature
                             ? i18n::format_number(
                                   configManager.getConfig().language,
                                   state.current_temperature,
                                   1)
                             : String("--");
    value_unit::show(widget.value_label, value,
                     state.has_current_temperature
                         ? String(state.temperature_unit[0] ? state.temperature_unit
                                                            : "\xC2\xB0"
                                                              "C")
                         : String());
  }
  refresh_climate_tile_content(grid_type, grid_index, state);
  if (widget.icon_label) {
    if (widget.dynamic_icon) {
      const Tile* tile =
          tile_renderer_get_tile_config(grid_type, grid_index);
      const String base_icon =
          tile ? climate_tile_base_icon(*tile) : String("thermostat");
      String icon = getMdiChar(climate_visual_icon(state, base_icon));
      if (!icon.length()) icon = getMdiChar("thermostat");
      tile_rule_icon::set_glyph(widget.icon_label, icon.c_str());
    }
    tile_icon_disc::set_icon_color(
        widget.icon_label, lv_color_hex(climate_visual_color(state)));
  }

  ClimatePopupInit init = build_climate_popup_init(grid_type, grid_index, state);
  update_climate_popup(init);
}

struct ClimateUpdate {
  GridType grid_type;
  uint8_t grid_index = 0;
  String payload;
  bool valid = false;
};

static constexpr uint8_t CLIMATE_QUEUE_SIZE = 16;
static ClimateUpdate g_climate_queue[CLIMATE_QUEUE_SIZE];

void queue_climate_tile_update(
    GridType grid_type, uint8_t grid_index, const char* payload) {
  if (grid_index >= TILES_PER_GRID || !payload) return;
  uint8_t idx = g_climate_tail;
  while (idx != g_climate_head) {
    ClimateUpdate& pending = g_climate_queue[idx];
    if (pending.valid && pending.grid_type == grid_type &&
        pending.grid_index == grid_index) {
      pending.payload = payload;
      return;
    }
    idx = (idx + 1) % CLIMATE_QUEUE_SIZE;
  }

  const uint8_t next = (g_climate_head + 1) % CLIMATE_QUEUE_SIZE;
  if (next == g_climate_tail) {
    g_climate_queue[g_climate_tail].payload = static_cast<const char*>(nullptr);
    g_climate_queue[g_climate_tail].valid = false;
    g_climate_tail = (g_climate_tail + 1) % CLIMATE_QUEUE_SIZE;
    Serial.println("[Queue] Climate queue full, oldest update replaced");
  }
  ClimateUpdate& update = g_climate_queue[g_climate_head];
  update.grid_type = grid_type;
  update.grid_index = grid_index;
  update.payload = payload;
  update.valid = true;
  g_climate_head = next;
}

void process_climate_update_queue(uint8_t max_updates) {
  uint8_t processed = 0;
  while (g_climate_tail != g_climate_head &&
         (max_updates == 0 || processed < max_updates)) {
    ClimateUpdate& update = g_climate_queue[g_climate_tail];
    if (update.valid) {
      update_climate_tile_state(
          update.grid_type, update.grid_index, update.payload.c_str());
      update.valid = false;
      ++processed;
    }
    update.payload = static_cast<const char*>(nullptr);
    g_climate_tail = (g_climate_tail + 1) % CLIMATE_QUEUE_SIZE;
  }
}

// Width left for the condition beside the temperature and the separator.
static lv_coord_t weather_condition_room(lv_coord_t inner_w, lv_coord_t gap,
                                         const lv_font_t* font, const char* temp) {
  lv_point_t temp_size{};
  lv_point_t sep_size{};
  lv_text_get_size(&temp_size, temp ? temp : "", font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  lv_text_get_size(&sep_size, weather_tile::kValueSeparator, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  return inner_w - temp_size.x - sep_size.x - 2 * gap;
}

/* === Thread-safe weather update queue (MQTT -> main loop) === */
struct WeatherUpdate {
  GridType grid_type;
  uint8_t grid_index;
  String payload;
  bool valid = false;
};

static const uint8_t WEATHER_QUEUE_SIZE = 16;
static WeatherUpdate g_weather_queue[WEATHER_QUEUE_SIZE];
static uint32_t g_weather_overflow_count = 0;

// What a Weather tile shows beside its payload: today's date and day or night
// (the forecast's day names and the night icons), the hour under a forecast by
// hours.
struct WeatherMoment {
  String today_date;
  bool has_today = false;
  weather_icons::SunTimes sun;
  bool night = false;
  bool hours = false;
  char this_day[11] = "";
  int this_hour = 0;
};

static WeatherMoment weather_moment(const Tile& tile, const char* payload) {
  WeatherMoment moment;
  moment.has_today = get_local_today_date(moment.today_date);
  weather_icons::parse_sun(payload, moment.sun);
  moment.night = weather_icons::night_now(moment.sun);
  moment.hours = weatherForecastHours(tile);
  if (moment.hours) weather_hours::now(moment.this_day, moment.this_hour);
  return moment;
}

static uint32_t weather_state_hash(const Tile& tile, const WeatherMoment& moment, uint32_t payload_hash) {
  return weather_sensors::mix_hash(
      tile.weather_temperature_sensor, tile.weather_humidity_sensor,
      payload_hash ^ (fnv1a_hash(moment.today_date.c_str()) * 31U) ^ (moment.night ? 0x9E3779B9U : 0U) ^
          // The next hours move on with the clock.
          (moment.hours ? 0x85EBCA6BU * static_cast<uint32_t>(moment.this_hour + 1) : 0U));
}

static void update_weather_tile_state(GridType grid_type, uint8_t grid_index, const char* payload) {
  if (grid_index >= TILES_PER_GRID || !payload) return;
  WeatherTileWidgets* target = g_tab0_weather;
  if (grid_type == GridType::TAB1) target = g_tab1_weather;
  else if (grid_type == GridType::TAB2) target = g_tab2_weather;

  WeatherTileWidgets& widgets = target[grid_index];
  if (!widgets.icon_label && !widgets.temp_label && !widgets.condition_label && !widgets.location_label) {
    return;
  }
  // State colors follow the tile's surface (tile_surface, tile_icon_disc.h).
  const ui_theme::SurfaceScope surface = tile_surface::scope(widgets.icon_label ? widgets.icon_label : widgets.temp_label);

  // The tile of the grid these widgets belong to: a hidden folder being built
  // (tile_renderer_set_build_grid) has its own sizes, so its forecast count
  // and condition room are its own, not those of the shown folder's tile at
  // the same index.
  const Tile* tile_ptr = tile_renderer_get_tile_config(grid_type, grid_index);
  if (!tile_ptr) return;
  const Tile& tile = *tile_ptr;
  // The temperature/humidity sensors (weather_sensors.h) count as part of
  // the state, so a sensor change re-renders an unchanged weather payload.
  // So do today's date and day or night: the forecast's day names and the
  // night icons change with them under the same payload. With all of them
  // in the hash a restored folder keeps its weather as drawn (V2 b597: the
  // full re-render on every turn to Home).
  const WeatherMoment moment = weather_moment(tile, payload);
  const String& today_date = moment.today_date;
  const bool has_today = moment.has_today;
  const weather_icons::SunTimes& sun = moment.sun;
  const bool night = moment.night;
  const bool hours = moment.hours;
  const char* const this_day = moment.this_day;
  const int this_hour = moment.this_hour;
  const uint32_t payload_hash = weather_state_hash(tile, moment, fnv1a_hash(payload));
  if (widgets.last_payload_hash == payload_hash) {
    return;
  }
  widgets.last_payload_hash = payload_hash;

  String json = payload;
  json.trim();
  if (!json.length()) return;

  String condition;
  if (!extract_json_string_field(json, "state", condition)) {
    extract_json_string_field(json, "condition", condition);
  }

  String icon_name;
  extract_json_string_field(json, "icon", icon_name);
  if (!icon_name.length() && condition.length()) {
    icon_name = weather_icon_from_condition(condition);
  }
  // Home Assistant reports partly cloudy and sunny at night too; the bridge
  // sun times switch them to their night icons.
  theme_schedule::note_sun(sun);
  icon_name = weather_icons::for_now(icon_name, sun);

  const bool colored_icons = weatherColoredIcons(tile);

  float temperature = 0.0f;
  bool has_temp = extract_json_number_or_string_field(json, "temperature", temperature);

  String unit;
  String units_obj;
  if (extract_json_object_field(json, "units", units_obj)) {
    extract_json_string_field(units_obj, "temperature", unit);
  } else {
    extract_json_string_field(json, "temperature_unit", unit);
  }
  decode_basic_json_escapes(unit);
  weather_sensors::apply_temperature(tile.weather_temperature_sensor, unit, temperature, has_temp);

  if (widgets.icon_label) {
    // The icon disc follows the icon; an empty disc never shows.
    if (icon_name.length()) {
      // A rule's icon color draws the layers in that color; otherwise the
      // icon carries its weather color, which Tile color "From icon" and the
      // icon disc follow.
      lv_color_t forced;
      const bool icon_forced = tile_icon_disc::forced_color(widgets.icon_label, forced);
      String iconChar = weather_icons::text(
          icon_name, !colored_icons ? weather_icons::Style::Outline
                     : icon_forced  ? weather_icons::Style::Single
                                    : weather_icons::Style::Colored);
      if (iconChar.length()) {
        lv_label_set_text(widgets.icon_label, iconChar.c_str());
        if (colored_icons) {
          const uint32_t tint = weather_icons::tint(icon_name);
          tile_icon_disc::set_icon_color(widgets.icon_label, lv_color_hex(tint ? tint : ui_theme::text()));
        }
        tile_icon_disc::set_icon_hidden(widgets.icon_label, false);
      } else {
        tile_icon_disc::set_icon_hidden(widgets.icon_label, true);
      }
    } else {
      tile_icon_disc::set_icon_hidden(widgets.icon_label, true);
    }
  }

  String condition_text = weather_condition_display_label(condition);

  const bool has_condition_text = condition_text.length() && condition_text != "--";
  const lv_coord_t card_w = tile_geometry::extent(
      tile.col, tile.span_w < 1 ? 1.0f : tile.span_w, GRID_CELL_W, GRID_GAP);
  String temp_text = has_temp ? format_weather_temp(temperature, unit) : String("--");
  weather_sensors::append_humidity(tile.weather_humidity_sensor, temp_text);
  bool show_condition = weather_shows_condition(tile.span_w) && has_condition_text;
  if (show_condition && widgets.condition_label && widgets.temp_label) {
    // The condition takes the room left beside the temperature. Below two
    // cells it appears only when it fits completely, never abbreviated.
    lv_obj_t* value_row = lv_obj_get_parent(widgets.condition_label);
    lv_obj_t* card = value_row ? lv_obj_get_parent(value_row) : nullptr;
    const lv_coord_t inner_w = card
        ? card_w - lv_obj_get_style_pad_left(card, LV_PART_MAIN) -
              lv_obj_get_style_pad_right(card, LV_PART_MAIN)
        : card_w;
    const lv_font_t* font = lv_obj_get_style_text_font(widgets.temp_label, LV_PART_MAIN);
    const lv_coord_t room = weather_condition_room(
        inner_w, value_row ? lv_obj_get_style_pad_column(value_row, LV_PART_MAIN) : 0,
        font, temp_text.c_str());
    lv_point_t condition_size{};
    lv_text_get_size(&condition_size, condition_text.c_str(),
                     lv_obj_get_style_text_font(widgets.condition_label, LV_PART_MAIN),
                     0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (weather_condition_narrow(card_w) ? condition_size.x > room : room < tile_layout::scale(60)) {
      show_condition = false;
    } else {
      lv_obj_set_style_max_width(widgets.condition_label, room, 0);
    }
  }
  const lv_coord_t card_h = tile_geometry::extent(
      tile.row, tile.span_h < 1 ? 1.0f : tile.span_h, GRID_CELL_H, GRID_GAP);
  const weather_rows::Rows rows = weather_forecast_rows(card_h, GRID_CELL_H);
  const uint8_t forecast_limit = rows.shown ? weather_forecast_count(card_w, hours) : 0;

  if (widgets.state_font && widgets.temp_label) {
    // In the head: "Fog \xC2\xB7 3.5 \xC2\xB0" "C", in a smaller font where it has to, and
    // the temperature alone where even that is too long.
    String line = temp_text;
    if (has_condition_text) line = condition_text + " " + weather_tile::kValueSeparator + " " + temp_text;
    const lv_font_t* font = tile_header::fitting_font(line.c_str(), widgets.state_width, widgets.state_font);
    lv_point_t size{};
    lv_text_get_size(&size, line.c_str(), font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
    if (size.x > widgets.state_width) {
      line = temp_text;
      font = tile_header::fitting_font(line.c_str(), widgets.state_width, widgets.state_font);
    }
    lv_obj_set_style_text_font(widgets.temp_label, font, 0);
    if (!tile.weather_humidity_sensor.length()) value_unit::show_text(widgets.temp_label, line);
    else value_unit::show(widgets.temp_label, line, String());
  } else if (widgets.temp_label) {
    // The temperature's unit a step smaller after it (value_unit.h); with
    // the humidity behind it the line keeps one size for both units.
    const bool own_unit = !tile.weather_humidity_sensor.length();
    if (!show_condition || widgets.condition_label) {
      if (own_unit) value_unit::show_text(widgets.temp_label, temp_text);
      else value_unit::show(widgets.temp_label, temp_text, String());
    } else {
      String combined = temp_text;
      if (condition_text.length() && condition_text != "--") {
        combined += " ";
        combined += condition_text;
      }
      value_unit::show(widgets.temp_label, combined, String());
    }
    lv_obj_clear_flag(widgets.temp_label, LV_OBJ_FLAG_HIDDEN);
  }

  if (widgets.condition_label) {
    if (show_condition) {
      lv_label_set_text(widgets.condition_label, condition_text.c_str());
      lv_obj_clear_flag(widgets.condition_label, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_label_set_text(widgets.condition_label, "");
      lv_obj_add_flag(widgets.condition_label, LV_OBJ_FLAG_HIDDEN);
    }
  }

  if (widgets.condition_sep_label) {
    if (show_condition && temp_text != "--") {
      lv_label_set_text(widgets.condition_sep_label, weather_tile::kValueSeparator);
      lv_obj_clear_flag(widgets.condition_sep_label, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_label_set_text(widgets.condition_sep_label, "");
      lv_obj_add_flag(widgets.condition_sep_label, LV_OBJ_FLAG_HIDDEN);
    }
  }

  if (widgets.location_label) {
    String name = tile.title;
    name.trim();
    if (!name.length()) {
      String payload_name;
      if (extract_json_string_field(json, "name", payload_name)) {
        decode_basic_json_escapes(payload_name);
        name = payload_name;
      }
    }
    if (!name.length()) name = "--";
    hometiles_title::tile(widgets.location_label, name.c_str(), true);
    lv_obj_clear_flag(widgets.location_label, LV_OBJ_FLAG_HIDDEN);
  }

  // Forecast handling (up to WEATHER_FORECAST_MAX entries)
  struct TileForecastSlot {
    bool has_data = false;
    String date_local;
    String day_text;
    String icon_name;
    bool has_temp = false;
    float temp = 0.0f;
    bool has_low = false;
    float low = 0.0f;
  };

  TileForecastSlot forecast_slots[WEATHER_FORECAST_MAX];
  String forecast_raw;
  bool has_forecast = false;
  String base_forecast_date = has_today ? today_date : "";
  // Hours as the service has them, each one, every third or every sixth; the
  // days where it has none at all.
  weather_hours::Hour next[WEATHER_FORECAST_MAX];
  const uint8_t next_count = hours && forecast_limit > 0
      ? weather_hours::next(payload, static_cast<int>(strlen(payload)), this_day, this_hour, next, forecast_limit) : 0;
  const bool show_hours = next_count > 0;
  if (!show_hours && extract_json_array_field(json, "forecast", forecast_raw) && forecast_raw.indexOf('{') >= 0) {
    has_forecast = true;
  }

  // The lower value's unit: a night's temperature, or the rain of an hour,
  // its probability, or its amount from a service that has no probability.
  String low_unit = format_weather_temp_unit(unit);
  if (show_hours) {
    const bool amounts = weather_hours::amounts_only(next, next_count);
    String rain_unit = "%";
    if (amounts) {
      rain_unit = "";
      extract_json_string_field(units_obj, "precipitation", rain_unit);
      decode_basic_json_escapes(rain_unit);
      if (!rain_unit.length()) rain_unit = "mm";
    }
    low_unit = String(weather_unit_gap()) + rain_unit;
    for (uint8_t i = 0; i < next_count; ++i) {
      const weather_hours::Hour& hour = next[i];
      TileForecastSlot& slot = forecast_slots[i];
      slot.has_data = true;
      slot.day_text = weather_hours::label(hour.hour);
      slot.icon_name = hour.icon.length() ? hour.icon : weather_icon_from_condition(hour.condition);
      if (weather_icons::is_night(sun, hour.date, hour.hour * 60 + 30)) {
        slot.icon_name = weather_icons::at_night(slot.icon_name);
      }
      slot.has_temp = hour.has_temp;
      slot.temp = hour.temp;
      slot.has_low = amounts ? hour.has_amount : hour.has_probability;
      slot.low = amounts ? hour.amount : roundf(hour.probability);
    }
  }

  if (has_forecast && forecast_limit > 0) {
    int cursor = 0;
    int obj_begin = 0;
    int obj_end = 0;
    uint8_t fallback_slot = 0;
    while (hometiles_json::nextObjectInArray(
        forecast_raw.c_str(), forecast_raw.length(), &cursor,
        &obj_begin, &obj_end)) {
      String obj = forecast_raw.substring(obj_begin, obj_end);
      String f_condition;
      String f_icon;
      String f_day;
      String f_date_local;
      float f_temp = 0.0f;
      float f_low = 0.0f;
      const bool f_has_temp = extract_json_number_or_string_field(obj, "temperature", f_temp);
      bool f_has_low = false;
      if (extract_json_number_or_string_field(obj, "templow", f_low)) f_has_low = true;
      if (!f_has_low && extract_json_number_or_string_field(obj, "temperature_low", f_low)) f_has_low = true;
      if (!f_has_low && extract_json_number_or_string_field(obj, "temp_low", f_low)) f_has_low = true;
      if (!f_has_low && extract_json_number_or_string_field(obj, "low", f_low)) f_has_low = true;
      extract_json_string_field(obj, "condition", f_condition);
      extract_json_string_field(obj, "icon", f_icon);
      String datetime;
      extract_json_string_field(obj, "date_local", f_date_local);
      if (extract_json_string_field(obj, "datetime", datetime) &&
          !f_date_local.length() && datetime.length() >= 10) {
        f_date_local = datetime.substring(0, 10);
      }
      // The day of the local date, as in the popup: datetime is UTC, and a
      // service that starts its days at local midnight has the evening before
      // there (#214, Wednesday stood twice).
      if (f_date_local.length()) f_day = weekday_from_iso(f_date_local);
      if (!f_icon.length() && f_condition.length()) {
        f_icon = weather_icon_from_condition(f_condition);
      }
      if (!base_forecast_date.length() && f_date_local.length()) {
        base_forecast_date = f_date_local;
      }

      int slot_index = -1;
      if (base_forecast_date.length() && f_date_local.length()) {
        const int offset = iso_date_day_offset(base_forecast_date, f_date_local);
        if (offset >= 0 && offset < forecast_limit) {
          slot_index = offset;
        }
      }
      if (slot_index < 0) {
        while (fallback_slot < forecast_limit && forecast_slots[fallback_slot].has_data) ++fallback_slot;
        if (fallback_slot < forecast_limit) {
          slot_index = fallback_slot++;
        }
      }
      if (slot_index >= 0 && slot_index < forecast_limit) {
        TileForecastSlot& slot = forecast_slots[slot_index];
        slot.has_data = true;
        slot.date_local = f_date_local;
        slot.day_text = f_day;
        slot.icon_name = f_icon;
        slot.has_temp = f_has_temp;
        slot.temp = f_temp;
        slot.has_low = f_has_low;
        slot.low = f_low;
      }
    }
  }

  const lv_color_t forecast_active_color = lv_color_hex(ui_theme::text());
  const lv_color_t forecast_inactive_color = lv_color_hex(0x7F8BAA);
  for (uint8_t i = 0; i < forecast_limit; ++i) {
    WeatherForecastWidgets& fw = widgets.forecast[i];
    TileForecastSlot& slot = forecast_slots[i];
    String display_date = slot.date_local;
    if (!display_date.length() && base_forecast_date.length()) {
      display_date = iso_date_add_days(base_forecast_date, i);
    }

    String day_text = slot.day_text;
    if (show_hours) {
      // The hour as it is.
    } else if (i == 0 && (slot.has_data || display_date.length())) {
      day_text = weather_today_tile_label();
    } else if (has_today && display_date.length() && display_date == today_date) {
      day_text = weather_today_tile_label();
    } else if (!day_text.length() && display_date.length()) {
      day_text = weekday_from_iso(display_date);
    }
    if (!day_text.length()) day_text = "--";

    if (fw.day_label) {
      lv_label_set_text(fw.day_label, day_text.c_str());
      lv_obj_set_style_text_color(fw.day_label,
                                  slot.has_data ? forecast_active_color : forecast_inactive_color,
                                  0);
      lv_obj_clear_flag(fw.day_label, LV_OBJ_FLAG_HIDDEN);
    }
    if (fw.sep_label) {
      lv_obj_add_flag(fw.sep_label, LV_OBJ_FLAG_HIDDEN);
    }
    if (fw.icon_label) {
      if (slot.has_data && slot.icon_name.length()) {
        String icon_char = weather_icons::text(
            slot.icon_name, colored_icons ? weather_icons::Style::Colored : weather_icons::Style::Outline);
        if (icon_char.length()) {
          lv_label_set_text(fw.icon_label, icon_char.c_str());
          lv_obj_set_style_text_color(fw.icon_label, forecast_active_color, 0);
          lv_obj_clear_flag(fw.icon_label, LV_OBJ_FLAG_HIDDEN);
        } else {
          lv_label_set_text(fw.icon_label, "");
          lv_obj_add_flag(fw.icon_label, LV_OBJ_FLAG_HIDDEN);
        }
      } else {
        lv_label_set_text(fw.icon_label, "");
        lv_obj_add_flag(fw.icon_label, LV_OBJ_FLAG_HIDDEN);
      }
    }
    if (fw.temp_high_label) {
      const lv_coord_t column_top = weather_tile::column_top(card_h, GRID_CELL_H);
      const lv_coord_t high_top = rows.high - column_top;
      const lv_coord_t low_top = rows.low - column_top;
      constexpr lv_coord_t kTileColContentW =
          WEATHER_FORECAST_COL_W -
          (2 * tile_layout::scale_480(20));
      constexpr lv_coord_t kTileColCenterX = kTileColContentW / 2;
      String unit_text = format_weather_temp_unit(unit);
      if (slot.has_data && slot.has_temp) {
        lv_label_set_text(fw.temp_high_label, format_weather_temp_value(slot.temp).c_str());
        lv_label_set_text(fw.temp_high_unit_label, unit_text.c_str());
        lv_obj_set_style_text_color(fw.temp_high_label, forecast_active_color, 0);
        lv_obj_set_style_text_color(fw.temp_high_unit_label, forecast_active_color, 0);
        position_tile_value_unit_centered(fw.temp_high_label, fw.temp_high_unit_label,
                                          kTileColCenterX, high_top, kTileColContentW);
        lv_obj_clear_flag(fw.temp_high_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(fw.temp_high_unit_label, LV_OBJ_FLAG_HIDDEN);
      } else {
        lv_obj_add_flag(fw.temp_high_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(fw.temp_high_unit_label, LV_OBJ_FLAG_HIDDEN);
      }
      if (slot.has_data && slot.has_low) {
        lv_label_set_text(fw.temp_low_label, format_weather_temp_value(slot.low).c_str());
        lv_label_set_text(fw.temp_low_unit_label, low_unit.c_str());
        lv_obj_set_style_text_color(fw.temp_low_label, forecast_active_color, 0);
        lv_obj_set_style_text_color(fw.temp_low_unit_label, forecast_active_color, 0);
        position_tile_value_unit_centered(fw.temp_low_label, fw.temp_low_unit_label,
                                          kTileColCenterX, low_top, kTileColContentW);
        lv_obj_clear_flag(fw.temp_low_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(fw.temp_low_unit_label, LV_OBJ_FLAG_HIDDEN);
      } else {
        lv_obj_add_flag(fw.temp_low_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(fw.temp_low_unit_label, LV_OBJ_FLAG_HIDDEN);
      }
    } else if (fw.temp_label) {
      if (slot.has_data) {
        String hi_text = slot.has_temp ? format_weather_temp(slot.temp, unit) : String("--");
        String lo_text = slot.has_low ? format_weather_temp(slot.low, unit) : String("--");
        lv_label_set_text(fw.temp_label, (hi_text + "\n" + lo_text).c_str());
        lv_obj_set_style_text_color(fw.temp_label, forecast_active_color, 0);
        lv_obj_clear_flag(fw.temp_label, LV_OBJ_FLAG_HIDDEN);
      } else {
        lv_label_set_text(fw.temp_label, "");
        lv_obj_add_flag(fw.temp_label, LV_OBJ_FLAG_HIDDEN);
      }
    }
  }
}

void queue_weather_tile_update(GridType grid_type, uint8_t grid_index, const char* payload) {
  if (grid_index >= TILES_PER_GRID || !payload) return;

  uint8_t idx = g_weather_tail;
  while (idx != g_weather_head) {
    WeatherUpdate& pending = g_weather_queue[idx];
    if (pending.valid &&
        pending.grid_type == grid_type &&
        pending.grid_index == grid_index) {
      pending.payload = String(payload);
      return;
    }
    idx = (idx + 1) % WEATHER_QUEUE_SIZE;
  }

  uint8_t next_head = (g_weather_head + 1) % WEATHER_QUEUE_SIZE;
  if (next_head == g_weather_tail) {
    if ((g_weather_overflow_count++ % 10) == 0) {
      Serial.println("[Queue] FULL! Oldest weather update will be overwritten");
    }
    g_weather_queue[g_weather_tail].payload = static_cast<const char*>(nullptr);
    g_weather_queue[g_weather_tail].valid = false;
    g_weather_tail = (g_weather_tail + 1) % WEATHER_QUEUE_SIZE;
  }

  g_weather_queue[g_weather_head].grid_type = grid_type;
  g_weather_queue[g_weather_head].grid_index = grid_index;
  g_weather_queue[g_weather_head].payload = String(payload);
  g_weather_queue[g_weather_head].valid = true;
  g_weather_head = next_head;
}

void process_weather_update_queue(uint8_t max_updates) {
  uint8_t processed = 0;
  while (g_weather_tail != g_weather_head && (max_updates == 0 || processed < max_updates)) {
    WeatherUpdate& upd = g_weather_queue[g_weather_tail];
    if (upd.valid) {
      update_weather_tile_state(upd.grid_type, upd.grid_index, upd.payload.c_str());
      upd.valid = false;
      ++processed;
    }
    upd.payload = static_cast<const char*>(nullptr);
    g_weather_tail = (g_weather_tail + 1) % WEATHER_QUEUE_SIZE;
  }
}

/* === Thread-safe media update queue (MQTT -> main loop) === */
struct MediaUpdate {
  GridType grid_type;
  uint8_t grid_index;
  String payload;
  bool valid = false;
};

static const uint8_t MEDIA_QUEUE_SIZE = 24;
// In PSRAM, not in internal RAM: the S3 draw band gets what internal RAM
// leaves above its reserve (psram_static.h).
static MediaUpdate (&g_media_queue)[MEDIA_QUEUE_SIZE] = psram_static_array<MediaUpdate, MEDIA_QUEUE_SIZE>();
static uint32_t g_media_overflow_count = 0;

static String media_first_non_empty(const String& a,
                                    const String& b,
                                    const String& c = String(),
                                    const String& d = String()) {
  if (a.length()) return a;
  if (b.length()) return b;
  if (c.length()) return c;
  return d;
}

static bool media_text_same(String a, String b) {
  a.trim();
  b.trim();
  return a.length() && b.length() && a.equalsIgnoreCase(b);
}

static String media_empty_title_label(String state) {
  state.trim();
  state.toLowerCase();
  const auto& tr = i18n::strings(configManager.getConfig().language);
  // Like Home Assistant: "Unavailable" and "Unknown", not "No playback".
  if (state == "unavailable" || state == "unknown") {
    return i18n::entity_state_label(configManager.getConfig().language, state);
  }
  if (state == "playing") return tr.media_state_playing;
  if (state == "paused") return tr.media_state_paused;
  if (state == "idle") return tr.media_state_idle;
  if (state == "standby") return tr.media_state_standby;
  if (state == "off") return tr.media_state_off;
  return tr.media_no_playback;
}

static void sanitize_media_display_text(String& text) {
  text.replace("`", "'");
  text.replace("\r", " ");
  text.replace("\n", " ");
  text.trim();
}

static bool set_label_text_if_changed(lv_obj_t* label, const char* text) {
  if (!label) return false;
  if (!text) text = "";
  const char* current = lv_label_get_text(label);
  if (!current || strcmp(current, text) != 0) {
    lv_label_set_text(label, text);
    return true;
  }
  return false;
}

static bool set_label_text_if_changed(lv_obj_t* label, const String& text) {
  return set_label_text_if_changed(label, text.c_str());
}

static bool set_label_long_mode_if_changed(lv_obj_t* label, lv_label_long_mode_t mode) {
  if (!label) return false;
  if (lv_label_get_long_mode(label) != mode) {
    lv_label_set_long_mode(label, mode);
    return true;
  }
  return false;
}

static void restart_visible_media_text_scroll(lv_obj_t* label) {
  if (!label || lv_obj_has_flag(label, LV_OBJ_FLAG_HIDDEN)) return;
  if (lv_label_get_long_mode(label) != LV_LABEL_LONG_SCROLL) return;
  lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
  lv_label_set_long_mode(label, LV_LABEL_LONG_SCROLL);
}

static String media_icon_for_state(const String& state) {
  String lower = state;
  lower.trim();
  lower.toLowerCase();
  if (lower == "playing") return "pause";
  return "play";
}

static bool media_is_playing_state(const String& state) {
  String lower = state;
  lower.trim();
  lower.toLowerCase();
  return lower == "playing";
}

static String media_label_text(lv_obj_t* label) {
  if (!label || lv_obj_has_flag(label, LV_OBJ_FLAG_HIDDEN)) return "";
  const char* text = lv_label_get_text(label);
  return text ? String(text) : String();
}

static bool media_widget_is_playing(const MediaTileWidgets& widgets) {
  if (!widgets.play_pause_label) return false;
  const char* current = lv_label_get_text(widgets.play_pause_label);
  String pause_icon = getMdiChar("pause");
  return current && pause_icon.length() && strcmp(current, pause_icon.c_str()) == 0;
}

static String media_friendly_name_from_entity_id(const String& entity_id) {
  int dot = entity_id.indexOf('.');
  String name = dot >= 0 ? entity_id.substring(dot + 1) : entity_id;
  name.replace('_', ' ');
  name.trim();
  bool capitalize_next = true;
  for (size_t i = 0; i < name.length(); ++i) {
    char c = name.charAt(i);
    if (capitalize_next && c >= 'a' && c <= 'z') {
      name.setCharAt(i, static_cast<char>(c - 32));
    }
    capitalize_next = (c == ' ');
  }
  return name;
}

static String media_popup_title_for_tile(const Tile& tile) {
  String title = tile.title;
  title.trim();
  if (!title.length() && tile.sensor_entity.length()) {
    title = haBridgeConfig.findSensorName(tile.sensor_entity);
  }
  if (!title.length() && tile.sensor_entity.length()) {
    title = media_friendly_name_from_entity_id(tile.sensor_entity);
  }
  return title;
}

static String media_entity_for_grid_index(GridType grid_type, uint8_t grid_index) {
  if (grid_index >= TILES_PER_GRID) return "";
  const Tile* tile = tile_renderer_get_tile_config(grid_type, grid_index);
  if (!tile || tile->type != TILE_MEDIA) return "";
  return tile->sensor_entity;
}

// The screensaver's tiles too: a player that sits only on the screensaver
// opened its popup without a cover (user 2026-11-01, S3 b644).
const lv_image_dsc_t* tile_renderer_find_media_cover(const String& entity_id, uint32_t& hash) {
  const GridType types[] = {GridType::TAB0, GridType::TAB1, GridType::TAB2, GridType::SCREENSAVER};
  MediaTileWidgets* const grids[] = {g_tab0_media, g_tab1_media, g_tab2_media, g_screensaver_media};
  for (size_t grid = 0; grid < 4; ++grid) {
    if (!grids[grid]) continue;
    for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
      const auto& widgets = grids[grid][i];
      if (!widgets.cover_ref || !widgets.cover_ref->dsc || !widgets.cover_clip ||
          lv_obj_has_flag(widgets.cover_clip, LV_OBJ_FLAG_HIDDEN)) continue;
      if (!media_entity_for_grid_index(types[grid], i).equalsIgnoreCase(entity_id)) continue;
      hash = widgets.cover_ref->url_hash;
      return widgets.cover_ref->popup_dsc ? widgets.cover_ref->popup_dsc : widgets.cover_ref->dsc;
    }
  }
  hash = 0;
  return nullptr;
}

bool tile_renderer_media_cover_color(const String& entity_id, uint32_t& rgb) {
  const GridType types[] = {GridType::TAB0, GridType::TAB1, GridType::TAB2, GridType::SCREENSAVER};
  MediaTileWidgets* const grids[] = {g_tab0_media, g_tab1_media, g_tab2_media, g_screensaver_media};
  for (size_t grid = 0; grid < 4; ++grid) {
    if (!grids[grid]) continue;
    for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
      lv_obj_t* clip = grids[grid][i].cover_clip;
      if (!clip || lv_obj_has_flag(clip, LV_OBJ_FLAG_HIDDEN)) continue;
      if (!media_entity_for_grid_index(types[grid], i).equalsIgnoreCase(entity_id)) continue;
      if (tile_icon_source::card_cover_color(lv_obj_get_parent(clip), rgb)) return true;
    }
  }
  return false;
}

static void update_media_popup_from_widgets(GridType grid_type,
                                            uint8_t grid_index,
                                            MediaTileWidgets& widgets,
                                            const String& state_override = String()) {
  // Screensaver media tiles open the popup like the pages' tiles; their
  // song, state and cover reach it the same way.
  if (grid_index >= TILES_PER_GRID) return;
  const Tile* tile_ptr = tile_renderer_get_tile_config(grid_type, grid_index);
  if (!tile_ptr || tile_ptr->type != TILE_MEDIA ||
      !tile_ptr->sensor_entity.length()) return;
  const Tile& tile = *tile_ptr;
  // Only an open Media popup of this entity takes the update. popup_background
  // below also makes this tile the popup source: run on every player update,
  // it let the next "From cover" retint recolor whatever popup was open, such
  // as Settings after a language save (V2, 2026-10-03).
  if (!media_popup_showing(tile.sensor_entity)) return;
  // Another tile of the same player keeps out: only the opener's title,
  // layout and color (media_popup_opened_from).
  if (!media_popup_opened_from(grid_type, grid_index)) return;

  MediaPopupInit init;
  init.entity_id = tile.sensor_entity;
  init.title = media_popup_title_for_tile(tile);
  init.icon_name = media_tile_icon_name(tile);
  init.icon_char = media_label_text(widgets.icon_label);
  init.bg_color = tile_icon_source::popup_background(widgets.icon_label,
                                                     tileBgColorOrDefault(tile, tileDefaultBgColor()));
  if (widgets.icon_label) {
    init.icon_color = lv_color_to_u32(lv_obj_get_style_text_color(widgets.icon_label, LV_PART_MAIN)) & 0xFFFFFF;
  }
  init.media_title = media_label_text(widgets.media_title_label);
  init.media_subtitle = media_label_text(widgets.media_subtitle_label);
  init.is_playing = state_override.length() ? media_is_playing_state(state_override)
                                            : media_widget_is_playing(widgets);
  init.has_media_position = widgets.has_media_position;
  init.media_position = widgets.media_position;
  init.media_duration = widgets.media_duration;
  init.media_position_received_ms = widgets.media_position_received_ms;
  init.has_volume = widgets.has_media_volume;
  init.volume_level = widgets.media_volume_level;
  init.is_muted = widgets.media_is_muted;
  init.available = widgets.available;
  init.cover_centered = mediaPopupCoverCentered(tile);
  const bool cover_visible = widgets.cover_ref &&
                             widgets.cover_ref->dsc &&
                             widgets.cover_clip &&
                             !lv_obj_has_flag(widgets.cover_clip, LV_OBJ_FLAG_HIDDEN);
  if (cover_visible) {
    init.cover_dsc = widgets.cover_ref->popup_dsc
                         ? widgets.cover_ref->popup_dsc
                         : widgets.cover_ref->dsc;
    init.cover_hash = widgets.cover_ref->url_hash;
  }
  update_media_popup(init);
}

struct MediaCoverDecodeCtx {
  const uint8_t* data = nullptr;
  size_t len = 0;
  size_t pos = 0;
  uint16_t* pixels = nullptr;
  uint16_t w = 0;
  uint16_t h = 0;
};

static size_t media_cover_jpeg_input(JDEC* jd, uint8_t* buff, size_t ndata) {
  MediaCoverDecodeCtx* ctx = static_cast<MediaCoverDecodeCtx*>(jd->device);
  if (!ctx || !ctx->data || ctx->pos >= ctx->len) return 0;
  size_t remain = ctx->len - ctx->pos;
  size_t take = (ndata < remain) ? ndata : remain;
  if (buff && take) {
    memcpy(buff, ctx->data + ctx->pos, take);
  }
  ctx->pos += take;
  return take;
}

static int media_cover_jpeg_output(JDEC* jd, void* bitmap, JRECT* rect) {
  MediaCoverDecodeCtx* ctx = static_cast<MediaCoverDecodeCtx*>(jd->device);
  if (!ctx || !ctx->pixels || !bitmap) return 0;

  const uint8_t* src = static_cast<const uint8_t*>(bitmap);
  const uint16_t rw = rect->right - rect->left + 1;
  for (uint16_t y = rect->top; y <= rect->bottom && y < ctx->h; ++y) {
    for (uint16_t x = rect->left; x <= rect->right && x < ctx->w; ++x) {
      const size_t si = ((y - rect->top) * rw + (x - rect->left)) * 3;
      const uint8_t b = src[si];
      const uint8_t g = src[si + 1];
      const uint8_t r = src[si + 2];
      const uint16_t c = static_cast<uint16_t>(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
      ctx->pixels[static_cast<size_t>(y) * ctx->w + x] =
          static_cast<uint16_t>((c >> 8) | (c << 8));
    }
  }
  return 1;
}

static void* alloc_media_cover_memory(size_t bytes, bool prefer_psram = false) {
  if (!bytes) return nullptr;
  void* data = nullptr;
  if (prefer_psram) {
    data = heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  }
  if (!data) {
    data = heap_caps_malloc(bytes, MALLOC_CAP_8BIT);
  }
  return data;
}

static void free_media_cover_dsc(lv_image_dsc_t*& dsc) {
  if (!dsc) return;
  // LVGL caches decoded data and headers BY POINTER ADDRESS when
  // LV_CACHE_DEF_SIZE is enabled. Without dropping the entry, a later malloc
  // at the same address can return the OLD image from the cache, causing
  // occasional stale cover artifacts when tracks change.
  // Call only from the LVGL task; the cover worker frees its data inline.
  lv_image_cache_drop(dsc);
  if (dsc->data) {
    free(const_cast<uint8_t*>(dsc->data));
  }
  free(dsc);
  dsc = nullptr;
}

static bool is_media_cover_jpeg(const uint8_t* data, size_t len) {
  return data && len >= 2 && data[0] == 0xFF && data[1] == 0xD8;
}

static bool is_media_cover_png(const uint8_t* data, size_t len) {
  return data && len >= 8 &&
         data[0] == 0x89 && data[1] == 0x50 && data[2] == 0x4E && data[3] == 0x47 &&
         data[4] == 0x0D && data[5] == 0x0A && data[6] == 0x1A && data[7] == 0x0A;
}

static bool read_media_cover_png_size(const uint8_t* data, size_t len, uint16_t& w, uint16_t& h) {
  if (!is_media_cover_png(data, len) || len < 24) return false;
  uint32_t png_w = (static_cast<uint32_t>(data[16]) << 24) |
                   (static_cast<uint32_t>(data[17]) << 16) |
                   (static_cast<uint32_t>(data[18]) << 8) |
                   static_cast<uint32_t>(data[19]);
  uint32_t png_h = (static_cast<uint32_t>(data[20]) << 24) |
                   (static_cast<uint32_t>(data[21]) << 16) |
                   (static_cast<uint32_t>(data[22]) << 8) |
                   static_cast<uint32_t>(data[23]);
  if (png_w == 0 || png_h == 0 || png_w > UINT16_MAX || png_h > UINT16_MAX) return false;
  w = static_cast<uint16_t>(png_w);
  h = static_cast<uint16_t>(png_h);
  return true;
}

static bool read_media_cover_jpeg_size(const uint8_t* data, size_t len, uint16_t& w, uint16_t& h) {
  if (!is_media_cover_jpeg(data, len) || len < 32) return false;

  uint8_t* work = static_cast<uint8_t*>(alloc_media_cover_memory(4096));
  if (!work) return false;

  MediaCoverDecodeCtx ctx{};
  ctx.data = data;
  ctx.len = len;

  JDEC jd;
  JRESULT rc = jd_prepare(&jd, media_cover_jpeg_input, work, 4096, &ctx);
  free(work);
  if (rc != JDR_OK || jd.width == 0 || jd.height == 0 ||
      jd.width > UINT16_MAX || jd.height > UINT16_MAX) {
    Serial.printf("[MediaCover] JPEG info failed: %d\n", static_cast<int>(rc));
    return false;
  }

  w = static_cast<uint16_t>(jd.width);
  h = static_cast<uint16_t>(jd.height);
  return true;
}

#if defined(CONFIG_IDF_TARGET_ESP32P4) && SOC_JPEG_DECODE_SUPPORTED
static uint32_t media_cover_align16(uint32_t value) {
  return (value + 15U) & ~15U;
}

// ESP32-P4 has a dedicated JPEG block. The old path below uses TJpgDec in
// software and writes every decoded pixel individually to PSRAM. Decode RGB565
// directly with the hardware instead; the driver allocator returns the
// DMA/cache-aligned PSRAM buffer required by the JPEG peripheral. A bounded
// timeout plus the unchanged software path below keeps malformed/unsupported
// JPEGs from breaking cover updates.
static lv_image_dsc_t* make_media_cover_decoded_jpeg_hw_dsc(const uint8_t* data,
                                                             size_t len) {
  if (!is_media_cover_jpeg(data, len) || len < 32 || len > UINT32_MAX) return nullptr;

  const uint32_t started_ms = millis();
  jpeg_decode_picture_info_t info{};
  esp_err_t err = jpeg_decoder_get_info(data, static_cast<uint32_t>(len), &info);
  if (err != ESP_OK || info.width == 0 || info.height == 0 ||
      info.width > 512U || info.height > 512U) {
    Serial.printf("[MediaCover] HW JPEG info failed: %s (%ux%u)\n",
                  esp_err_to_name(err),
                  static_cast<unsigned>(info.width),
                  static_cast<unsigned>(info.height));
    return nullptr;
  }

  // The common bridge artwork is 240x240 and therefore naturally aligned.
  // For unusual non-16-aligned radio logos keep using TJpgDec: IDF revisions
  // differ in whether decoded_size reports packed or padded rows, and guessing
  // that stride would risk a distorted image.
  if ((info.width & 15U) != 0 || (info.height & 15U) != 0) return nullptr;

  const uint32_t padded_w = media_cover_align16(info.width);
  const uint32_t padded_h = media_cover_align16(info.height);
  const size_t requested_bytes =
      static_cast<size_t>(padded_w) * padded_h * sizeof(uint16_t);
  jpeg_decode_memory_alloc_cfg_t mem_cfg{};
  mem_cfg.buffer_direction = JPEG_DEC_ALLOC_OUTPUT_BUFFER;
  size_t allocated_bytes = 0;
  uint16_t* decoded = static_cast<uint16_t*>(
      jpeg_alloc_decoder_mem(requested_bytes, &mem_cfg, &allocated_bytes));
  if (!decoded || allocated_bytes < requested_bytes) {
    free(decoded);
    Serial.printf("[MediaCover] HW JPEG PSRAM buffer missing: %u bytes\n",
                  static_cast<unsigned>(requested_bytes));
    return nullptr;
  }

  // Create the decode engine ONCE and retain it. Creating and deleting it
  // acquires and releases the 2D-DMA pool shared by JPEG and PPA display
  // rotation. Doing this for every cover was suspected of occasionally losing
  // a PPA transaction on Tab5, leaving it wedged until reboot. A persistent
  // engine keeps the pool referenced and avoids creation overhead per cover.
  static jpeg_decoder_handle_t s_media_jpeg_decoder = nullptr;
  jpeg_decode_cfg_t decode_cfg{};
  decode_cfg.output_format = JPEG_DECODE_OUT_FORMAT_RGB565;
  // RGB order yields big-endian RGB565 bytes. That is exactly the byte layout
  // represented by LV_COLOR_FORMAT_RGB565_SWAPPED on the little-endian P4.
  decode_cfg.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_RGB;
  decode_cfg.conv_std = JPEG_YUV_RGB_CONV_STD_BT601;
  uint32_t decoded_bytes = 0;
  {
    // Keep engine lifecycle and decoding under the same arbiter. Never use
    // the shared JPEG/PPA DMA pool without the lock.
    Dma2dArbiterGuard dma2d_guard(2000);
    if (!dma2d_guard.locked()) {
      free(decoded);
      Serial.println("[MediaCover] 2D DMA arbiter timeout, using software fallback");
      return nullptr;
    }
    if (!s_media_jpeg_decoder) {
      jpeg_decode_engine_cfg_t engine_cfg{};
      engine_cfg.intr_priority = 0;
      engine_cfg.timeout_ms = 100;
      err = jpeg_new_decoder_engine(&engine_cfg, &s_media_jpeg_decoder);
      if (err != ESP_OK || !s_media_jpeg_decoder) {
        s_media_jpeg_decoder = nullptr;
        free(decoded);
        Serial.printf("[MediaCover] HW JPEG engine unavailable: %s\n",
                      esp_err_to_name(err));
        return nullptr;
      }
    }
    err = jpeg_decoder_process(s_media_jpeg_decoder,
                               &decode_cfg,
                               data,
                               static_cast<uint32_t>(len),
                               reinterpret_cast<uint8_t*>(decoded),
                               static_cast<uint32_t>(allocated_bytes),
                               &decoded_bytes);
    if (err != ESP_OK || decoded_bytes < requested_bytes) {
      free(decoded);
      Serial.printf("[MediaCover] HW JPEG decode failed: decode=%s bytes=%u/%u\n",
                    esp_err_to_name(err),
                    static_cast<unsigned>(decoded_bytes),
                    static_cast<unsigned>(requested_bytes));
      // After a failure, such as a timeout during transfer, discard the engine
      // and recreate it for the next cover instead of reusing possibly stuck state.
      jpeg_del_decoder_engine(s_media_jpeg_decoder);
      s_media_jpeg_decoder = nullptr;
      return nullptr;
    }
  }

  // At most the Media popup's cover (bridge_images::coverEdge, V2 400): a
  // cap of 240 made the V2 popup show a cover stretched from 240 px.
  const uint16_t kMaxCoverSide = std::max<uint16_t>(240, bridge_images::coverEdge());
  uint16_t dst_w = static_cast<uint16_t>(info.width);
  uint16_t dst_h = static_cast<uint16_t>(info.height);
  if (dst_w > kMaxCoverSide || dst_h > kMaxCoverSide) {
    if (dst_w >= dst_h) {
      dst_w = kMaxCoverSide;
      dst_h = static_cast<uint16_t>((info.height * dst_w) / info.width);
    } else {
      dst_h = kMaxCoverSide;
      dst_w = static_cast<uint16_t>((info.width * dst_h) / info.height);
    }
    if (dst_w == 0) dst_w = 1;
    if (dst_h == 0) dst_h = 1;
  }

  uint16_t* final_pixels = decoded;
  size_t final_bytes = static_cast<size_t>(dst_w) * dst_h * sizeof(uint16_t);
  const bool needs_copy = padded_w != info.width || padded_h != info.height ||
                          dst_w != info.width || dst_h != info.height;
  if (needs_copy) {
    final_pixels = static_cast<uint16_t*>(alloc_media_cover_memory(final_bytes, true));
    if (!final_pixels) {
      free(decoded);
      return nullptr;
    }
    for (uint16_t y = 0; y < dst_h; ++y) {
      const uint32_t sy = (static_cast<uint32_t>(y) * info.height) / dst_h;
      for (uint16_t x = 0; x < dst_w; ++x) {
        const uint32_t sx = (static_cast<uint32_t>(x) * info.width) / dst_w;
        final_pixels[static_cast<size_t>(y) * dst_w + x] =
            decoded[static_cast<size_t>(sy) * padded_w + sx];
      }
    }
    free(decoded);
  }

  lv_image_dsc_t* dsc = static_cast<lv_image_dsc_t*>(
      alloc_media_cover_memory(sizeof(lv_image_dsc_t)));
  if (!dsc) {
    free(final_pixels);
    return nullptr;
  }
  memset(dsc, 0, sizeof(*dsc));
  dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
  dsc->header.cf = LV_COLOR_FORMAT_RGB565_SWAPPED;
  dsc->header.w = dst_w;
  dsc->header.h = dst_h;
  dsc->header.stride = dst_w * 2;
  dsc->data_size = final_bytes;
  dsc->data = reinterpret_cast<const uint8_t*>(final_pixels);

  Serial.printf("[MediaCover] HW JPEG: %ux%u -> %ux%u, %u bytes in %u ms\n",
                static_cast<unsigned>(info.width),
                static_cast<unsigned>(info.height),
                static_cast<unsigned>(dst_w),
                static_cast<unsigned>(dst_h),
                static_cast<unsigned>(final_bytes),
                static_cast<unsigned>(millis() - started_ms));
  return dsc;
}
#endif

// The whole cover's pixels and their size, by the CPU.
static uint16_t* decode_media_cover_jpeg(const uint8_t* data, size_t len, MediaCoverDecodeCtx& ctx) {
  // Decoded beside the display when it came (bridge_images.h).
  if (uint16_t* ready = bridge_images::takePixels(data, false, ctx.w, ctx.h)) return ready;

  uint8_t* work = static_cast<uint8_t*>(alloc_media_cover_memory(4096));
  if (!work) return nullptr;

  ctx.data = data;
  ctx.len = len;

  JDEC jd;
  JRESULT rc = jd_prepare(&jd, media_cover_jpeg_input, work, 4096, &ctx);
  if (rc != JDR_OK || jd.width == 0 || jd.height == 0 ||
      jd.width > UINT16_MAX || jd.height > UINT16_MAX) {
    Serial.printf("[MediaCover] JPEG prepare failed: %d\n", static_cast<int>(rc));
    free(work);
    return nullptr;
  }

  const size_t full_pixels = static_cast<size_t>(jd.width) * jd.height;
  if (full_pixels == 0 || full_pixels > (512U * 512U)) {
    Serial.printf("[MediaCover] JPEG too large: %ux%u\n",
                  static_cast<unsigned>(jd.width),
                  static_cast<unsigned>(jd.height));
    free(work);
    return nullptr;
  }

  const size_t full_bytes = full_pixels * sizeof(uint16_t);
  uint16_t* full = static_cast<uint16_t*>(alloc_media_cover_memory(full_bytes, true));
  if (!full) {
    free(work);
    return nullptr;
  }
  memset(full, 0, full_bytes);

  ctx.pixels = full;
  ctx.w = static_cast<uint16_t>(jd.width);
  ctx.h = static_cast<uint16_t>(jd.height);
  rc = jd_decomp(&jd, media_cover_jpeg_output, 0);
  free(work);
  if (rc != JDR_OK) {
    Serial.printf("[MediaCover] JPEG decode failed: %d\n", static_cast<int>(rc));
    free(full);
    return nullptr;
  }
  return full;
}

static lv_image_dsc_t* make_media_cover_decoded_jpeg_dsc(const uint8_t* data, size_t len) {
  if (!is_media_cover_jpeg(data, len) || len < 32) return nullptr;
  MediaCoverDecodeCtx ctx{};
  uint16_t* full = decode_media_cover_jpeg(data, len, ctx);
  if (!full) return nullptr;
  const size_t full_bytes = static_cast<size_t>(ctx.w) * ctx.h * sizeof(uint16_t);

  // Keep enough resolution for the 240x240 media popup. The tile itself still
  // renders the same descriptor at its smaller size. Older firmware keeps its
  // previous 160px limit, so the bridge can publish the larger JPEG without a
  // protocol/version split.
  // At most the Media popup's cover (bridge_images::coverEdge, V2 400): a
  // cap of 240 made the V2 popup show a cover stretched from 240 px.
  const uint16_t kMaxCoverSide = std::max<uint16_t>(240, bridge_images::coverEdge());
  uint16_t dst_w = ctx.w;
  uint16_t dst_h = ctx.h;
  if (dst_w > kMaxCoverSide || dst_h > kMaxCoverSide) {
    if (dst_w >= dst_h) {
      dst_w = kMaxCoverSide;
      dst_h = static_cast<uint16_t>((static_cast<uint32_t>(ctx.h) * dst_w) / ctx.w);
    } else {
      dst_h = kMaxCoverSide;
      dst_w = static_cast<uint16_t>((static_cast<uint32_t>(ctx.w) * dst_h) / ctx.h);
    }
    if (dst_w == 0) dst_w = 1;
    if (dst_h == 0) dst_h = 1;
  }

  uint16_t* final_pixels = full;
  size_t final_bytes = full_bytes;
  if (dst_w != ctx.w || dst_h != ctx.h) {
    final_bytes = static_cast<size_t>(dst_w) * dst_h * sizeof(uint16_t);
    final_pixels = static_cast<uint16_t*>(alloc_media_cover_memory(final_bytes, true));
    if (!final_pixels) {
      free(full);
      return nullptr;
    }
    for (uint16_t y = 0; y < dst_h; ++y) {
      const uint16_t sy = static_cast<uint16_t>((static_cast<uint32_t>(y) * ctx.h) / dst_h);
      for (uint16_t x = 0; x < dst_w; ++x) {
        const uint16_t sx = static_cast<uint16_t>((static_cast<uint32_t>(x) * ctx.w) / dst_w);
        final_pixels[static_cast<size_t>(y) * dst_w + x] =
            full[static_cast<size_t>(sy) * ctx.w + sx];
      }
    }
    free(full);
  }

  lv_image_dsc_t* dsc = static_cast<lv_image_dsc_t*>(alloc_media_cover_memory(sizeof(lv_image_dsc_t)));
  if (!dsc) {
    free(final_pixels);
    return nullptr;
  }

  memset(dsc, 0, sizeof(*dsc));
  dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
  dsc->header.cf = LV_COLOR_FORMAT_RGB565_SWAPPED;
  dsc->header.w = dst_w;
  dsc->header.h = dst_h;
  dsc->header.stride = dst_w * 2;
  dsc->data_size = final_bytes;
  dsc->data = reinterpret_cast<const uint8_t*>(final_pixels);

  Serial.printf("[MediaCover] JPEG decoded: %ux%u -> %ux%u, %u bytes\n",
                static_cast<unsigned>(ctx.w),
                static_cast<unsigned>(ctx.h),
                static_cast<unsigned>(dst_w),
                static_cast<unsigned>(dst_h),
                static_cast<unsigned>(final_bytes));
  return dsc;
}

// Copy pixels from a completed cover descriptor. Each tile still owns its
// buffers, so existing cleanup paths work without reference counting.
static lv_image_dsc_t* clone_media_cover_dsc(const lv_image_dsc_t* source) {
  if (!source || !source->data || !source->data_size) return nullptr;
  uint8_t* pixels = static_cast<uint8_t*>(
      heap_caps_malloc(source->data_size, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!pixels) return nullptr;
  memcpy(pixels, source->data, source->data_size);
  lv_image_dsc_t* dsc = static_cast<lv_image_dsc_t*>(
      alloc_media_cover_memory(sizeof(lv_image_dsc_t)));
  if (!dsc) {
    free(pixels);
    return nullptr;
  }
  *dsc = *source;
  dsc->data = pixels;
  return dsc;
}

// For media tiles sharing a source, return another tile's fully decoded cover
// reference if its hash matches. The caller clones the pixels instead of
// repeating base64 decoding, JPEG decoding and scaling.
static const MediaCoverRef* find_decoded_media_cover_sibling(const MediaCoverRef* self,
                                                             uint32_t hash) {
  if (!hash) return nullptr;
  MediaTileWidgets* const grids[] = {
      g_tab0_media, g_tab1_media, g_tab2_media, g_screensaver_media};
  for (MediaTileWidgets* grid : grids) {
    if (!grid) continue;
    for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
      const MediaCoverRef* ref = grid[i].cover_ref;
      if (!ref || ref == self) continue;
      if (ref->url_hash == hash && ref->dsc) return ref;
    }
  }
  return nullptr;
}

static lv_image_dsc_t* make_media_cover_raw_dsc(const uint8_t* data, size_t len) {
  if (!data || len < 32) return nullptr;

  uint16_t img_w = 0;
  uint16_t img_h = 0;
  const bool is_png = read_media_cover_png_size(data, len, img_w, img_h);
  const bool is_jpeg = !is_png && read_media_cover_jpeg_size(data, len, img_w, img_h);
  if (!is_png && !is_jpeg) return nullptr;

  uint8_t* copy = static_cast<uint8_t*>(alloc_media_cover_memory(len, true));
  if (!copy) return nullptr;
  memcpy(copy, data, len);

  lv_image_dsc_t* dsc = static_cast<lv_image_dsc_t*>(alloc_media_cover_memory(sizeof(lv_image_dsc_t)));
  if (!dsc) {
    free(copy);
    return nullptr;
  }
  memset(dsc, 0, sizeof(*dsc));
  dsc->header.magic = LV_IMAGE_HEADER_MAGIC;
  dsc->header.cf = is_png ? LV_COLOR_FORMAT_RAW_ALPHA : LV_COLOR_FORMAT_RAW;
  dsc->header.w = img_w;
  dsc->header.h = img_h;
  dsc->header.stride = 0;
  dsc->data_size = len;
  dsc->data = copy;
  return dsc;
}

static lv_image_dsc_t* make_media_cover_dsc_from_bytes(const uint8_t* data, size_t len) {
  if (!data || len < 32) return nullptr;
  if (is_media_cover_jpeg(data, len)) {
#if defined(CONFIG_IDF_TARGET_ESP32P4) && SOC_JPEG_DECODE_SUPPORTED
    if (lv_image_dsc_t* hardware = make_media_cover_decoded_jpeg_hw_dsc(data, len)) {
      return hardware;
    }
    Serial.println("[MediaCover] HW JPEG unavailable, using software fallback");
#endif
    return make_media_cover_decoded_jpeg_dsc(data, len);
  }
  if (is_media_cover_png(data, len)) {
    lv_image_dsc_t* dsc = make_media_cover_raw_dsc(data, len);
    if (dsc) {
      Serial.printf("[MediaCover] PNG passed to LVGL decoder: %ux%u\n",
                    static_cast<unsigned>(dsc->header.w),
                    static_cast<unsigned>(dsc->header.h));
    }
    return dsc;
  }
  Serial.printf("[MediaCover] Unknown image format: %02X %02X %02X %02X\n",
                data[0], data[1], data[2], data[3]);
  return nullptr;
}

static lv_image_dsc_t* make_media_cover_dsc_from_base64(const String& encoded) {
  if (!encoded.length()) return nullptr;
  const uint32_t started_ms = millis();
  const size_t cap = base64_decode_expected_len(encoded.length()) + 4;
  if (cap < 32 || cap > (96U * 1024U)) return nullptr;

  uint8_t* decoded = static_cast<uint8_t*>(alloc_media_cover_memory(cap, true));
  if (!decoded) return nullptr;

  base64_decodestate state;
  base64_init_decodestate(&state);
  const int decoded_len = base64_decode_block(
      encoded.c_str(),
      static_cast<int>(encoded.length()),
      reinterpret_cast<char*>(decoded),
      &state);

  if (decoded_len < 32) {
    free(decoded);
    return nullptr;
  }

  Serial.printf("[MediaCover] Cover Base64: encoded=%u decoded=%d bytes magic=%02X %02X %02X %02X\n",
                static_cast<unsigned>(encoded.length()),
                decoded_len,
                decoded[0], decoded[1], decoded[2], decoded[3]);

  const uint32_t base64_done_ms = millis();
  lv_image_dsc_t* dsc = make_media_cover_dsc_from_bytes(decoded, static_cast<size_t>(decoded_len));
  free(decoded);
  Serial.printf("[MediaCover] Processing: base64=%u ms image=%u ms total=%u ms\n",
                static_cast<unsigned>(base64_done_ms - started_ms),
                static_cast<unsigned>(millis() - base64_done_ms),
                static_cast<unsigned>(millis() - started_ms));
  return dsc;
}

static uint8_t* alloc_media_cover_download_buffer(size_t bytes) {
  return static_cast<uint8_t*>(alloc_media_cover_memory(bytes, true));
}

static bool media_cover_network_budget_ok() {
  constexpr size_t kMinInternalFree = 96U * 1024U;
  constexpr size_t kMinInternalLargest = 24U * 1024U;
  const size_t free_internal = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  const size_t largest_internal = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  return free_internal >= kMinInternalFree && largest_internal >= kMinInternalLargest;
}

static bool media_cover_download_allowed(const String& url) {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  if (url.startsWith("https://")) return false;
#endif
  return true;
}

static void log_media_cover_download_blocked() {
  static uint32_t last_log_ms = 0;
  const uint32_t now = millis();
  if (last_log_ms != 0 && static_cast<uint32_t>(now - last_log_ms) < 30000) return;
  last_log_ms = now;
  Serial.println("[MediaCover] HTTPS cover download skipped on ESP32-P4 (Wi-Fi SDIO stability)");
}

static lv_image_dsc_t* download_media_cover_jpeg(const String& url, bool* deferred) {
  if (deferred) *deferred = false;
  if (!url.startsWith("http://") && !url.startsWith("https://")) return nullptr;
  if (!media_cover_download_allowed(url)) {
    log_media_cover_download_blocked();
    return nullptr;
  }
  if (webAdminRecentlyActive(3500) || !media_cover_network_budget_ok()) {
    if (deferred) *deferred = true;
    return nullptr;
  }

  constexpr size_t kMaxDownloadBytes = 96U * 1024U;
  constexpr size_t kReadChunkBytes = 512U;
  Serial.printf("[MediaCover] Downloading: %s\n", url.c_str());
  HTTPClient http;
  http.setTimeout(1200);
  http.setReuse(false);
  http.useHTTP10(true);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);

  NetworkClient plain_client;
  NetworkClientSecure secure_client;
  bool ok_begin = false;
  if (url.startsWith("https://")) {
    secure_client.setInsecure();
    ok_begin = http.begin(secure_client, url);
  } else {
    ok_begin = http.begin(plain_client, url);
  }
  if (!ok_begin) return nullptr;
  http.addHeader("Connection", "close");

  int code = http.GET();
  if (code != HTTP_CODE_OK) {
    Serial.printf("[MediaCover] HTTP %d for cover\n", code);
    http.end();
    plain_client.stop();
    secure_client.stop();
    return nullptr;
  }

  int content_len = http.getSize();
  if (content_len > 0 && static_cast<size_t>(content_len) > kMaxDownloadBytes) {
    Serial.printf("[MediaCover] Cover too large: %d bytes\n", content_len);
    http.end();
    plain_client.stop();
    secure_client.stop();
    return nullptr;
  }

  size_t buffer_cap = (content_len > 0) ? static_cast<size_t>(content_len) : kMaxDownloadBytes;
  if (buffer_cap < 1024) buffer_cap = 1024;
  uint8_t* data = alloc_media_cover_download_buffer(buffer_cap);
  if (!data) {
    Serial.println("[MediaCover] Download buffer missing");
    http.end();
    plain_client.stop();
    secure_client.stop();
    return nullptr;
  }

  NetworkClient* stream = http.getStreamPtr();
  size_t total = 0;
  // The end moves with every chunk read. Compared by signed difference, so
  // the loop also waits when millis() wraps before the end.
  uint32_t deadline = millis() + 2200;
  while (http.connected() && static_cast<int32_t>(millis() - deadline) < 0) {
    if (webAdminRecentlyActive(1000)) {
      if (deferred) *deferred = true;
      free(data);
      http.end();
      plain_client.stop();
      secure_client.stop();
      delay(20);
      return nullptr;
    }
    int available = stream ? stream->available() : 0;
    if (available > 0) {
      size_t room = buffer_cap - total;
      if (!room) {
        Serial.println("[MediaCover] Cover download limit reached");
        free(data);
        http.end();
        plain_client.stop();
        secure_client.stop();
        return nullptr;
      }
      size_t to_read = static_cast<size_t>(available);
      if (to_read > room) to_read = room;
      if (to_read > kReadChunkBytes) to_read = kReadChunkBytes;
      int read_bytes = stream->readBytes(data + total, to_read);
      if (read_bytes > 0) {
        total += static_cast<size_t>(read_bytes);
        deadline = millis() + 900;
        delay(2);
        yield();
      }
    } else {
      if (content_len >= 0 && total >= static_cast<size_t>(content_len)) break;
      delay(5);
      yield();
    }
  }
  http.end();
  plain_client.stop();
  secure_client.stop();
  delay(20);

  if (total < 32) {
    Serial.printf("[MediaCover] Insufficient data: %u bytes\n", static_cast<unsigned>(total));
    free(data);
    return nullptr;
  }

  lv_image_dsc_t* dsc = nullptr;
  if (is_media_cover_jpeg(data, total)) {
    dsc = make_media_cover_raw_dsc(data, total);
  } else if (is_media_cover_png(data, total)) {
    dsc = make_media_cover_raw_dsc(data, total);
    if (dsc) {
      Serial.printf("[MediaCover] PNG passed to LVGL decoder: %ux%u\n",
                    static_cast<unsigned>(dsc->header.w),
                    static_cast<unsigned>(dsc->header.h));
    }
  } else {
    Serial.printf("[MediaCover] Unknown image format: %02X %02X %02X %02X\n",
                  data[0], data[1], data[2], data[3]);
  }
  if (dsc) {
    if (dsc->header.w && dsc->header.h) {
      Serial.printf("[MediaCover] OK: %ux%u, %u bytes\n",
                    static_cast<unsigned>(dsc->header.w),
                    static_cast<unsigned>(dsc->header.h),
                    static_cast<unsigned>(total));
    } else {
      Serial.printf("[MediaCover] OK: RAW, %u bytes\n", static_cast<unsigned>(total));
    }
  }
  free(data);
  return dsc;
}

static bool media_cover_has_hidden_ancestor(lv_obj_t* obj) {
  obj = obj ? lv_obj_get_parent(obj) : nullptr;
  while (obj) {
    if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN)) return true;
    obj = lv_obj_get_parent(obj);
  }
  return false;
}

static bool media_obj_is_visible(lv_obj_t* obj) {
  return obj &&
         !lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) &&
         !media_cover_has_hidden_ancestor(obj);
}

static bool media_widgets_are_visible(const MediaTileWidgets& widgets) {
  return media_obj_is_visible(widgets.cover_clip) ||
         media_obj_is_visible(widgets.cover_image) ||
         media_obj_is_visible(widgets.media_title_label) ||
         media_obj_is_visible(widgets.media_subtitle_label) ||
         media_obj_is_visible(widgets.play_pause_label);
}

// "From cover" (icon color and tile color): reports the color of the cover a
// Media card shows, or no color when it hides the cover. Sampled once per
// cover change, at most 32 x 32 pixels (media/cover_color.h).
static void report_media_cover_color(MediaTileWidgets& widgets, bool visible) {
  lv_obj_t* card = widgets.cover_clip ? lv_obj_get_parent(widgets.cover_clip) : nullptr;
  if (!card) return;
  uint32_t rgb = 0;
  bool known = false;
  const void* src = visible && widgets.cover_image ? lv_image_get_src(widgets.cover_image) : nullptr;
  if (src && lv_image_src_get_type(src) == LV_IMAGE_SRC_VARIABLE) {
    const lv_image_dsc_t* dsc = static_cast<const lv_image_dsc_t*>(src);
    const uint32_t stride = dsc->header.stride ? dsc->header.stride : dsc->header.w * 2U;
    if (dsc->data && dsc->header.cf == LV_COLOR_FORMAT_RGB565_SWAPPED && dsc->header.w && dsc->header.h &&
        stride >= dsc->header.w * 2U &&
        dsc->data_size >= stride * (dsc->header.h - 1U) + dsc->header.w * 2U) {
      known = media_cover_color::pick(dsc->data, dsc->header.w, dsc->header.h, stride, rgb);
    }
  }
  tile_icon_source::set_cover_color(card, known, rgb);
}

static bool set_media_cover_visible(MediaTileWidgets& widgets, bool visible) {
  bool changed = false;
  if (widgets.cover_clip) {
    const bool hidden = lv_obj_has_flag(widgets.cover_clip, LV_OBJ_FLAG_HIDDEN);
    if (visible && hidden) {
      lv_obj_clear_flag(widgets.cover_clip, LV_OBJ_FLAG_HIDDEN);
      changed = true;
    } else if (!visible && !hidden) {
      lv_obj_add_flag(widgets.cover_clip, LV_OBJ_FLAG_HIDDEN);
      changed = true;
    }
  }
  if (widgets.cover_image) {
    const bool hidden = lv_obj_has_flag(widgets.cover_image, LV_OBJ_FLAG_HIDDEN);
    if (visible && hidden) {
      lv_obj_clear_flag(widgets.cover_image, LV_OBJ_FLAG_HIDDEN);
      changed = true;
    } else if (!visible && !hidden) {
      lv_obj_add_flag(widgets.cover_image, LV_OBJ_FLAG_HIDDEN);
      changed = true;
    }
  }
  report_media_cover_color(widgets, visible);
  return changed;
}

struct MediaCoverRequest {
  GridType grid_type;
  uint8_t grid_index = 0;
  uint32_t url_hash = 0;
  char url[512] = {};
};

struct MediaCoverResult {
  GridType grid_type;
  uint8_t grid_index = 0;
  uint32_t url_hash = 0;
  char url[512] = {};
  lv_image_dsc_t* dsc = nullptr;
  bool ok = false;
  bool deferred = false;
};

static QueueHandle_t g_media_cover_request_queue = nullptr;
static QueueHandle_t g_media_cover_result_queue = nullptr;
static TaskHandle_t g_media_cover_task = nullptr;
static uint32_t g_media_cover_request_full_count = 0;
static uint32_t g_media_cover_result_full_count = 0;
static uint32_t g_media_cover_last_download_ms = 0;
static constexpr bool kMediaCoverDownloadsEnabled = true;
static constexpr uint32_t kMediaCoverRetryCooldownMs = 10000;

static void media_cover_worker_task(void*) {
  for (;;) {
    MediaCoverRequest req{};
    if (xQueueReceive(g_media_cover_request_queue, &req, portMAX_DELAY) != pdTRUE) {
      continue;
    }

    MediaCoverResult result{};
    result.grid_type = req.grid_type;
    result.grid_index = req.grid_index;
    result.url_hash = req.url_hash;
    strncpy(result.url, req.url, sizeof(result.url) - 1);
    result.url[sizeof(result.url) - 1] = '\0';
    while (webAdminRecentlyActive(3500)) {
      vTaskDelay(pdMS_TO_TICKS(250));
    }
    const uint32_t now = millis();
    if (g_media_cover_last_download_ms != 0 &&
        static_cast<uint32_t>(now - g_media_cover_last_download_ms) < 1500) {
      vTaskDelay(pdMS_TO_TICKS(1500 - static_cast<uint32_t>(now - g_media_cover_last_download_ms)));
    }
    bool deferred = false;
    result.dsc = download_media_cover_jpeg(String(req.url), &deferred);
    result.ok = result.dsc != nullptr;
    result.deferred = deferred;
    g_media_cover_last_download_ms = millis();

    if (!g_media_cover_result_queue ||
        xQueueSend(g_media_cover_result_queue, &result, 0) != pdTRUE) {
      if ((g_media_cover_result_full_count++ % 5) == 0) {
        Serial.println("[MediaCover] Result queue full, cover dropped");
      }
      // Free inline: free_media_cover_dsc() calls lv_image_cache_drop(), an
      // LVGL API that must not run on the worker task. This descriptor was
      // never an image source and therefore has no cache entry.
      if (result.dsc) {
        if (result.dsc->data) free(const_cast<uint8_t*>(result.dsc->data));
        free(result.dsc);
        result.dsc = nullptr;
      }
    }
  }
}

static bool ensure_media_cover_worker() {
  if (!g_media_cover_request_queue) {
    g_media_cover_request_queue = xQueueCreate(1, sizeof(MediaCoverRequest));
  }
  if (!g_media_cover_result_queue) {
    g_media_cover_result_queue = xQueueCreate(1, sizeof(MediaCoverResult));
  }
  if (!g_media_cover_request_queue || !g_media_cover_result_queue) {
    return false;
  }
  if (!g_media_cover_task) {
    BaseType_t ok = xTaskCreateWithCaps(
        media_cover_worker_task,
        "media_cover",
        16384,
        nullptr,
        1,
        &g_media_cover_task,
        MALLOC_CAP_SPIRAM);
    if (ok != pdPASS) {
      g_media_cover_task = nullptr;
      return false;
    }
  }
  return true;
}

static void queue_media_cover_request(GridType grid_type,
                                      uint8_t grid_index,
                                      MediaCoverRef* ref,
                                      const String& url,
                                      uint32_t hash) {
  if (!ref || !url.length()) return;
  if (ref->requested_url_hash == hash) return;
  if (!media_cover_download_allowed(url)) {
    ref->requested_url_hash = 0;
    log_media_cover_download_blocked();
    return;
  }
  if (!ensure_media_cover_worker()) {
    if ((g_media_cover_request_full_count++ % 5) == 0) {
      Serial.println("[MediaCover] Worker could not be started");
    }
    return;
  }

  MediaCoverRequest req{};
  req.grid_type = grid_type;
  req.grid_index = grid_index;
  req.url_hash = hash;
  strncpy(req.url, url.c_str(), sizeof(req.url) - 1);
  req.url[sizeof(req.url) - 1] = '\0';

  if (xQueueSend(g_media_cover_request_queue, &req, 0) != pdTRUE) {
    if ((g_media_cover_request_full_count++ % 5) == 0) {
      Serial.println("[MediaCover] Request queue full, cover will be retried later");
    }
    return;
  }

  ref->requested_url_hash = hash;
}

// Another cover on a tile that is shown: the S3 RGB panels draw that frame
// hidden and show it at once (like the popups' color step, tile_icon_source
// show_popup_color_step). Drawn into the shown frame the tile came up in
// bands (user 2026-12-09; S3 log b746: 458x254 in 5 flushes). A tile of a
// page kept in the background is not visible and draws nothing.
static void draw_cover_frame_hidden(lv_obj_t* cover_image) {
#if defined(DEVICE_HIDDEN_UI_FRAME)
  if (!cover_image || !lv_obj_is_visible(cover_image)) return;
  if (DeviceImpl::displayBeginAtomicFrame("media-cover")) hidden_ui_frame_redraw_all();
#else
  (void)cover_image;
#endif
}

static void process_media_cover_results() {
  if (!g_media_cover_result_queue) return;

  MediaCoverResult result{};
  for (uint8_t processed = 0; processed < 1 &&
       xQueueReceive(g_media_cover_result_queue, &result, 0) == pdTRUE; ++processed) {
    MediaTileWidgets* target = tile_renderer_get_media_widgets(result.grid_type);
    if (!target || result.grid_index >= TILES_PER_GRID) {
      free_media_cover_dsc(result.dsc);
      continue;
    }

    MediaTileWidgets& widgets = target[result.grid_index];
    MediaCoverRef* ref = widgets.cover_ref;
    if (!widgets.cover_image || !ref || ref->requested_url_hash != result.url_hash) {
      free_media_cover_dsc(result.dsc);
      continue;
    }

    ref->requested_url_hash = 0;
    if (result.deferred) {
      if (result.url[0]) {
        queue_media_cover_request(result.grid_type, result.grid_index, ref, String(result.url), result.url_hash);
      }
      free_media_cover_dsc(result.dsc);
      continue;
    }
    if (!result.ok || !result.dsc) {
      ref->failed_url_hash = result.url_hash;
      ref->failed_at_ms = millis();
      // A failed replacement does not invalidate the displayed artwork.
      // Keep the tile and popup stable while the existing retry path runs.
      free_media_cover_dsc(result.dsc);
      continue;
    }

    lv_image_dsc_t* old = ref->dsc;
    lv_image_dsc_t* old_popup = ref->popup_dsc;
    lv_image_dsc_t* tile_dsc = make_media_tile_cover_dsc(result.dsc, lv_obj_get_style_width(widgets.cover_clip, LV_PART_MAIN));
    draw_cover_frame_hidden(widgets.cover_image);
    lv_image_set_src(widgets.cover_image, tile_dsc ? tile_dsc : result.dsc);
    const bool cover_visibility_changed = set_media_cover_visible(widgets, true);
    if (widgets.icon_label) lv_obj_clear_flag(widgets.icon_label, LV_OBJ_FLAG_HIDDEN);
    if (cover_visibility_changed) {
      set_media_cover_text_layout(widgets, true);
    }

    ref->dsc = tile_dsc ? tile_dsc : result.dsc;
    ref->popup_dsc = tile_dsc ? result.dsc : nullptr;
    ref->url_hash = result.url_hash;
    ref->embedded_url_hash = 0;
    ref->failed_url_hash = 0;
    ref->failed_at_ms = 0;
    {
      String entity_id = media_entity_for_grid_index(result.grid_type, result.grid_index);
      if (entity_id.length()) {
        update_media_popup_cover(entity_id.c_str(), ref->popup_dsc ? ref->popup_dsc : ref->dsc, ref->url_hash);
      }
    }
    result.dsc = nullptr;
    free_media_cover_dsc(old);
    free_media_cover_dsc(old_popup);
  }
}

static void update_media_cover(GridType grid_type,
                               uint8_t grid_index,
                               MediaTileWidgets& widgets,
                               const String& raw_url) {
  String url = raw_url;
  url.trim();
  if (!widgets.cover_image || !widgets.cover_ref) return;
  MediaCoverRef* ref = widgets.cover_ref;

  if (!url.length()) {
    ref->source_url = "";
    ref->embedded_url_hash = 0;
    ref->requested_url_hash = 0;
    ref->failed_url_hash = 0;
    ref->failed_at_ms = 0;
    const bool cover_visibility_changed = set_media_cover_visible(widgets, false);
    if (widgets.icon_label) lv_obj_clear_flag(widgets.icon_label, LV_OBJ_FLAG_HIDDEN);
    if (cover_visibility_changed) {
      set_media_cover_text_layout(widgets, false);
    }
    return;
  }

  uint32_t hash = fnv1a_hash(url.c_str());
  if (ref->source_url != url) {
    ref->source_url = url;
    // Reject an older result even if the new request cannot be queued yet.
    ref->requested_url_hash = 0;
    ref->failed_url_hash = 0;
    ref->failed_at_ms = 0;
  }

  if (!kMediaCoverDownloadsEnabled) {
    ref->requested_url_hash = 0;
    return;
  }

  if (ref->dsc && (ref->url_hash == hash || ref->embedded_url_hash == hash)) {
    ref->requested_url_hash = 0;
    const bool cover_visibility_changed = set_media_cover_visible(widgets, true);
    if (widgets.icon_label) lv_obj_clear_flag(widgets.icon_label, LV_OBJ_FLAG_HIDDEN);
    if (cover_visibility_changed) {
      set_media_cover_text_layout(widgets, true);
    }
    return;
  }
  if (!media_cover_download_allowed(url)) {
    ref->requested_url_hash = 0;
    ref->failed_url_hash = 0;
    ref->failed_at_ms = 0;
    // state_fast carries URLs before the Bridge sends MQTT pixels. P4's
    // HTTPS restriction must never hide an already displayed MQTT cover.
    log_media_cover_download_blocked();
    return;
  }
  if (ref->failed_url_hash == hash) {
    const uint32_t failed_age = static_cast<uint32_t>(millis() - ref->failed_at_ms);
    if (ref->failed_at_ms != 0 && failed_age < kMediaCoverRetryCooldownMs) return;
    ref->failed_url_hash = 0;
    ref->failed_at_ms = 0;
  }

  // If another tile has already downloaded and decoded this URL, clone its
  // pixels instead of starting another HTTP download.
  if (const MediaCoverRef* sibling = find_decoded_media_cover_sibling(ref, hash)) {
    lv_image_dsc_t* cloned_popup = clone_media_cover_dsc(sibling->popup_dsc ? sibling->popup_dsc : sibling->dsc);
    lv_image_dsc_t* cloned = cloned_popup ? make_media_tile_cover_dsc(cloned_popup, lv_obj_get_style_width(widgets.cover_clip, LV_PART_MAIN)) : nullptr;
    if (cloned_popup && !cloned) { cloned = cloned_popup; cloned_popup = nullptr; }
    if (cloned) {
      lv_image_dsc_t* old = ref->dsc;
      lv_image_dsc_t* old_popup = ref->popup_dsc;
      draw_cover_frame_hidden(widgets.cover_image);
      lv_image_set_src(widgets.cover_image, cloned);
      const bool cover_visibility_changed = set_media_cover_visible(widgets, true);
      if (widgets.icon_label) lv_obj_clear_flag(widgets.icon_label, LV_OBJ_FLAG_HIDDEN);
      if (cover_visibility_changed) {
        set_media_cover_text_layout(widgets, true);
      }
      ref->dsc = cloned;
      ref->popup_dsc = cloned_popup;
      ref->source_url = url;
      ref->url_hash = hash;
      ref->embedded_url_hash = 0;
      ref->requested_url_hash = 0;
      ref->failed_url_hash = 0;
      ref->failed_at_ms = 0;
      free_media_cover_dsc(old);
      free_media_cover_dsc(old_popup);
      Serial.println("[MediaCover] Cover adopted from neighboring tile (no download)");
      return;
    }
    free_media_cover_dsc(cloned);
    free_media_cover_dsc(cloned_popup);
  }

  if (media_cover_has_hidden_ancestor(widgets.cover_clip ? widgets.cover_clip : widgets.cover_image)) return;

  queue_media_cover_request(grid_type, grid_index, ref, url, hash);
}

// What a cover's pixels decode from: the Base64 text embedded in a media
// state, or the bytes of the Bridge's picture (bridge_images.h).
struct MediaCoverSource {
  const String* base64 = nullptr;
  const uint8_t* bytes = nullptr;
  size_t length = 0;
  const char* tag = "mqtt";      // MediaCoverRef::source_url
  const char* label = "MQTT";    // in the log
};

static lv_image_dsc_t* decode_media_cover_source(const MediaCoverSource& source) {
  return source.base64 ? make_media_cover_dsc_from_base64(*source.base64)
                       : make_media_cover_dsc_from_bytes(source.bytes, source.length);
}

// Shows a cover's pixels (content hash `hash`) on a tile: unchanged pixels
// stay, a sibling tile's pixels are copied, otherwise `source` is decoded.
static bool show_media_cover_pixels(MediaTileWidgets& widgets, uint32_t hash,
                                    uint32_t embedded_url_hash, const MediaCoverSource& source) {
  if (!widgets.cover_image || !widgets.cover_ref) return false;
  MediaCoverRef* ref = widgets.cover_ref;
  if (ref->url_hash == hash && ref->dsc) {
    ref->source_url = source.tag;
    ref->embedded_url_hash = embedded_url_hash;
    ref->requested_url_hash = 0;
    ref->failed_url_hash = 0;
    ref->failed_at_ms = 0;
    const bool cover_visibility_changed = set_media_cover_visible(widgets, true);
    if (widgets.icon_label) lv_obj_clear_flag(widgets.icon_label, LV_OBJ_FLAG_HIDDEN);
    if (cover_visibility_changed) {
      set_media_cover_text_layout(widgets, true);
    }
    return true;
  }

  // If another media tile shows this source, clone its already decoded and
  // scaled cover pixels instead of repeating the work.
  lv_image_dsc_t* dsc = nullptr;
  lv_image_dsc_t* popup_dsc = nullptr;
  uint32_t tile_scale_ms = 0;
  bool adopted_from_sibling = false;
  if (const MediaCoverRef* sibling = find_decoded_media_cover_sibling(ref, hash)) {
    const auto* full = sibling->popup_dsc ? sibling->popup_dsc : sibling->dsc;
    popup_dsc = clone_media_cover_dsc(full);
    if (popup_dsc) {
      dsc = make_media_tile_cover_dsc(popup_dsc, lv_obj_get_style_width(widgets.cover_clip, LV_PART_MAIN));
      if (!dsc) { dsc = popup_dsc; popup_dsc = nullptr; }
    }
    if (dsc) {
      adopted_from_sibling = true;
    } else {
      free_media_cover_dsc(dsc);
      free_media_cover_dsc(popup_dsc);
    }
  }

  if (!adopted_from_sibling) {
    lv_image_dsc_t* decoded_dsc = decode_media_cover_source(source);
    if (!decoded_dsc) {
      Serial.printf("[MediaCover] %s cover could not be decoded\n", source.label);
      return false;
    }

    // Prepare the actual tile size once. Larger tiles use the existing 240px
    // source; smaller tiles retain their cheap, pre-scaled redraw path.
    const uint32_t tile_scale_started_ms = millis();
    lv_image_dsc_t* tile_dsc = make_media_tile_cover_dsc(decoded_dsc, lv_obj_get_style_width(widgets.cover_clip, LV_PART_MAIN));
    tile_scale_ms = millis() - tile_scale_started_ms;
    dsc = decoded_dsc;
    if (tile_dsc) {
      dsc = tile_dsc;
      popup_dsc = decoded_dsc;
    }
  }

  lv_image_dsc_t* old = ref->dsc;
  lv_image_dsc_t* old_popup = ref->popup_dsc;
  draw_cover_frame_hidden(widgets.cover_image);
  lv_image_set_src(widgets.cover_image, dsc);
  const bool cover_visibility_changed = set_media_cover_visible(widgets, true);
  if (widgets.icon_label) lv_obj_clear_flag(widgets.icon_label, LV_OBJ_FLAG_HIDDEN);
  if (cover_visibility_changed) {
    set_media_cover_text_layout(widgets, true);
  }

  ref->dsc = dsc;
  ref->popup_dsc = popup_dsc;
  ref->source_url = source.tag;
  ref->url_hash = hash;
  ref->embedded_url_hash = embedded_url_hash;
  ref->requested_url_hash = 0;
  ref->failed_url_hash = 0;
  ref->failed_at_ms = 0;
  free_media_cover_dsc(old);
  free_media_cover_dsc(old_popup);
  if (adopted_from_sibling) {
    Serial.printf("[MediaCover] %s cover adopted from neighboring tile (no re-decode)\n", source.label);
  } else {
    Serial.printf("[MediaCover] %s cover loaded (tile scaling=%u ms)\n", source.label,
                  static_cast<unsigned>(tile_scale_ms));
  }
  return true;
}

static bool update_media_cover_from_base64(MediaTileWidgets& widgets, const String& raw_data,
                                         const String& source_url = String()) {
  String encoded = raw_data;
  encoded.trim();
  if (!widgets.cover_image || !widgets.cover_ref || !encoded.length()) return false;
  MediaCoverSource source;
  source.base64 = &encoded;
  return show_media_cover_pixels(widgets, fnv1a_hash(encoded.c_str()),
                                 source_url.length() ? fnv1a_hash(source_url.c_str()) : 0, source);
}

// Panels on the direct link show the Bridge's picture of the player
// (bridge_images.h), keyed by the state's "image_key": a picture is shown only
// with its song; until the new song's picture arrives the tile keeps its
// cover, as with every other replacement. An empty key clears the cover.
static bool bridge_pictures_enabled() {
  return networkManager.linkConfigured();
}

static void show_media_picture(MediaTileWidgets& widgets, const bridge_images::Picture& picture) {
  MediaCoverSource source;
  source.bytes = picture.jpeg;
  source.length = picture.length;
  source.tag = "image";
  source.label = "Bridge picture";
  show_media_cover_pixels(widgets, fnv1a_hash(picture.key), 0, source);
}

static void update_media_cover_from_picture(GridType grid_type, uint8_t grid_index,
                                            MediaTileWidgets& widgets, const String& key) {
  MediaCoverRef* ref = widgets.cover_ref;
  if (!ref || !widgets.cover_image) return;
  strlcpy(ref->image_key, key.c_str(), sizeof(ref->image_key));
  if (!key.length()) {
    update_media_cover(grid_type, grid_index, widgets, String());
    return;
  }
  const bridge_images::Picture* picture =
      bridge_images::find(media_entity_for_grid_index(grid_type, grid_index).c_str());
  if (picture && strcmp(picture->key, ref->image_key) == 0) show_media_picture(widgets, *picture);
}

void tile_renderer_media_picture_arrived(const char* entity_id) {
  const bridge_images::Picture* picture = bridge_images::find(entity_id);
  if (!picture) return;
  const GridType types[] = {GridType::TAB0, GridType::TAB1, GridType::TAB2, GridType::SCREENSAVER};
  MediaTileWidgets* const grids[] = {g_tab0_media, g_tab1_media, g_tab2_media, g_screensaver_media};
  for (size_t grid = 0; grid < 4; ++grid) {
    if (!grids[grid]) continue;
    for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
      MediaTileWidgets& widgets = grids[grid][i];
      if (!widgets.cover_ref || strcmp(widgets.cover_ref->image_key, picture->key) != 0) continue;
      if (!media_entity_for_grid_index(types[grid], i).equalsIgnoreCase(entity_id)) continue;
      show_media_picture(widgets, *picture);
      update_media_popup_from_widgets(types[grid], i, widgets);
    }
  }
}

static void retry_failed_media_covers_for_grid(GridType grid_type, MediaTileWidgets* target) {
  if (!target) return;
  for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
    MediaTileWidgets& widgets = target[i];
    MediaCoverRef* ref = widgets.cover_ref;
    if (!ref || !widgets.cover_image || ref->requested_url_hash != 0) continue;
    if (ref->failed_url_hash == 0 || ref->failed_at_ms == 0 || !ref->source_url.length()) continue;

    const uint32_t failed_age = static_cast<uint32_t>(millis() - ref->failed_at_ms);
    if (failed_age < kMediaCoverRetryCooldownMs) continue;
    if (media_cover_has_hidden_ancestor(widgets.cover_clip ? widgets.cover_clip : widgets.cover_image)) continue;
    if (!media_cover_download_allowed(ref->source_url)) {
      ref->failed_url_hash = 0;
      ref->failed_at_ms = 0;
      log_media_cover_download_blocked();
      continue;
    }

    const uint32_t hash = fnv1a_hash(ref->source_url.c_str());
    ref->failed_url_hash = 0;
    ref->failed_at_ms = 0;
    queue_media_cover_request(grid_type, i, ref, ref->source_url, hash);
  }
}

static void process_pending_media_cover_retries() {
  retry_failed_media_covers_for_grid(GridType::TAB0, g_tab0_media);
  retry_failed_media_covers_for_grid(GridType::TAB1, g_tab1_media);
  retry_failed_media_covers_for_grid(GridType::TAB2, g_tab2_media);
  retry_failed_media_covers_for_grid(GridType::SCREENSAVER,
                                     g_screensaver_media);
}

void update_media_tile_state(GridType grid_type, uint8_t grid_index, const char* payload) {
  if (grid_index >= TILES_PER_GRID || !payload) return;
  MediaTileWidgets* target = tile_renderer_get_media_widgets(grid_type);

  MediaTileWidgets& widgets = target[grid_index];
  if (!widgets.icon_label && !widgets.media_title_label &&
      !widgets.media_subtitle_label && !widgets.state_label) {
    return;
  }
  // State colors follow the tile's surface (tile_surface, tile_icon_disc.h).
  const ui_theme::SurfaceScope surface =
      tile_surface::scope(widgets.icon_label ? widgets.icon_label : widgets.media_title_label);

  const char* payload_start = payload;
  while (*payload_start == ' ' || *payload_start == '\t' ||
         *payload_start == '\r' || *payload_start == '\n') {
    ++payload_start;
  }
  if (!*payload_start) return;

  const uint32_t payload_hash = fnv1a_hash(payload_start);
  if (widgets.last_payload_hash == payload_hash) return;
  widgets.last_payload_hash = payload_hash;
  // The fields only the Media popup shows (features, shuffle, repeat,
  // sources, the group, artist and album), also while it is closed.
  if (*payload_start == '{') media_popup_note_state(media_entity_for_grid_index(grid_type, grid_index), payload_start);

  String state;
  String title;
  String artist;
  String album;
  String app;
  String source;
  String channel;
  float volume_level = 0.0f;
  bool has_volume_level = false;
  float media_position = 0.0f;
  float media_duration = 0.0f;
  bool has_media_position = false;
  bool has_media_duration = false;
  String position_updated_at;
  bool is_muted = false;
  bool has_muted = false;

  const bool is_json_payload = *payload_start == '{';
  if (is_json_payload) {
    extract_json_string_field_cstr(payload_start, "state", state);
    extract_json_string_field_cstr(payload_start, "media_title", title);
    extract_json_string_field_cstr(payload_start, "media_artist", artist);
    extract_json_string_field_cstr(payload_start, "media_album_name", album);
    extract_json_string_field_cstr(payload_start, "app_name", app);
    extract_json_string_field_cstr(payload_start, "source", source);
    extract_json_string_field_cstr(payload_start, "media_channel", channel);
    has_volume_level = extract_json_number_field_cstr(payload_start, "volume_level", volume_level);
    if (!has_volume_level) {
      has_volume_level = extract_json_number_field_cstr(payload_start, "volume", volume_level);
    }
    has_media_position = extract_json_number_field_cstr(payload_start, "media_position", media_position);
    has_media_duration = extract_json_number_field_cstr(payload_start, "media_duration", media_duration);
    extract_json_string_field_cstr(payload_start, "media_position_updated_at", position_updated_at);
    has_muted = extract_json_bool_field_cstr(payload_start, "is_volume_muted", is_muted);
    if (!has_muted) {
      has_muted = extract_json_bool_field_cstr(payload_start, "muted", is_muted);
    }
  } else {
    state = payload_start;
    state.trim();
  }

  decode_basic_json_escapes(state);
  decode_basic_json_escapes(title);
  decode_basic_json_escapes(artist);
  decode_basic_json_escapes(album);
  decode_basic_json_escapes(app);
  decode_basic_json_escapes(source);
  decode_basic_json_escapes(channel);
  sanitize_media_display_text(title);
  sanitize_media_display_text(artist);
  sanitize_media_display_text(album);
  sanitize_media_display_text(app);
  sanitize_media_display_text(source);
  sanitize_media_display_text(channel);

  if (has_volume_level) {
    if (volume_level > 1.0f && volume_level <= 100.0f) {
      volume_level /= 100.0f;
    }
    if (volume_level < 0.0f) volume_level = 0.0f;
    if (volume_level > 1.0f) volume_level = 1.0f;
  }
  widgets.has_media_volume = has_volume_level;
  widgets.media_volume_level = has_volume_level ? volume_level : 0.0f;
  if (has_muted) widgets.media_is_muted = is_muted;
  // The position is Home Assistant's at media_position_updated_at: a state
  // that repeats the last report (a volume change) keeps the running
  // position; a new one counts the time since it was taken (media_position.h).
  const bool had_position = widgets.has_media_position;
  widgets.has_media_position = has_media_position && has_media_duration && media_duration > 0.0f;
  widgets.media_duration = widgets.has_media_position ? media_duration : 0.0f;
  const bool playing = state.equalsIgnoreCase("playing");
  double position_updated = -1.0;
  if (!media_progress::parse_utc(position_updated_at.c_str(), position_updated)) position_updated = -1.0;
  const bool same_report = had_position && widgets.has_media_position &&
                           media_position == widgets.media_position_reported &&
                           position_updated == widgets.media_position_updated &&
                           playing == widgets.media_position_playing;
  if (!widgets.has_media_position) {
    widgets.media_position = 0.0f;
    widgets.media_position_received_ms = 0;
    widgets.media_position_reported = -1.0f;
    widgets.media_position_updated = -1.0;
  } else if (!same_report) {
    struct timeval now {};
    gettimeofday(&now, nullptr);
    widgets.media_position =
        media_progress::now_position(media_position, media_duration, playing, now.tv_sec + now.tv_usec / 1e6,
                                     position_updated >= 0.0, position_updated);
    widgets.media_position_received_ms = millis();
    widgets.media_position_reported = media_position;
    widgets.media_position_updated = position_updated;
  }
  widgets.media_position_playing = playing;

  String main_text = media_first_non_empty(title, channel);
  const bool has_real_media_title = main_text.length() > 0;
  if (!main_text.length()) {
    main_text = media_empty_title_label(state);
  }
  String subtitle = media_first_non_empty(artist, album, app, source);
  if (media_text_same(subtitle, main_text)) {
    subtitle = "";
  }
  String media_text_key = main_text;
  media_text_key += '\x1f';
  media_text_key += subtitle;
  const uint32_t media_text_hash = fnv1a_hash(media_text_key.c_str());
  widgets.last_media_text_hash = media_text_hash;

  // Artwork is independent of title/state. Lightweight payloads omit it;
  // explicit empty/null fields clear it, and URL changes must always apply.
  const bool should_update_cover = is_json_payload && media_artwork::has_fields(payload_start);
  // Home Assistant disables the controls of an unavailable player.
  widgets.available = !state.equalsIgnoreCase("unavailable");
  for (lv_obj_t* label : {widgets.previous_label, widgets.play_pause_label, widgets.next_label}) {
    lv_obj_t* button = label ? lv_obj_get_parent(label) : nullptr;
    if (!button || lv_obj_has_state(button, LV_STATE_DISABLED) == !widgets.available) continue;
    if (widgets.available) lv_obj_remove_state(button, LV_STATE_DISABLED);
    else lv_obj_add_state(button, LV_STATE_DISABLED);
  }
  // The buttons the player offers in its state, like Home Assistant's media
  // card and the popup (media_controls::shown; user 2026-12-03: an idle
  // player showed previous and next). A plain state or an older Bridge
  // without features keeps all three.
  float features = 0.0f;
  const bool has_features = is_json_payload &&
                            extract_json_number_field_cstr(payload_start, "supported_features", features) &&
                            isfinite(features) && features >= 0.0f;
  const media_controls::Shown shown =
      media_controls::shown(state.c_str(), has_features, has_features ? static_cast<uint32_t>(lroundf(features)) : 0U);
  const bool shown_flags[] = {shown.previous, shown.play_pause, shown.next};
  lv_obj_t* const controls[] = {widgets.previous_label, widgets.play_pause_label, widgets.next_label};
  for (size_t i = 0; i < 3; ++i) {
    lv_obj_t* button = controls[i] ? lv_obj_get_parent(controls[i]) : nullptr;
    if (!button || lv_obj_has_flag(button, LV_OBJ_FLAG_HIDDEN) == !shown_flags[i]) continue;
    if (shown_flags[i]) lv_obj_remove_flag(button, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(button, LV_OBJ_FLAG_HIDDEN);
  }
  // The tile's speaker and three dots (#159, tile_extras.h): what the player
  // offers in this report.
  if (widgets.volume_button || widgets.more_button) {
    media_tile_extras::Report extras;
    extras.state = state.c_str();
    extras.has_features = has_features;
    extras.features = has_features ? static_cast<uint32_t>(lroundf(features)) : 0U;
    extras.has_volume = widgets.has_media_volume;
    extras.volume = widgets.media_volume_level;
    extras.muted = widgets.media_is_muted;
    String repeat;
    if (is_json_payload) {
      extras.has_shuffle = extract_json_bool_field_cstr(payload_start, "shuffle", extras.shuffle);
      extract_json_string_field_cstr(payload_start, "repeat", repeat);
    }
    extras.repeat = repeat.c_str();
    media_tile_extras::apply(widgets, extras);
  }
  if (widgets.play_pause_label) {
    String icon = getMdiChar(media_icon_for_state(state));
    if (icon.length()) {
      set_label_text_if_changed(widgets.play_pause_label, icon);
      lv_obj_clear_flag(widgets.play_pause_label, LV_OBJ_FLAG_HIDDEN);
    }
  }
  // The tile's icon in the player's state form, the same as the popup's
  // head (state_icon.h); a hidden icon stays hidden.
  const media_state_icon::Form icon_form = media_state_icon::form_of(state);
  widgets.icon_form = static_cast<uint8_t>(icon_form);
  if (widgets.icon_label && !lv_obj_has_flag(widgets.icon_label, LV_OBJ_FLAG_HIDDEN)) {
    const Tile* tile = tile_renderer_get_tile_config(grid_type, grid_index);
    if (tile && tile->type == TILE_MEDIA) {
      const String icon = getMdiChar(media_state_icon::name(media_tile_icon_name(*tile), icon_form));
      if (icon.length()) tile_rule_icon::set_glyph(widgets.icon_label, icon.c_str());
    }
  }

  bool text_layout_dirty = false;
  // The playing bars over the title (playing_bars.h): shown while a song
  // plays or pauses, moving while it plays (their timer, renderer.cpp).
  if (widgets.bars) {
    const bool bars_shown = playing || state.equalsIgnoreCase("paused");
    if (lv_obj_has_flag(widgets.bars, LV_OBJ_FLAG_HIDDEN) == bars_shown) {
      if (bars_shown) lv_obj_remove_flag(widgets.bars, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(widgets.bars, LV_OBJ_FLAG_HIDDEN);
      text_layout_dirty = true;
    }
    if (lv_obj_has_state(widgets.bars, LV_STATE_CHECKED) != playing) {
      if (playing) lv_obj_add_state(widgets.bars, LV_STATE_CHECKED);
      else lv_obj_remove_state(widgets.bars, LV_STATE_CHECKED);
      lv_obj_invalidate(widgets.bars);
    }
  }
  bool title_text_changed = false;
  bool subtitle_text_changed = false;
  if (widgets.media_title_label) {
    text_layout_dirty |= set_label_long_mode_if_changed(widgets.media_title_label,
                                                        has_real_media_title ? LV_LABEL_LONG_SCROLL : LV_LABEL_LONG_DOT);
    title_text_changed = set_label_text_if_changed(widgets.media_title_label, main_text);
    text_layout_dirty |= title_text_changed;
  }
  if (widgets.media_subtitle_label) {
    const bool was_hidden = lv_obj_has_flag(widgets.media_subtitle_label, LV_OBJ_FLAG_HIDDEN);
    if (subtitle.length()) {
      text_layout_dirty |= set_label_long_mode_if_changed(widgets.media_subtitle_label, LV_LABEL_LONG_SCROLL);
      subtitle_text_changed = set_label_text_if_changed(widgets.media_subtitle_label, subtitle);
      text_layout_dirty |= subtitle_text_changed;
      lv_obj_clear_flag(widgets.media_subtitle_label, LV_OBJ_FLAG_HIDDEN);
      if (was_hidden) text_layout_dirty = true;
    } else {
      text_layout_dirty |= set_label_text_if_changed(widgets.media_subtitle_label, "");
      lv_obj_add_flag(widgets.media_subtitle_label, LV_OBJ_FLAG_HIDDEN);
      if (!was_hidden) text_layout_dirty = true;
    }
    if (text_layout_dirty) {
      set_media_cover_text_layout(widgets, widgets.cover_clip && !lv_obj_has_flag(widgets.cover_clip, LV_OBJ_FLAG_HIDDEN));
    }
  }
  if (title_text_changed) restart_visible_media_text_scroll(widgets.media_title_label);
  if (subtitle_text_changed) restart_visible_media_text_scroll(widgets.media_subtitle_label);
  // The header's state line beside the disc (renderer.cpp, tile_header.h).
  if (widgets.state_label) set_label_text_if_changed(widgets.state_label, media_state_label::text(state));

  String image_key;
  if (should_update_cover && bridge_pictures_enabled() &&
      media_artwork::read_string(payload_start, "image_key", image_key)) {
    update_media_cover_from_picture(grid_type, grid_index, widgets, image_key);
  } else if (should_update_cover) {
    String cover_url;
    String cover_data;
    if (!media_artwork::read_string(payload_start, "entity_picture", cover_url)) {
      media_artwork::read_string(payload_start, "media_image_url", cover_url);
    }
    media_artwork::read_string(payload_start, "entity_picture_data", cover_data);
    decode_basic_json_escapes(cover_url);
    decode_basic_json_escapes(cover_data);

    if (cover_data.length()) {
      update_media_cover_from_base64(widgets, cover_data, cover_url);
    } else {
      update_media_cover(grid_type, grid_index, widgets, cover_url);
    }
  }

  update_media_popup_from_widgets(grid_type, grid_index, widgets, state);
}

void queue_media_tile_update(GridType grid_type, uint8_t grid_index, const char* payload) {
  if (grid_index >= TILES_PER_GRID || !payload) return;

  uint8_t idx = g_media_tail;
  while (idx != g_media_head) {
    MediaUpdate& pending = g_media_queue[idx];
    if (pending.valid &&
        pending.grid_type == grid_type &&
        pending.grid_index == grid_index) {
      if (pending.payload.equals(payload)) return;
      pending.payload = String(payload);
      return;
    }
    idx = (idx + 1) % MEDIA_QUEUE_SIZE;
  }

  uint8_t next_head = (g_media_head + 1) % MEDIA_QUEUE_SIZE;
  if (next_head == g_media_tail) {
    if ((g_media_overflow_count++ % 10) == 0) {
      Serial.println("[Queue] FULL! Oldest media update will be overwritten");
    }
    g_media_queue[g_media_tail].payload = static_cast<const char*>(nullptr);
    g_media_queue[g_media_tail].valid = false;
    g_media_tail = (g_media_tail + 1) % MEDIA_QUEUE_SIZE;
  }

  g_media_queue[g_media_head].grid_type = grid_type;
  g_media_queue[g_media_head].grid_index = grid_index;
  g_media_queue[g_media_head].payload = String(payload);
  g_media_queue[g_media_head].valid = true;
  g_media_head = next_head;
}

// A slot with an update still waiting shows something older in a moment.
template <typename Update>
static bool waits_for_slot(const Update* queue, uint8_t size, uint8_t tail, uint8_t head, GridType grid_type,
                           uint8_t grid_index) {
  for (uint8_t i = tail; i != head; i = (i + 1) % size) {
    if (queue[i].valid && queue[i].grid_type == grid_type && queue[i].grid_index == grid_index) return true;
  }
  return false;
}

bool tile_renderer_shows_payload(GridType grid_type, uint8_t index, const Tile& tile, const char* payload,
                                 uint32_t payload_hash) {
  if (index >= TILES_PER_GRID || !payload) return false;
  switch (tile.type) {
    case TILE_SENSOR: {
      const SensorTileWidgets& widgets = tile_renderer_get_sensor_widgets(grid_type)[index];
      return widgets.shown_with != 0 && widgets.shown_hash == payload_hash &&
             widgets.shown_with == sensor_text_basis(get_sensor_decimals(grid_type, index)) &&
             !waits_for_slot(g_update_queue, QUEUE_SIZE, g_queue_tail, g_queue_head, grid_type, index);
    }
    case TILE_SWITCH: {
      const SwitchTileWidgets& widgets = tile_renderer_get_switch_widgets(grid_type)[index];
      if (widgets.applied_hash == 0 || widgets.applied_hash != payload_hash ||
          memcmp(&widgets.applied, &tile_renderer_get_switch_states(grid_type)[index], sizeof(SwitchState)) != 0) {
        return false;
      }
      for (uint8_t i = g_switch_tail; i != g_switch_head; i = (i + 1) % SWITCH_QUEUE_SIZE) {
        const SwitchUpdate& waiting = g_switch_queue[i];
        if (waiting.valid && waiting.grid_type == grid_type && (waiting.grid_indices >> index & 1U)) return false;
      }
      return true;
    }
    case TILE_WEATHER: {
      if (grid_type == GridType::SCREENSAVER) return false;
      const WeatherTileWidgets& widgets = tile_renderer_get_weather_widgets(grid_type)[index];
      return widgets.last_payload_hash != 0 &&
             widgets.last_payload_hash == weather_state_hash(tile, weather_moment(tile, payload), payload_hash) &&
             !waits_for_slot(g_weather_queue, WEATHER_QUEUE_SIZE, g_weather_tail, g_weather_head, grid_type, index);
    }
    case TILE_MEDIA: {
      const MediaTileWidgets& widgets = tile_renderer_get_media_widgets(grid_type)[index];
      return widgets.last_payload_hash != 0 && widgets.last_payload_hash == payload_hash &&
             !waits_for_slot(g_media_queue, MEDIA_QUEUE_SIZE, g_media_tail, g_media_head, grid_type, index);
    }
    default:
      return false;
  }
}

static void process_media_state_updates(uint8_t max_updates) {
  uint8_t processed = 0;
  while (g_media_tail != g_media_head && (max_updates == 0 || processed < max_updates)) {
    MediaUpdate& upd = g_media_queue[g_media_tail];
    if (upd.valid) {
      update_media_tile_state(upd.grid_type, upd.grid_index, upd.payload.c_str());
      upd.valid = false;
      ++processed;
    }
    upd.payload = static_cast<const char*>(nullptr);
    g_media_tail = (g_media_tail + 1) % MEDIA_QUEUE_SIZE;
  }
}

void process_media_update_queue(uint8_t max_updates) {
  process_media_state_updates(max_updates);
  process_media_cover_results();
  process_pending_media_cover_retries();
}

void process_idle_media_updates() {
  static uint32_t last_batch_ms = 0;
  const bool pending = g_media_tail != g_media_head ||
      (g_media_cover_result_queue && uxQueueMessagesWaiting(g_media_cover_result_queue) != 0);
  if (media_updates::idle_batch_due(pending, millis(), last_batch_ms)) {
    // The result queue has capacity one. Prioritize it, otherwise consume one
    // state. Retry scans keep their existing cadence in the normal batches.
    if (g_media_cover_result_queue && uxQueueMessagesWaiting(g_media_cover_result_queue) != 0)
      process_media_cover_results();
    else process_media_state_updates(1);
  }
}

/* === Thread-safe tile graph history queue (MQTT -> main loop) === */
struct TileGraphHistoryUpdate {
  String entity_id;
  String payload;
  bool valid = false;
};

// Answers wait here until the loop applies them: several graph tiles ask at
// once (tile_graph_service_periodic), and one slot lost every answer but the
// last of a loop pass. Bounded: when full, the oldest answer is replaced.
constexpr size_t kTileGraphQueueSlots = 4;
static TileGraphHistoryUpdate g_tile_graph_history[kTileGraphQueueSlots];
static size_t g_tile_graph_next = 0;

static bool extract_numeric_for_chart(const String& text, float& out) {
  String normalized = text;
  normalized.trim();
  if (!normalized.length()) return false;
  normalized.replace(",", ".");
  char* end = nullptr;
  float f = strtof(normalized.c_str(), &end);
  if (!end || end == normalized.c_str()) return false;
  if (isnan(f) || isinf(f)) return false;
  out = f;
  return true;
}

// A day answer kept per entity, whichever page is shown (tile_graph_days.h),
// without touching a graph. False for an answer that is not a day: the
// popup's 6H and 7D answers come through here too and replaced the tile's day
// until the next refresh.
static bool keep_tile_graph_day(const char* payload, String& entity_id) {
  if (!payload || !*payload) return false;
  String json = payload;
  if (!extract_json_string_field(json, "entity_id", entity_id)) return false;
  float hours = 24.0f;
  if (extract_json_number_field(json, "hours", hours) && lroundf(hours) != 24) return false;
  tile_graph_days::keep(entity_id.c_str(), payload, millis());
  return true;
}

// The day's values on every graph tile of the grid that shows the entity.
static void fill_tile_graphs(const TileGridConfig& grid, SensorTileWidgets* sensors, const String& entity_id,
                             const String& json) {
  for (uint8_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& tile = grid.tiles[i];
    if (tile.type != TILE_SENSOR) continue;
    if (tile.sensor_display_mode != 2) continue;  // Only graph mode
    if (!tile.sensor_entity.equalsIgnoreCase(entity_id)) continue;

    SensorTileWidgets& w = sensors[i];
    if (!w.chart || !w.series) continue;

    // Extract values array
    String values_str;
    int start = json.indexOf("\"values\"");
    if (start < 0) continue;
    int arr_start = json.indexOf('[', start);
    int arr_end = json.indexOf(']', arr_start);
    if (arr_start < 0 || arr_end < arr_start) continue;
    values_str = json.substring(arr_start + 1, arr_end);

    // Count and parse values
    std::vector<float> values;
    values.reserve(100);
    const char* ptr = values_str.c_str();
    while (*ptr) {
      while (*ptr && (*ptr == ' ' || *ptr == ',')) ++ptr;
      if (!*ptr) break;

      // Handle "null" or "unavailable"
      if (strncmp(ptr, "null", 4) == 0) {
        values.push_back(NAN);
        ptr += 4;
        continue;
      }
      if (*ptr == '"') {
        // Skip string values like "unavailable"
        ++ptr;
        while (*ptr && *ptr != '"') ++ptr;
        if (*ptr == '"') ++ptr;
        values.push_back(NAN);
        continue;
      }

      char* end = nullptr;
      float val = hometiles_json::listNumber(ptr, &end);
      if (end == ptr) {
        ++ptr;
        continue;
      }
      ptr = end;
      if (isfinite(val)) {
        values.push_back(val);
      } else {
        values.push_back(NAN);
      }
    }

    if (values.empty()) {
      lv_chart_set_point_count(w.chart, 1);
      lv_chart_set_value_by_id(w.chart, w.series, 0, LV_CHART_POINT_NONE);
      lv_chart_refresh(w.chart);
      Serial.printf("[TileGraph] History cleared for %s (0 points)\n", entity_id.c_str());
      continue;
    }

    // Fill missing buckets as HA does: carry the last valid value forward,
    // and fill the leading gap with the first valid value.
    size_t first_valid = values.size();
    for (size_t j = 0; j < values.size(); ++j) {
      if (isfinite(values[j])) {
        first_valid = j;
        break;
      }
    }
    if (first_valid < values.size()) {
      float last = values[first_valid];
      for (size_t j = 0; j < first_valid; ++j) {
        values[j] = last;
      }
      for (size_t j = first_valid + 1; j < values.size(); ++j) {
        if (!isfinite(values[j])) {
          values[j] = last;
        } else {
          last = values[j];
        }
      }
    }

    // One point per four pixels of the graph's width (the mean of each run,
    // about the mockup's 96 points on a two-cell tile): the area below the
    // line draws one rect and one triangle per segment (area_graph.h), and
    // the line stays a calm line instead of LVGL's crowded mode of upright
    // strokes. The popup keeps every point.
    const int32_t graph_w = lv_obj_get_content_width(w.chart);
    const size_t target = graph_w > 8 ? static_cast<size_t>(graph_w / 4) : 96;
    if (values.size() > target && target >= 2) {
      std::vector<float> reduced(target);
      for (size_t j = 0; j < target; ++j) {
        const size_t from = j * values.size() / target;
        const size_t to = std::max(from + 1, (j + 1) * values.size() / target);
        float sum = 0.0f;
        size_t valid = 0;
        for (size_t k = from; k < to; ++k) {
          if (!isfinite(values[k])) continue;
          sum += values[k];
          ++valid;
        }
        reduced[j] = valid ? sum / valid : NAN;
      }
      values.swap(reduced);
    }

    // Calculate min/max for range
    float min_v = 0.0f, max_v = 0.0f;
    bool has_range = false;
    for (float v : values) {
      if (!isfinite(v)) continue;
      if (!has_range) {
        min_v = max_v = v;
        has_range = true;
      } else {
        if (v < min_v) min_v = v;
        if (v > max_v) max_v = v;
      }
    }

    // Determine scale factor
    int scale = 1;
    if (has_range) {
      float span = max_v - min_v;
      if (span <= 10.0f) {
        scale = 100;
      } else if (span <= 100.0f) {
        scale = 10;
      }
      float max_abs = fmaxf(fabsf(min_v), fabsf(max_v));
      while (scale > 1 && (max_abs * scale) > 30000.0f) {
        scale /= 10;
      }
    }

    // Update chart
    lv_chart_set_point_count(w.chart, static_cast<uint16_t>(values.size()));
    for (size_t j = 0; j < values.size(); ++j) {
      float v = values[j];
      if (!isfinite(v)) {
        lv_chart_set_value_by_id(w.chart, w.series, static_cast<uint16_t>(j), LV_CHART_POINT_NONE);
      } else {
        lv_chart_set_value_by_id(w.chart, w.series, static_cast<uint16_t>(j),
                                 static_cast<lv_coord_t>(lroundf(v * scale)));
      }
    }

    // Set range
    if (has_range) {
      if (min_v == max_v) {
        min_v -= 1.0f;
        max_v += 1.0f;
      }
      lv_chart_set_range(w.chart, LV_CHART_AXIS_PRIMARY_Y,
                         static_cast<lv_coord_t>(floorf(min_v * scale)),
                         static_cast<lv_coord_t>(ceilf(max_v * scale)));
    }

    lv_chart_refresh(w.chart);
    Serial.printf("[TileGraph] History applied for %s (%zu points)\n", entity_id.c_str(), values.size());
  }
}

static void apply_tile_graph_history(const char* target_entity, const char* payload) {
  if (!payload || !*payload) return;

  // Parse JSON to get entity_id and values
  String json = payload;
  String entity_id;
  if (!keep_tile_graph_day(payload, entity_id)) return;

  // Matching graph tiles on the shown page (TAB0, the active grid) and on
  // an open screensaver (user 2026-10-31).
  struct GraphTarget {
    const TileGridConfig* grid;
    SensorTileWidgets* sensors;
  };
  const GraphTarget targets[] = {{&tileConfig.getActiveGrid(), g_tab0_sensors},
                                 {image_screensaver_tile_grid(), g_screensaver_sensors}};
  for (const GraphTarget& target : targets) {
    if (!target.grid || !target.sensors) continue;
    fill_tile_graphs(*target.grid, target.sensors, entity_id, json);
  }
}

void queue_tile_graph_history(const char* entity_id, const char* payload, size_t len) {
  if (!payload || len == 0) return;
  TileGraphHistoryUpdate& slot = g_tile_graph_history[g_tile_graph_next];
  g_tile_graph_next = (g_tile_graph_next + 1) % kTileGraphQueueSlots;
  if (slot.valid) {
    // More answers in one loop pass than slots (V2 b845: seven after a
    // 315 ms Web Admin request; the three oldest, PV graphs of a prepared
    // page, were dropped and the page came up with empty graphs). The answer
    // that makes room stays as its entity's day; a shown graph takes it on
    // the next round.
    String kept_entity;
    if (keep_tile_graph_day(slot.payload.c_str(), kept_entity)) tile_graph_request_soon();
  }
  slot.entity_id = entity_id ? entity_id : "";
  slot.payload = String(payload).substring(0, len);
  slot.valid = true;
}

void process_tile_graph_queue() {
  // Oldest first.
  for (size_t i = 0; i < kTileGraphQueueSlots; ++i) {
    TileGraphHistoryUpdate& slot = g_tile_graph_history[(g_tile_graph_next + i) % kTileGraphQueueSlots];
    if (!slot.valid) continue;
    apply_tile_graph_history(slot.entity_id.c_str(), slot.payload.c_str());
    slot.valid = false;
    slot.payload = String();
  }
}

// Whether a graph tile's chart holds a day (a point that is not
// LV_CHART_POINT_NONE).
static bool tile_graph_has_day(const SensorTileWidgets& widgets) {
  if (!widgets.chart || !widgets.series) return false;
  const int32_t* values = lv_chart_get_series_y_array(widgets.chart, widgets.series);
  const uint32_t count = lv_chart_get_point_count(widgets.chart);
  for (uint32_t i = 0; values && i < count; ++i) {
    if (values[i] != LV_CHART_POINT_NONE) return true;
  }
  return false;
}

// The shown grid's graph tiles ask for their day once the connection is up
// and every five minutes after (the Bridge's day comes in 5-minute steps),
// so the graph follows the day also while the value stays the same (a PV
// sensor at 0 at night has no new state). A round asks one tile at a time,
// spread evenly over the five minutes, never all at once (user 2026-10-31:
// sparing, nothing may stall). A round starts a few seconds after the last
// one's answers stopped being replayed (mqtt_handlers.cpp keeps an answer
// for one step), so every turn gets a new day.
// A tile without its day asks at once, one every 0.3 s: when it is built
// (tile_graph_request_soon), every 15 s while it has none, and when its page
// is shown; so does every graph when a round comes far too late. Offline a request is dropped (mqttPublishHistoryRequest), so a
// tile built at boot stayed empty until its popup asked (user log
// 2026-10-26); the first request after connecting timed out while the Bridge
// was not ready yet, and its late answer came while another page was shown,
// where apply_tile_graph_history finds no tile for it (user log 2026-10-28:
// graphs empty until pressed).
constexpr uint32_t kTileGraphRefreshMs = 5UL * 60UL * 1000UL + 5UL * 1000UL;
constexpr uint32_t kTileGraphRetryMs = 15UL * 1000UL;
constexpr uint32_t kTileGraphCatchUpGapMs = 300UL;
// Between the days asked for ahead, for graphs of pages that are not shown.
constexpr uint32_t kTileGraphAheadGapMs = 1000UL;
// A kept day this old is asked for again ahead, whichever page shows it.
// Later than a round, so a shown graph's own turn always comes first.
constexpr uint32_t kTileGraphAheadRefreshMs = kTileGraphRefreshMs + 30UL * 1000UL;
enum : uint8_t { kTileGraphNotDue = 0, kTileGraphDue = 1, kTileGraphMissing = 2 };
// The graph slots: the shown page's tiles, then an open screensaver's (user
// 2026-10-31: Sensor graphs on the screensaver too).
constexpr uint16_t kTileGraphSlots = 2 * TILES_PER_GRID;
static uint8_t g_tile_graph_due[kTileGraphSlots] = {};
static bool g_tile_graph_online = false;
static uint32_t g_tile_graph_asked_ms = 0;
static uint32_t g_tile_graph_retried_ms = 0;
// The last request (0 = the round's first turn may go at once) and the gap
// between the turns of this round.
static uint32_t g_tile_graph_sent_ms = 0;
static uint32_t g_tile_graph_turn_ms = 0;
// The last day asked for ahead; these have their own gap, so they never push
// a round's turn back.
static uint32_t g_tile_graph_ahead_ms = 0;
static bool g_tile_graph_page_shown = false;

// A slot's tile and widgets; false when it shows no graph (or no
// screensaver is open for the screensaver's slots).
static bool tile_graph_slot(uint16_t slot, const Tile*& tile, SensorTileWidgets*& widgets) {
  const bool page = slot < TILES_PER_GRID;
  const TileGridConfig* grid = page ? &tileConfig.getActiveGrid() : image_screensaver_tile_grid();
  SensorTileWidgets* sensors = page ? g_tab0_sensors : g_screensaver_sensors;
  if (!grid || !sensors) return false;
  const uint8_t index = static_cast<uint8_t>(slot % TILES_PER_GRID);
  tile = &grid->tiles[index];
  widgets = &sensors[index];
  return tile->type == TILE_SENSOR && tile->sensor_display_mode == 2 && widgets->chart && tile->sensor_entity.length();
}

void tile_graph_request_soon() { g_tile_graph_page_shown = true; }

// A graph without its day takes the kept one (tile_graph_days.h): a page
// shown for the first time or built again has its graphs at once instead of
// one every 0.3 s. The kept days are asked for again ahead
// (kTileGraphAheadRefreshMs), so only one that missed two rounds is asked for
// right away; the graph shows the older day meanwhile.
// hidden_ms: how long the shown page was hidden. A page graph that still has
// its day takes a kept one that came in that time, before the page's first
// frame; 0 leaves graphs with a day alone.
void tile_graph_show_kept_days(uint32_t hidden_ms) {
  const uint32_t now = millis();
  for (uint16_t i = 0; i < kTileGraphSlots; ++i) {
    const Tile* tile = nullptr;
    SensorTileWidgets* widgets = nullptr;
    if (!tile_graph_slot(i, tile, widgets)) continue;
    const bool empty = !tile_graph_has_day(*widgets);
    if (!empty && (!hidden_ms || i >= TILES_PER_GRID)) continue;
    uint32_t age_ms = 0;
    const char* kept = tile_graph_days::day(tile->sensor_entity.c_str(), now, age_ms);
    if (!kept) continue;
    if (!empty && age_ms >= hidden_ms) continue;
    apply_tile_graph_history(tile->sensor_entity.c_str(), kept);
    if (age_ms >= 2 * kTileGraphRefreshMs) g_tile_graph_due[i] = kTileGraphMissing;
  }
}

// The graphs of a page that is prepared but not shown: the kept days that
// came since `hidden_ms` ago, as its showing would take them, about 1.5 ms
// each before its first frame (V2 log 2026-12-23: 7 ms with five graphs).
void tile_graph_fill_hidden(const TileGridConfig& grid, SensorTileWidgets* sensors, uint32_t hidden_ms) {
  const uint32_t now = millis();
  for (uint8_t i = 0; sensors && i < TILES_PER_GRID; ++i) {
    const Tile& tile = grid.tiles[i];
    if (tile.type != TILE_SENSOR || tile.sensor_display_mode != 2 || !sensors[i].chart ||
        !tile.sensor_entity.length()) {
      continue;
    }
    uint32_t age_ms = 0;
    const char* kept = tile_graph_days::day(tile.sensor_entity.c_str(), now, age_ms);
    if (!kept || (age_ms >= hidden_ms && tile_graph_has_day(sensors[i]))) continue;
    fill_tile_graphs(grid, sensors, tile.sensor_entity, String(kept));
  }
}

void tile_graph_service_periodic() {
  if (!networkManager.isMqttConnected()) {
    g_tile_graph_online = false;
    return;
  }
  const uint32_t now = millis();
  const bool refresh = !g_tile_graph_online || (uint32_t)(now - g_tile_graph_asked_ms) >= kTileGraphRefreshMs;
  const bool retry = g_tile_graph_page_shown || (uint32_t)(now - g_tile_graph_retried_ms) >= kTileGraphRetryMs;
  if (refresh || retry) {
    tile_graph_show_kept_days(0);
    // A round far too late (display sleep, a reconnect) catches every graph
    // up like a missing day instead of spreading old graphs over minutes.
    const bool late = refresh && (!g_tile_graph_online ||
                                  (uint32_t)(now - g_tile_graph_asked_ms) >= 2 * kTileGraphRefreshMs);
    uint16_t graphs = 0;
    for (uint16_t i = 0; i < kTileGraphSlots; ++i) {
      const Tile* tile = nullptr;
      SensorTileWidgets* widgets = nullptr;
      if (!tile_graph_slot(i, tile, widgets)) {
        g_tile_graph_due[i] = kTileGraphNotDue;
        continue;
      }
      ++graphs;
      if (late || !tile_graph_has_day(*widgets)) g_tile_graph_due[i] = kTileGraphMissing;
      else if (refresh && g_tile_graph_due[i] == kTileGraphNotDue) g_tile_graph_due[i] = kTileGraphDue;
    }
    if (refresh) {
      g_tile_graph_online = true;
      g_tile_graph_asked_ms = now;
      g_tile_graph_turn_ms = graphs ? kTileGraphRefreshMs / graphs : 0;
      g_tile_graph_sent_ms = 0;
    }
    g_tile_graph_page_shown = false;
    g_tile_graph_retried_ms = now;
  }
  // A missing day first, then the round's next turn.
  int pick = -1;
  for (uint16_t i = 0; i < kTileGraphSlots; ++i) {
    if (g_tile_graph_due[i] == kTileGraphMissing) {
      pick = i;
      break;
    }
    if (pick < 0 && g_tile_graph_due[i] == kTileGraphDue) pick = i;
  }
  const bool turn_waits = pick >= 0 && g_tile_graph_due[pick] == kTileGraphDue && g_tile_graph_sent_ms != 0 &&
                          (uint32_t)(now - g_tile_graph_sent_ms) < g_tile_graph_turn_ms;
  if (pick < 0 || turn_waits) {
    // Nothing to ask for the shown page right now (also between a round's
    // turns): the day of a graph on a page that is built but not shown, so
    // it is there when the page comes, and a kept day that got old, so the
    // page comes with current graphs.
    if (g_tile_graph_sent_ms != 0 && (uint32_t)(now - g_tile_graph_sent_ms) < kTileGraphAheadGapMs) return;
    if (g_tile_graph_ahead_ms != 0 && (uint32_t)(now - g_tile_graph_ahead_ms) < kTileGraphAheadGapMs) return;
    if (const char* entity = tile_graph_days::ask_next(now, kTileGraphAheadRefreshMs)) {
      g_tile_graph_ahead_ms = now ? now : 1;
      request_tile_graph_history(entity);
    }
    return;
  }
  const Tile* tile = nullptr;
  SensorTileWidgets* widgets = nullptr;
  if (!tile_graph_slot(static_cast<uint16_t>(pick), tile, widgets)) {
    g_tile_graph_due[pick] = kTileGraphNotDue;
    return;
  }
  const uint32_t gap = g_tile_graph_due[pick] == kTileGraphMissing ? kTileGraphCatchUpGapMs : g_tile_graph_turn_ms;
  if (g_tile_graph_sent_ms != 0 && (uint32_t)(now - g_tile_graph_sent_ms) < gap) return;
  g_tile_graph_due[pick] = kTileGraphNotDue;
  g_tile_graph_sent_ms = now ? now : 1;
  request_tile_graph_history(tile->sensor_entity.c_str());
}

void request_tile_graph_history(const char* entity_id) {
  if (!entity_id || !*entity_id) return;
  if (String(entity_id).startsWith("__")) return;  // Skip preload entities
  mqttPublishHistoryRequest(entity_id);
  Serial.printf("[TileGraph] History requested for %s\n", entity_id);
}

/* === Helpers === */
void set_label_style(lv_obj_t* lbl, lv_color_t c, const lv_font_t* f) {
  lv_obj_set_style_text_color(lbl, c, 0);
  lv_obj_set_style_text_font(lbl, f, 0);
  if (f == FONT_MDI_ICONS) {
    tile_layout::apply_mdi_icon_scale(lbl);
  }
}

void set_tile_grid_cell(lv_obj_t* obj, uint8_t col, uint8_t row, uint8_t span_w, uint8_t span_h) {
  if (!obj) return;
  // The grid's tracks: the profile's, or the shown grid's with its half row
  // (grid_layout.h, tab_tiles_unified.cpp create_tiles_grid).
  const int cols = grid_layout::head_bar() ? GRID_SHOWN_COLS : GRID_COLS;
  const int rows = grid_layout::head_bar() ? grid_layout::whole_rows(grid_layout::shown()) : GRID_ROWS;
  if (col >= cols || row >= rows) return;
  uint8_t w = span_w < 1 ? 1 : span_w;
  uint8_t h = span_h < 1 ? 1 : span_h;
  if (w > cols - col) w = static_cast<uint8_t>(cols - col);
  if (h > rows - row) h = static_cast<uint8_t>(rows - row);
  lv_obj_set_grid_cell(obj,
      LV_GRID_ALIGN_STRETCH, col, w,
      LV_GRID_ALIGN_STRETCH, row, h);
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

void render_tile_grid_begin(lv_obj_t* parent, const TileGridConfig& config, GridType grid_type,
                            lv_obj_t** out_tile_objs) {
  // Memory monitoring before reset.
  uint32_t heap_before = ESP.getFreeHeap();
  uint32_t psram_before = ESP.getFreePsram();
  Serial.printf("[TileRenderer] Loading %d tiles... | Heap: %u KB | PSRAM: %u KB\n",
                TILES_PER_GRID, heap_before / 1024, psram_before / 1024);

  // Reset sensor widget pointers for this grid to avoid stale references
  clear_sensor_widgets(grid_type);
  clear_switch_widgets(grid_type);
  reset_binary_sensor_widgets(grid_type);
  clear_weather_widgets(grid_type);
  clear_media_widgets(grid_type);

  if (parent == nullptr) {
    Serial.println("[TileRenderer] ERROR: Parent is NULL!");
    return;
  }

  if (out_tile_objs) {
    for (size_t i = 0; i < TILES_PER_GRID; ++i) {
      out_tile_objs[i] = nullptr;
    }
  }

  bool occupied[GRID_SPACE_ROWS][GRID_SPACE_COLS] = {};
  for (int i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& tile = config.tiles[i];
    if (tile.type == TILE_EMPTY) continue;
    float col = 0;
    float row = 0;
    float span_w = 1;
    float span_h = 1;
    if (!get_tile_layout(tile, col, row, span_w, span_h)) continue;
    mark_occupied(occupied, col, row, span_w, span_h);
  }

  // The empty cells of the shown grid (grid_layout.h).
  for (uint8_t r = 0; r < GRID_SHOWN_ROWS; ++r) {
    for (uint8_t c = 0; c < GRID_SHOWN_COLS; ++c) {
      if (!occupied[r][c]) {
        render_empty_tile(parent, c, r);
      }
    }
    yield();
  }
}

bool render_grid_tile(lv_obj_t* parent, const TileGridConfig& config, uint8_t index, GridType grid_type,
                      scene_publish_cb_t scene_cb, lv_obj_t** out_tile_objs) {
  if (!parent || index >= TILES_PER_GRID || config.tiles[index].type == TILE_EMPTY) return false;
  Tile layout_tile = config.tiles[index];
  float col = 0, row = 0, span_w = 1, span_h = 1;
  if (!get_tile_layout(layout_tile, col, row, span_w, span_h)) return false;
  Serial.printf("[TileRenderer] Creating tile %d/%d...\n", index + 1, TILES_PER_GRID);
  layout_tile.col = col;
  layout_tile.row = row;
  layout_tile.span_w = span_w;
  layout_tile.span_h = span_h;
  lv_obj_t* tile_obj = render_tile(parent, col, row, layout_tile, index, grid_type, scene_cb);
  if (out_tile_objs) out_tile_objs[index] = tile_obj;
  Serial.printf("[TileRenderer] Tile %d/%d complete\n", index + 1, TILES_PER_GRID);
  return true;
}

// A tile in its own color (not Global, not "From icon").
static bool tile_has_own_color(const Tile& tile) { return tileHasOwnColor(tile); }

// The surface a tile draws on (tile_surface in tile_icon_disc.h, user 2026-10-10):
// a tile in its own color follows that color's lightness (a black tile is the
// light theme's screen: the theme); every other tile, and the screensaver (a
// photo frame), keeps the theme. The screensaver's theme is its own design
// (user 2026-10-11): it renders its tiles on that screen (tile_screen.h), so
// they fill and color like the pages in that design (user 2026-11-02: as a
// Light or Dark surface of their own they never filled).
static uint8_t tile_surface_rule_of(const Tile& tile, GridType grid_type);

static uint8_t tile_surface_of(const Tile& tile, GridType grid_type) {
  // A Camera tile's head over its picture: dark or light in either theme,
  // or the design's (types/camera/picture.h).
  if (grid_type != GridType::SCREENSAVER && camera_picture::head_over_picture(tile)) {
    return camera_picture::light_head(tile)  ? tile_surface::kLight
           : camera_picture::dark_head(tile) ? tile_surface::kDark
                                             : tile_surface::kNone;
  }
  // A tile that is always filled in the light theme (kNeutralIdle: its icon's
  // color or the idle grey) is drawn filled from the start: a later tint only
  // changes its card color, like the dark theme (user 2026-10-10: colors
  // built up late while the tile switched from white to filled).
  if (tile_surface_rule_of(tile, grid_type) & tile_surface::kNeutralIdle) return tile_surface::kJewel;
  if (grid_type == GridType::SCREENSAVER || !tile_has_own_color(tile)) return tile_surface::kNone;
  const uint32_t own = tileBgColorRgb(tile);
  if (!own) return tile_surface::kNone;
  return tone_color::light_surface(own) ? tile_surface::kLight : tile_surface::kDark;
}

// The rule of a filled tile (tile_surface set_rule, 0 = none): in the light
// theme a tile with "Ausfuellen" (tileFills) is filled from the
// start, with its icon's color or, without one, the neutral grey
// (kNeutralIdle; user 2026-10-10). A Switch tile (lights, switches) is filled
// only while it is on: off it keeps the white card, so a white light that is
// on (filled grey) never looks like one that is off (#130, user 2026-10-26).
// A rule row with its own "Fuellen" (user 2026-10-11)
// changes a tile between the white and the filled look while it runs: filled
// while a row with "Fuellen" matches, white while a row without it matches.
// Every other tile keeps the theme's card. The screensaver's tiles too, in
// its own design (the open screen's theme).
static uint8_t tile_surface_rule_of(const Tile& tile, GridType grid_type) {
  (void)grid_type;
  if (tile.type == TILE_EMPTY || !ui_theme::theme_light() || tile_has_own_color(tile) ||
      camera_picture::head_over_picture(tile)) {
    return 0;
  }
  if (tileFills(tile)) {
    return tile.type == TILE_SWITCH ? tile_surface::kFollowTint : tile_surface::kFollowTint | tile_surface::kNeutralIdle;
  }
  return tile_icon_colors::rows_fill(tile.icon_colors.c_str()) ? tile_surface::kFollowTint : 0;
}

lv_obj_t* render_tile(lv_obj_t* parent, int col, int row, const Tile& tile, uint8_t index, GridType grid_type, scene_publish_cb_t scene_cb) {
  // Serial.printf("[render_tile] Index=%d, Type=%d, Title='%s'\n", index, tile.type, tile.title.c_str());

  const TileTypeDescriptor* desc = get_tile_type_descriptor(tile.type);
  if (desc && desc->render) {
    // On its screen's design: a screensaver tile on the screensaver's own
    // (its grid's mark, tile_screen.h), every other tile on the panel's.
    const ui_theme::SurfaceScope on_screen(-1, nullptr,
                                           grid_type == GridType::SCREENSAVER ? tile_screen::of(parent) : -1);
    // The whole tile draws with its surface's rules; its card keeps the
    // surface for every later color change (tile_surface::scope).
    const uint8_t surface = tile_surface_of(tile, grid_type);
    const int8_t surface_theme = tile_surface::theme_of(surface);
    const ui_theme::SurfaceScope scope(surface_theme >= 0 ? surface_theme : ui_theme::kThemeSurface);
    lv_obj_t* tile_obj =
        desc->render(parent, col, row, tile, index, grid_type, scene_cb);
    // Its rounded fill, frame line, icon discs, control bars and pills drawn
    // from kept corners (rounded_corners.h). First, so the probe below times
    // the corners with everything else.
    rounded_corners::attach_tree(tile_obj);
    // What it costs in large frames (tile_frame_probe.h).
    tile_frame_probe::watch(tile_obj, index, static_cast<uint8_t>(tile.type));
    tile_surface::set(tile_obj, surface);
    if (const uint8_t rule = tile_surface_rule_of(tile, grid_type)) {
      // A tile filled from the start stays filled (its base is kJewel).
      tile_surface::set_rule(tile_obj, surface == tile_surface::kJewel ? tile_surface::kJewel : tile_surface::kNone,
                             rule);
    }
    apply_fractional_tile_geometry(tile_obj, tile);
    // Rules (forced icon color, tile tint) from the cached states, before the
    // discs take the icon color and the background. A tint may change the
    // surface (tile_surface rule).
    tile_icon_source::refresh_card(tile_obj, tile);
    tile_icon_source::settle_filled(tile_obj);
    // Every circle shows, in its icon's color (user 2026-10-11: no circle
    // options per tile or global).
    tile_icon_disc::apply_tile_options(tile_obj, 0, true);
    disable_pressed_recolor(tile_obj);
    tile_press::apply(tile_obj);
    if (!tileBorderEnabled(tile)) ui_surface_style::disable_tile_border(tile_obj);
    // "Transparent" (tileTransparent): no card and no line; a press still
    // shows, as the theme's pressed card.
    if (tile_obj && tileTransparent(tile)) {
      lv_obj_set_style_bg_opa(tile_obj, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
      lv_obj_set_style_bg_color(tile_obj, lv_color_hex(tone_color::pressed_card(ui_theme::card())),
                                LV_PART_MAIN | LV_STATE_PRESSED);
      lv_obj_set_style_bg_opa(tile_obj, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_PRESSED);
      ui_surface_style::disable_tile_border(tile_obj);
    }
    // Normal grids use the global display option. The screensaver has its own setting and
    // applies it after rendering in image_screensaver.cpp.
    if (tile_obj && grid_type != GridType::SCREENSAVER && tile.type != TILE_EMPTY) {
      ui_surface_style::apply_global_tile_border(tile_obj);
    }
    return tile_obj;
  }
  return render_empty_tile(parent, col, row);
}

void update_sensor_tile_value(GridType grid_type, uint8_t grid_index, const char* value, const char* unit) {
  if (grid_index >= TILES_PER_GRID) {
    return;
  }

  SensorTileWidgets* target = tile_renderer_get_sensor_widgets(grid_type);
  lv_obj_t* value_label = target[grid_index].value_label;
  if (!value_label) {
    return;
  }
  target[grid_index].shown_with = 0;
  // State colors follow the tile's surface (tile_surface, tile_icon_disc.h).
  const ui_theme::SurfaceScope surface = tile_surface::scope(value_label);

  if (target[grid_index].gauge && value) {
    float numeric = 0.0f;
    if (parse_sensor_number(String(value), numeric)) {
      const int32_t mapped = map_gauge_arc_value(numeric,
                                                 target[grid_index].gauge_min,
                                                 target[grid_index].gauge_max);
      lv_arc_set_value(target[grid_index].gauge, mapped);
    }
  }
  // A look shows the value on its gauge; an unknown or unavailable state
  // empties it.
  if (lv_obj_t* look = target[grid_index].look) {
    float numeric = NAN;
    if (!value || !parse_sensor_number(String(value), numeric)) numeric = NAN;
    sensor_look_view::set_value(look, numeric);
  }

  String displayValue = value ? String(value) : String();
  displayValue.trim();

  String lower = displayValue;
  lower.toLowerCase();
  if (lower == "unavailable" || lower == "unknown" || lower == "none" || lower == "null") {
    displayValue = "--";
  }

  // Format using the tile's configured decimal places.
  if (displayValue.length() > 0 &&
      displayValue != "--" &&
      !displayValue.equalsIgnoreCase("unavailable")) {
    uint8_t decimals = get_sensor_decimals(grid_type, grid_index);
    apply_decimals(displayValue, decimals);
  }

  // Show "--" for an empty or unavailable value.
  if (displayValue.length() == 0 || displayValue.equalsIgnoreCase("unavailable")) {
    displayValue = "--";
  }

  // The unit a step smaller right after the value, like the weather
  // forecast (value_unit.h, user 2026-10-26). The Bridge repeats unchanged
  // states (minute snapshot, reconnects): show() hands LVGL changed texts
  // only, since lv_label_set_text() always relayouts and redraws.
  String unit_text = unit && displayValue != "--" ? String(unit) : String();
  unit_text.trim();
  value_unit::show(value_label, target[grid_index].unit_label, displayValue, unit_text);

  // Per-tile icon colors follow every state update; "--" covers empty,
  // unavailable and unknown states, which keep the default white icon.
  // Tiles without icon colors keep their icon untouched.
  if (lv_obj_t* icon = target[grid_index].icon_label) {
    const Tile* tile = tile_renderer_get_tile_config(grid_type, grid_index);
    if (tile && tile->icon_colors.length()) {
      tile_icon_color_rules::apply(icon, tile->icon_colors.c_str(),
                                   displayValue != "--", value, nullptr,
                                   lv_color_hex(ui_theme::text()));
    }
    // The graph's line takes the icon's color when it draws
    // (sensor_graph_area_cb): a new icon color redraws it.
    lv_obj_t* chart = target[grid_index].chart;
    lv_chart_series_t* series = target[grid_index].series;
    if (chart && series &&
        !lv_color_eq(lv_chart_get_series_color(chart, series), lv_obj_get_style_text_color(icon, LV_PART_MAIN))) {
      lv_obj_invalidate(chart);
    }
    // A look's lit places take the icon's color when it draws.
    if (target[grid_index].look) sensor_look_view::sync_color(target[grid_index].look);
  }
}
