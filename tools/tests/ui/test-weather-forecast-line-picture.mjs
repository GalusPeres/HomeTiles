// The Weather popup's forecast curve was LVGL's own polyline, worked out again
// in every draw band the chart crosses: with the S3's SRAM band of 33 rows it
// took 10.4 ms in four bands against 2.4 ms in one PSRAM band of 120 rows
// (b729 log, user 2026-12-09: the popup opened in 111-119 ms instead of
// 95-101). It is a kept A8 picture now (chart_line_picture.h), computed again
// only when the values, the range, the size or the line width change.
import assert from 'node:assert/strict';
import {readRepoFile} from '../../lib/admin-source.mjs';

const popup = readRepoFile('src/ui/popups/weather/weather_popup.cpp').replace(/\r\n?/g, '\n');
const header = readRepoFile('src/ui/shared/chart_line_picture.h').replace(/\r\n?/g, '\n');

assert.ok(popup.includes('#include "src/ui/shared/chart_line_picture.h"'), 'the popup includes the kept line');
const series = popup.indexOf('ctx->forecast_temp_series =\n      lv_chart_add_series(temp_chart,');
assert.ok(series >= 0, 'the forecast chart adds its series');
const attach = popup.indexOf('chart_line_picture::attach(temp_chart);', series);
assert.ok(attach > series && attach - series < 400, 'the forecast chart draws its line as a kept picture');

const draw = header.slice(header.indexOf('inline void draw('), header.indexOf('inline void release('));
assert.ok(draw.includes('lv_event_stop_processing(e);'), "lv_chart's own line pass is skipped");
assert.ok(/area_graph::data_key\(\s*chart, series,\s*\{static_cast<uint32_t>\(width\), static_cast<uint32_t>\(height\), static_cast<uint32_t>\(line_width\)\}\)/.test(draw),
  'the key covers values, range, size and line width');
const rebuild = draw.slice(draw.indexOf('if (!state->built || key != state->key) {'));
assert.ok(rebuild.indexOf('area_graph::line_mask(') > 0, 'the mask is computed inside the key check only');
assert.ok(draw.indexOf('area_graph::line_mask(') > draw.indexOf('if (!state->built || key != state->key) {'),
  'no line work outside the key check');
assert.ok(draw.includes('image.recolor = series->color;'), "the picture takes the series' color");
assert.ok(header.includes('LV_EVENT_DRAW_MAIN | LV_EVENT_PREPROCESS'), 'it draws ahead of lv_chart');
assert.ok(/lv_obj_add_event_cb\(chart, release, LV_EVENT_DELETE, state\)/.test(header), 'freed with the chart');
const release = header.slice(header.indexOf('inline void release('), header.indexOf('inline void attach('));
for (const text of ['lv_image_cache_drop(&state->line)', 'lv_free(state->mask)', 'lv_free(state->points)', 'lv_free(state)']) {
  assert.ok(release.includes(text), `release: ${text}`);
}
console.log('weather forecast line picture: ok');
