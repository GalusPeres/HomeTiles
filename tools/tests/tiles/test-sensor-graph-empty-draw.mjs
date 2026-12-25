// A graph tile without its line (its day has not come yet) is remembered like
// a drawn one: it asks lv_chart for its points once per change of its values,
// not on every draw. Until b689 only a graph with a line was remembered, so
// an empty one walked all its 288 points (lv_chart looks up the chart's
// paddings for each) in every strip of every frame. User 2026-12-06, V2 b689
// log: the PV page's first frame after a start took 210 ms with five empty
// graphs, then 146, 131 and 104 ms as their days came one per visit, and
// 88 ms with all of them.
// Runs the tile's real draw callback (src/types/sensor/renderer.cpp) with
// LVGL 9.6, drawn in strips like on the panel, and counts the point lookups.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const tile = fs.readFileSync(path.join(root, 'src/types/sensor/renderer.cpp'), 'utf8').replaceAll('\r\n', '\n');

const from = tile.indexOf('struct SensorGraphArea {');
const to = tile.indexOf('static void sensor_graph_delete_cb(');
assert.ok(from > 0 && to > from, 'graph tile: the draw callback and its state are found');
const callback = tile.slice(from, to);
assert.ok(callback.includes('static void sensor_graph_area_cb(lv_event_t* e) {'), 'graph tile: the draw callback');
assert.ok(tile.includes('lv_chart_set_point_count(chart, 288);  // Same as popup') &&
  tile.includes('lv_chart_set_all_value(chart, series, LV_CHART_POINT_NONE);'),
  'graph tile: 288 points, empty until the history comes');

