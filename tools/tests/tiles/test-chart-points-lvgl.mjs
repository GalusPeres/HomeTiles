// A graph asked LVGL for the position of each of its points, and LVGL looks up
// the chart's paddings, border and scroll position every time: 288 points cost
// more than the whole line (callgrind on the Linux build, 2026-12-23).
// area_graph::chart_points now asks once and computes the rest. Real LVGL: the
// same position for every point, over sizes, paddings, borders, ranges, gaps
// and values outside the range.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {fileURLToPath} from 'node:url';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: the chart point comparison needs LVGL and a host compiler');
  process.exit(0);
}
const cpp = String.raw`
#include <lvgl.h>
#include <lvgl_private.h>
#include <cstdio>
#include <vector>
#include "src/ui/shared/area_graph.h"
int main() {
  lv_init();
  lv_display_create(1280, 800);
  uint32_t seed = 7;
  const auto next = [&](int32_t from, int32_t to) {
    seed = seed * 1103515245u + 12345u;
    return from + static_cast<int32_t>((seed >> 8) % static_cast<uint32_t>(to - from + 1));
  };
  int charts = 0, points = 0, wrong = 0, gaps = 0;
  for (int round = 0; round < 400; ++round) {
    lv_obj_t* chart = lv_chart_create(lv_screen_active());
    lv_obj_remove_style_all(chart);
    lv_obj_set_size(chart, next(20, 900), next(20, 420));
    lv_obj_set_style_pad_left(chart, next(0, 20), 0);
    lv_obj_set_style_pad_right(chart, next(0, 20), 0);
    lv_obj_set_style_pad_top(chart, next(0, 30), 0);
    lv_obj_set_style_pad_bottom(chart, next(0, 9), 0);
    lv_obj_set_style_border_width(chart, next(0, 3), 0);
    lv_chart_set_type(chart, round % 10 == 9 ? LV_CHART_TYPE_BAR : LV_CHART_TYPE_LINE);
    const int32_t count = next(2, 288);
    lv_chart_set_point_count(chart, count);
    const int32_t low = next(-5000, 5000), high = low + (round % 17 == 0 ? 0 : next(1, 20000));
    lv_chart_set_axis_range(chart, LV_CHART_AXIS_PRIMARY_Y, low, high);
    lv_chart_series_t* series = lv_chart_add_series(chart, lv_color_white(), LV_CHART_AXIS_PRIMARY_Y);
    int32_t* values = lv_chart_get_series_y_array(chart, series);
    for (int32_t i = 0; i < count; ++i) values[i] = next(0, 9) == 0 ? LV_CHART_POINT_NONE : next(low - 300, high + 300);
    lv_obj_update_layout(chart);
    std::vector<area_graph::Point> out(count);
    const int32_t got = area_graph::chart_points(chart, series, out.data(), count);
    ++charts;
    for (int32_t i = 0; got && i < count; ++i) {
      lv_point_t p;
      lv_chart_get_point_pos_by_id(chart, series, i, &p);
      const bool gap = values[i] == LV_CHART_POINT_NONE;
      gaps += gap;
      ++points;
      if (out[i].x != p.x || out[i].y != (gap ? area_graph::kGap : p.y)) ++wrong;
    }
    lv_obj_delete(chart);
  }
  printf("{\"charts\":%d,\"points\":%d,\"gaps\":%d,\"wrong\":%d}\n", charts, points, gaps, wrong);
}
`;
const out = path.join(root, 'build/tests/chart-points');
fs.mkdirSync(out, {recursive: true});
const source = path.join(out, 'test.cpp');
fs.writeFileSync(source, cpp);
const binary = path.join(out, process.platform === 'win32' ? 'test.exe' : 'test');
let result = spawnSync(host.cxx, [...host.flags, '-std=c++17', '-O1', '-w', source, host.archive, '-o', binary], {encoding: 'utf8'});
assert.equal(result.status, 0, result.stdout + result.stderr);
result = spawnSync(binary, [], {encoding: 'utf8', timeout: 30000});
assert.equal(result.status, 0, result.stdout + result.stderr);
const run = JSON.parse(result.stdout.trim().split('\n').at(-1));
assert.ok(run.points > 20000 && run.gaps > 1000, JSON.stringify(run));
assert.equal(run.wrong, 0, `every point where LVGL puts it ${JSON.stringify(run)}`);
console.log(`PASS: graph points equal LVGL's positions ${JSON.stringify(run)}`);
