#pragma once

#include "src/tiles/runtime/tile_renderer.h"
#include "src/types/value/value_control.h"
#include "src/types/device/device_updates.h"
#include "src/types/power_flow/flow_updates.h"
#include "src/types/calendar/calendar_updates.h"

// tab_tiles_unified.cpp: recolors icon-and-title tiles from their source entity.
void process_icon_source_updates();
// tab_tiles_unified.cpp: the Weather tiles at a new hour.
void process_weather_hour();

enum class TileUpdateBudget : uint8_t {
  Active,
  DrainAll,
};

// Run on the main loop task, which owns the tile widgets and their queues.
// Keep the service order and active limits together when adding a tile type.
// The caller owns camera gating, idle timing, and on-demand graph processing.
// A compile-time budget preserves direct calls without a runtime registry.
template <TileUpdateBudget budget>
inline void process_tile_update_queues() {
  constexpr bool drain_all = budget == TileUpdateBudget::DrainAll;
  process_sensor_update_queue(drain_all ? 0 : 6);
  process_switch_update_queue(drain_all ? 0 : 6);
  process_climate_update_queue(drain_all ? 0 : 4);
  process_cover_update_queue(drain_all ? 0 : 4);
  process_binary_sensor_update_queue(drain_all ? 0 : 4);
  process_editable_updates(drain_all ? 0 : 4);
  process_device_updates(drain_all ? 0 : 4);
  process_calendar_updates(drain_all ? 0 : 2);
  process_weather_hour();
  process_weather_update_queue(drain_all ? 0 : 4);
  process_media_update_queue(drain_all ? 0 : 2);
  // Power flow tiles marked by a node state, each redrawn once.
  process_power_flow_updates();
  process_icon_source_updates();
}
