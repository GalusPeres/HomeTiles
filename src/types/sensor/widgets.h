#pragma once

#include <stdint.h>
#include <lvgl.h>

struct SensorTileWidgets {
  lv_obj_t* value_label = nullptr;
  // Icon for per-tile color rules; recolored only on state updates.
  lv_obj_t* icon_label = nullptr;
  lv_obj_t* unit_label = nullptr;
  lv_obj_t* gauge = nullptr;
  // The gauge's bounds with their decimals (gauge_range.h).
  float gauge_min = 0;
  float gauge_max = 100;
  lv_obj_t* chart = nullptr;
  lv_chart_series_t* series = nullptr;
  // A look below the header (sensor_look_view, display modes 3 and up).
  lv_obj_t* look = nullptr;
  // Number/Select/Date-Time: what the value label shows (refresh_editable_tile),
  // 0 before the first refresh.
  uint32_t editable_hash = 0;
  // The state the tile shows (its hash in the entity cache) and what else its
  // text was made with, 0: nothing known (tile_renderer_shows_payload()).
  uint32_t shown_hash = 0;
  uint32_t shown_with = 0;
};