const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: Sensor graph empty draw needs native LVGL');
  process.exit(0);
}
const out = path.join(root, 'build/tests/sensor-graph-empty-draw');
fs.mkdirSync(out, {recursive: true});
const cpp = String.raw`
#include <lvgl.h>
#include <lvgl_private.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

// Every point position asked from lv_chart (the first one per picture, the
// others are computed: test-chart-points-lvgl.mjs).
static int g_lookups = 0;
static inline void counted_point_pos(lv_obj_t* chart, lv_chart_series_t* series, uint32_t id, lv_point_t* out) {
  ++g_lookups;
  lv_chart_get_point_pos_by_id(chart, series, id, out);
}
#define lv_chart_get_point_pos_by_id counted_point_pos
#include "src/ui/shared/area_graph.h"
#undef lv_chart_get_point_pos_by_id

// The tile's surroundings, as far as the callback asks for them.
namespace ui_theme {
struct SurfaceScope {
  ~SurfaceScope() {}
};
inline uint32_t text() { return 0xFFFFFF; }
}  // namespace ui_theme
namespace tile_surface {
inline ui_theme::SurfaceScope scope(lv_obj_t*) { return {}; }
}  // namespace tile_surface
namespace tile_layout {
inline int scale(int value) { return value; }
}  // namespace tile_layout
namespace tone_color {
inline lv_opa_t control_opa(int, bool) { return LV_OPA_COVER; }
}  // namespace tone_color
namespace ui_surface_style {
inline int icon_glow_percent() { return 100; }
}  // namespace ui_surface_style
namespace tile_icon_disc {
inline bool see_through(lv_obj_t*) { return false; }
}  // namespace tile_icon_disc

${callback}

#define CHECK(condition, ...) do { if (!(condition)) { std::printf(__VA_ARGS__); std::printf("\n"); return 1; } } while (0)

static const int kPoints = 288;
static const int kFrames = 3;

static void draw_frames(lv_display_t* display, lv_obj_t* screen) {
  for (int i = 0; i < kFrames; ++i) {
    lv_obj_invalidate(screen);
    lv_refr_now(display);
  }
}

// The pixels of the screen that differ from its background.
static int drawn_pixels(lv_obj_t* screen) {
  lv_draw_buf_t* shot = lv_snapshot_take(screen, LV_COLOR_FORMAT_XRGB8888);
  if (!shot) return -1;
  const uint32_t* first = reinterpret_cast<const uint32_t*>(shot->data);
  const uint32_t background = first[0] & 0xFFFFFF;
  int drawn = 0;
  for (uint32_t y = 0; y < shot->header.h; ++y) {
    const uint32_t* row = reinterpret_cast<const uint32_t*>(shot->data + y * shot->header.stride);
    for (uint32_t x = 0; x < shot->header.w; ++x) drawn += (row[x] & 0xFFFFFF) != background;
  }
  lv_draw_buf_destroy(shot);
  return drawn;
}

int main() {
  lv_init();
  // 20 rows per strip: the graph spans several strips of a frame.
  lv_display_t* display = lv_display_create(320, 220);
  static std::vector<uint32_t> buffer(320 * 20);
  lv_display_set_buffers(display, buffer.data(), nullptr, buffer.size() * 4, LV_DISPLAY_RENDER_MODE_PARTIAL);
  lv_display_set_flush_cb(display, [](lv_display_t* d, const lv_area_t*, uint8_t*) { lv_display_flush_ready(d); });
  lv_obj_t* screen = lv_screen_active();
  lv_obj_set_style_bg_color(screen, lv_color_hex(0x1A1A1A), 0);
  lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

  // The tile's frame and chart (renderer.cpp).
  lv_obj_t* frame = lv_obj_create(screen);
  lv_obj_remove_style_all(frame);
  lv_obj_set_pos(frame, 10, 40);
  lv_obj_set_size(frame, 300, 140);
  lv_obj_set_style_radius(frame, 12, 0);
  lv_obj_set_style_bg_color(frame, lv_color_hex(0x6E2A12), 0);
  lv_obj_t* chart = lv_chart_create(frame);
  lv_obj_set_size(chart, lv_pct(100), lv_pct(100));
  lv_obj_remove_flag(chart, LV_OBJ_FLAG_SCROLLABLE);
  lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
  lv_chart_set_point_count(chart, kPoints);
  lv_chart_set_div_line_count(chart, 0, 0);
  lv_obj_set_style_bg_opa(chart, LV_OPA_TRANSP, LV_PART_MAIN);
  lv_obj_set_style_border_width(chart, 0, LV_PART_MAIN);
  lv_obj_set_style_pad_hor(chart, 0, LV_PART_MAIN);
  lv_obj_set_style_pad_ver(chart, 8, LV_PART_MAIN);
  lv_chart_series_t* series = lv_chart_add_series(chart, lv_color_hex(0xFF7043), LV_CHART_AXIS_PRIMARY_Y);
  lv_obj_set_style_line_width(chart, 0, LV_PART_ITEMS);
  lv_obj_set_style_size(chart, 0, 0, LV_PART_INDICATOR);
  lv_chart_set_all_value(chart, series, LV_CHART_POINT_NONE);
  auto* area = new SensorGraphArea();
  area->chart = chart;
  g_graphs.push_back(area);
  lv_obj_add_event_cb(chart, sensor_graph_area_cb,
                      static_cast<lv_event_code_t>(LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS), area);

  // Counts the draws of the empty chart (a graph with its line ends the
  // event before this): several per frame, one per strip.
  static int draws = 0;
  lv_obj_add_event_cb(chart, [](lv_event_t*) { ++draws; },
                      static_cast<lv_event_code_t>(LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS), nullptr);

  // Empty: its points are asked for once, whatever the number of draws.
  draw_frames(display, screen);
  CHECK(draws > kFrames, "a frame draws the graph in several strips: %d draws in %d frames", draws, kFrames);
  CHECK(g_lookups == 1, "an empty graph asks once, not for every point or on every draw: %d lookups in %d frames",
        g_lookups, kFrames);
  CHECK(drawn_pixels(screen) == 0, "an empty graph draws nothing");
  CHECK(g_lookups == 1, "an empty graph drawn again (snapshot) asks for nothing: %d lookups", g_lookups);

  // Its day comes: asked once more, the pictures drawn.
  int32_t* values = lv_chart_get_series_y_array(chart, series);
  for (int i = 0; i < kPoints; ++i) values[i] = 20 + (i * 7) % 60;
  lv_chart_refresh(chart);
  draw_frames(display, screen);
  CHECK(g_lookups == 2, "a graph with its day asks for its points once more: %d lookups", g_lookups);
  const int with_day = drawn_pixels(screen);
  CHECK(with_day > 2000, "a graph with its day draws its area and line: %d pixels", with_day);
  CHECK(g_lookups == 2, "an unchanged graph asks for nothing: %d lookups", g_lookups);

  // The day is gone again (an answer without values): empty once more, and
  // remembered again.
  lv_chart_set_all_value(chart, series, LV_CHART_POINT_NONE);
  lv_chart_refresh(chart);
  draw_frames(display, screen);
  CHECK(g_lookups == 3, "a graph emptied again asks for its points once: %d lookups", g_lookups);
  CHECK(drawn_pixels(screen) == 0, "a graph emptied again draws nothing");
  CHECK(g_lookups == 3, "the emptied graph asks for nothing when drawn again: %d lookups", g_lookups);

  // And a new day after it is drawn.
  for (int i = 0; i < kPoints; ++i) values[i] = 10 + (i * 3) % 80;
  lv_chart_refresh(chart);
  draw_frames(display, screen);
  CHECK(g_lookups == 4 && drawn_pixels(screen) > 2000, "a new day after an empty graph is drawn (%d lookups)", g_lookups);

  // A page that is not shown gets its history: the resting panel computes the
  // pictures, the page's first frame does not (V2: 109 ms with five graphs, 54
  // ms every time after). What it shows is what the frame itself had computed.
  CHECK(!sensor_graph_prepare_hidden() && g_lookups == 4, "a shown graph follows with its frame");
  for (int round = 0; round < 3; ++round) {
    for (int i = 0; i < kPoints; ++i) values[i] = round == 1 ? LV_CHART_POINT_NONE : 15 + (i * (round + 5)) % 70;
    lv_obj_add_flag(frame, LV_OBJ_FLAG_HIDDEN);
    lv_chart_refresh(chart);
    draw_frames(display, screen);
    const int before = g_lookups;
    CHECK(sensor_graph_prepare_hidden() && g_lookups == before + 1, "the hidden graph is prepared once");
    CHECK(!sensor_graph_prepare_hidden() && g_lookups == before + 1, "then nothing is left to do");
    lv_obj_remove_flag(frame, LV_OBJ_FLAG_HIDDEN);
    lv_draw_buf_t* ahead = lv_snapshot_take(screen, LV_COLOR_FORMAT_XRGB8888);
    CHECK(g_lookups == before + 1, "its first frame computes nothing");
    area->built = false;
    lv_draw_buf_t* itself = lv_snapshot_take(screen, LV_COLOR_FORMAT_XRGB8888);
    CHECK(g_lookups == before + 2, "computed by the frame itself");
    CHECK(std::memcmp(ahead->data, itself->data, ahead->data_size) == 0, "both show the same");
    lv_draw_buf_destroy(ahead);
    lv_draw_buf_destroy(itself);
  }

  std::printf("ok %d\n", draws);
  return 0;
}
`;
const source = path.join(out, 'test.cpp');
fs.writeFileSync(source, cpp);
const binary = path.join(out, 'test' + (process.platform === 'win32' ? '.exe' : ''));
const built = spawnSync(host.cxx, [...host.flags, '-std=c++17', '-I', out, source, host.archive, '-o', binary], {encoding: 'utf8'});
assert.equal(built.status, 0, built.stdout + built.stderr);
const run = spawnSync(binary, [], {encoding: 'utf8'});
assert.equal(run.status, 0, run.stdout + run.stderr);
assert.ok(/^ok \d+/m.test(run.stdout), run.stdout);
console.log('sensor graph: an empty graph tile asks lv_chart for its points once per change, not in every strip of every frame');
