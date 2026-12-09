#pragma once

#include <lvgl.h>

#include <cstdint>

#include "src/ui/shared/area_graph.h"

// The line of an lv_chart with one line series as a kept picture: an A8 mask
// computed once from the points (area_graph::line_mask) and drawn recolored in
// the series' color, computed again only when the values, the range, the size
// or the line width change (area_graph::data_key). LVGL's own polyline is
// worked out again in every draw band the chart crosses (S3 b729 log: the
// Weather popup's forecast curve, 454x95, took 10.4 ms in four bands of 33
// rows and 2.4 ms in one band of 120 rows; V2 b721: 8 ms).
// The chart draws nothing else: no background, border, division lines or
// point marks.
namespace chart_line_picture {

struct State {
  uint8_t* mask = nullptr;
  size_t capacity = 0;
  area_graph::Point* points = nullptr;
  int32_t points_capacity = 0;
  lv_image_dsc_t line = {};
  int32_t line_top = 0;
  int32_t line_rows = 0;
  uint32_t key = 0;
  bool built = false;
};

inline void draw(lv_event_t* e) {
  lv_obj_t* chart = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  lv_layer_t* layer = lv_event_get_layer(e);
  lv_chart_series_t* series = chart ? lv_chart_get_series_next(chart, nullptr) : nullptr;
  auto* state = static_cast<State*>(lv_event_get_user_data(e));
  if (!layer || !series || !state) return;
  // The picture is the whole chart: lv_chart's own pass is skipped.
  lv_event_stop_processing(e);
  lv_area_t coords;
  lv_obj_get_coords(chart, &coords);
  const int32_t width = lv_area_get_width(&coords), height = lv_area_get_height(&coords);
  const int32_t count = static_cast<int32_t>(lv_chart_get_point_count(chart));
  const int32_t line_width = lv_obj_get_style_line_width(chart, LV_PART_ITEMS);
  if (width < 2 || height < 2 || count < 2 || line_width < 1) return;
  const uint32_t key = area_graph::data_key(
      chart, series,
      {static_cast<uint32_t>(width), static_cast<uint32_t>(height), static_cast<uint32_t>(line_width)});
  if (!state->built || key != state->key) {
    state->line_rows = 0;
    if (count > state->points_capacity) {
      lv_free(state->points);
      state->points =
          static_cast<area_graph::Point*>(lv_malloc(static_cast<size_t>(count) * sizeof(area_graph::Point)));
      state->points_capacity = state->points ? count : 0;
      if (!state->points) return;
    }
    const int32_t points = area_graph::chart_points(chart, series, state->points, count);
    state->key = key;
    // A chart without a line yet is remembered too: nothing is drawn until
    // its values change.
    state->built = true;
    if (!points) return;
    const size_t bytes = static_cast<size_t>(width) * static_cast<size_t>(height);
    if (state->mask) lv_image_cache_drop(&state->line);
    if (bytes > state->capacity) {
      lv_free(state->mask);
      state->mask = static_cast<uint8_t*>(lv_malloc(bytes));
      state->capacity = state->mask ? bytes : 0;
      if (!state->mask) {
        state->built = false;
        return;
      }
    }
    area_graph::line_mask(state->mask, static_cast<uint32_t>(width), width, height, state->points, points,
                          static_cast<float>(line_width));
    const area_graph::Rows rows = area_graph::rows_used(state->points, points, height, static_cast<float>(line_width));
    state->line_top = rows.line_top;
    state->line_rows = rows.line_rows;
    state->line.header.magic = LV_IMAGE_HEADER_MAGIC;
    state->line.header.cf = LV_COLOR_FORMAT_A8;
    state->line.header.w = width;
    state->line.header.h = rows.line_rows > 0 ? rows.line_rows : 0;
    state->line.header.stride = width;
    state->line.data = state->mask + rows.line_top * width;
    state->line.data_size = static_cast<size_t>(width) * static_cast<size_t>(state->line.header.h);
  }
  if (state->line_rows <= 0) return;
  lv_draw_image_dsc_t image;
  lv_draw_image_dsc_init(&image);
  image.base.layer = layer;
  image.src = &state->line;
  image.recolor = series->color;
  image.recolor_opa = LV_OPA_COVER;
  image.opa = lv_obj_get_style_line_opa(chart, LV_PART_ITEMS);
  const lv_area_t at = {coords.x1, coords.y1 + state->line_top, coords.x2,
                        coords.y1 + state->line_top + state->line_rows - 1};
  lv_draw_image(layer, &image, &at);
}

inline void release(lv_event_t* e) {
  auto* state = static_cast<State*>(lv_event_get_user_data(e));
  if (!state) return;
  if (state->mask) lv_image_cache_drop(&state->line);
  lv_free(state->mask);
  lv_free(state->points);
  lv_free(state);
}

// The chart draws its line as a kept picture from now on; freed with the chart.
inline void attach(lv_obj_t* chart) {
  if (!chart) return;
  auto* state = static_cast<State*>(lv_malloc_zeroed(sizeof(State)));
  if (!state) return;
  lv_obj_add_event_cb(chart, draw, static_cast<lv_event_code_t>(LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS), state);
  lv_obj_add_event_cb(chart, release, LV_EVENT_DELETE, state);
}

}  // namespace chart_line_picture
