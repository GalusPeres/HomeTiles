// The Weather tile's forecast (user 2026-12-29, #210): its four lines stand
// equally far from each other (12, 28 and 14 px before), from 1.5 rows on with
// the current weather in the head, and it shows the next days or the next
// hours. The drawing itself: tools/tests/web/test-weather-preview-device.mjs.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile, extractFunction} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n/g, '\n');
const strip = text => text.replace(/^#include.*$/gm, '').replace('#pragma once', '');

// --- The rows: panel (forecast_rows.h) and Web Admin (weatherForecastRows).
const fonts = {
  large: {day_ink: 5, day_h: 14, icon_ink: 16, icon_h: 38, value_ink: 6, value_h: 17, head_bottom: 66, min_gap: 8},
  small: {day_ink: 3, day_h: 10, icon_ink: 10, icon_h: 25, value_ink: 4, value_h: 12, head_bottom: 44, min_gap: 5},
};
const init = m => `{${Object.values(m).join(',')}}`;
const hours = [];
for (let i = -3; i < 30; i++) {
  const at = new Date(Date.UTC(2026, 11, 29, 16 + i));
  hours.push({d: at.toISOString().slice(0, 10), h: at.getUTCHours(), c: i % 2 ? 'rainy' : 'cloudy', t: 5 - i / 10, p: 0.2, pp: 40 + i});
}
const lists = {
  bridge: JSON.stringify({state: 'fog', forecast_hourly: hours}),
  spaced: JSON.stringify({forecast_hourly: hours}, null, 1).replace(/\n\s*/g, ' '),
  amounts: JSON.stringify({units: {temperature: '°C', precipitation: 'in'}, forecast_hourly: hours.map(({pp, ...rest}) => rest)}),
  icons: JSON.stringify({forecast_hourly: [{d: '2026-12-30', h: 1, i: 'mdi:weather-sunny'}, {d: 'x', h: 2}, {h: 3}, {d: '2026-12-30', h: 4}]}),
  // Services with a value every three or every six hours.
  third: JSON.stringify({forecast_hourly: hours.filter(entry => entry.h % 3 === 0)}),
  sixth: JSON.stringify({forecast_hourly: hours.filter(entry => entry.h % 6 === 0)}),
  none: JSON.stringify({state: 'fog', forecast: [{temperature: 1}]}),
};
const output = compileAndRun({label: 'Weather forecast rows and hours', harness: `
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <ctime>
#include <cmath>
class String : public std::string { public: using std::string::string; using std::string::operator=; String() = default; String(const std::string& s) : std::string(s) {} };
${read('src/core/json_scan.h').replace('#pragma once', '')}
${strip(read('src/types/weather/forecast_rows.h'))}
${strip(read('src/types/weather/hourly.h'))}
${(() => { const s = read('src/types/weather/hourly.cpp'); return 'namespace weather_hours {\n' + s.slice(s.indexOf('uint8_t next('), s.indexOf('String preview_member(')) + '}'; })()}
int main() {
  for (auto m : {weather_rows::Metrics${init(fonts.large)}, weather_rows::Metrics${init(fonts.small)}}) {
    for (int h = 100; h <= 340; h += 7) {
      const auto a = weather_rows::below_head(m, h);
      const auto b = weather_rows::between(m, 100, 100 + weather_rows::content(m) + h - 60);
      for (const auto& r : {a, b}) std::printf("ROWS %d %d %d %d %d %d\\n", r.shown, r.state_in_head, r.day, r.icon, r.high, r.low);
    }
  }
  std::string line;
  while (std::getline(std::cin, line)) {
    for (auto now : {std::pair<const char*, int>{"2026-12-29", 16}, {"2026-12-29", 23}, {"", 0}}) {
      weather_hours::Hour out[8];
      const int n = weather_hours::next(line.c_str(), (int)line.size(), now.first, now.second, out, 8);
      std::printf("LIST %d %d", n, weather_hours::amounts_only(out, n));
      for (int i = 0; i < n; ++i) std::printf(" %s/%d/%s%s/%.1f/%.0f", out[i].date, out[i].hour, out[i].condition.c_str(), out[i].icon.c_str(), out[i].temp, out[i].probability);
      std::printf("\\n");
    }
  }
}`, input: Object.values(lists).join('\n') + '\n'});
if (output !== null) {
  const lines = output.trim().split(/\r?\n/);
  const rows = lines.filter(line => line.startsWith('ROWS ')).map(line => line.slice(5).split(' ').map(Number));
  const weatherForecastRows = new Function(extractFunction('weatherForecastRows', read('src/types/weather/admin.js')) + '; return weatherForecastRows;')();
  let at = 0, shown = 0;
  for (const m of Object.values(fonts)) {
    const js = {dayInk: m.day_ink, dayH: m.day_h, iconInk: m.icon_ink, iconH: m.icon_h, valueInk: m.value_ink, valueH: m.value_h,
      headBottom: m.head_bottom, minGap: m.min_gap};
    const content = m.day_h + m.icon_h + 2 * m.value_h;
    for (let h = 100; h <= 340; h += 7) {
      const gaps = ([, , day, icon, high, low]) => [icon + m.icon_ink - (day + m.day_ink + m.day_h),
        high + m.value_ink - (icon + m.icon_ink + m.icon_h), low + m.value_ink - (high + m.value_ink + m.value_h)];
      const [below, between] = [rows[at++], rows[at++]];
      const even = list => Math.max(...list) - Math.min(...list) <= 1;
      assert.ok(even(gaps(between)), `the same distance between all four lines: ${gaps(between)}`);
      const mirror = weatherForecastRows({rows: js, forecastMinH: 9999}, h, 0);
      assert.equal(!!below[0], mirror.shown, `height ${h}`);
      if (!below[0]) { assert.ok(h - m.head_bottom - content < 5 * m.min_gap); continue; }
      ++shown;
      assert.equal(below[1], 1, 'the current weather stands in the head');
      const all = [below[2] + m.day_ink - m.head_bottom, ...gaps(below), h - (below[5] + m.value_ink + m.value_h)];
      assert.ok(even(all), `also to the head and to the bottom edge: ${all}`);
      assert.deepEqual([mirror.day, mirror.icon, mirror.high, mirror.low], below.slice(2), `Web Admin at ${h}`);
    }
  }
  assert.ok(shown > 20);

  // --- The hours: from the next full one, over midnight, at most what fits.
  const got = lines.filter(line => line.startsWith('LIST ')).map(line => line.slice(5).split(' '));
  const [bridge, late, unknown] = got;
  assert.deepEqual([bridge[0], bridge[1]], ['8', '0']);
  assert.equal(bridge[2], '2026-12-29/17/rainy/4.9/41', 'at 16 o\'clock the next hour is 17:00');
  assert.equal(late[2].split('/').slice(0, 2).join(' '), '2026-12-30 0', 'after 23:00 comes midnight');
  assert.equal(unknown[2].split('/').slice(0, 2).join(' '), '2026-12-29 13', 'without a clock the list as it is');
  assert.deepEqual(got.slice(3, 6), got.slice(0, 3), 'blanks after colons and commas change nothing');
  assert.equal(got[6][1], '1', 'a service without a probability: the amounts');
  assert.deepEqual(got[9].slice(2), ['2026-12-30/1/mdi:weather-sunny/0.0/0', '2026-12-30/4//0.0/0'], 'entries without a day or an hour are left out');
  const times = list => list.slice(2, 6).map(entry => Number(entry.split('/')[1]));
  assert.deepEqual(times(got[12]), [18, 21, 0, 3], 'a value every three hours, with its own time');
  assert.deepEqual(times(got[15]), [18, 0, 6, 12], 'a value every six hours');
  assert.deepEqual(got.slice(18).map(list => list[0]), ['0', '0', '0'], 'no hourly forecast');
}

// --- The choice from the editor to the tile and back.
const config = read('src/tiles/config/tile_config.h');
assert.match(config, /weatherForecastHours\(const Tile& tile\) \{\s*return tile\.type == TILE_WEATHER && tile\.sensor_decimals == 1;/);
const handler = read('src/types/weather/web_handler.cpp');
assert.match(handler, /server\.hasArg\("weather_forecast"\)[\s\S]*?tile\.sensor_decimals = server\.arg\("weather_forecast"\) == "hours" \? 1 : 0xFF;[\s\S]*?else if \(tile\.sensor_decimals != 1\)/);
const admin = read('src/types/weather/admin.js');
const fields = {t_weather_forecast: {value: 'days'}, t_weather_entity: {value: ''}, t_weather_popup_open_mode: {value: '1'}, t_weather_colored_icons: {checked: true}};
const api = new Function('document', 'loadIconColorFields', 'saveIconColorFields', 'resetIconColorFields', 'maybeFillTitleFromEntity', `
  const WEATHER_SENSOR_FIELDS = ['weather_temperature_sensor', 'weather_humidity_sensor'];
  ${['maybeFillTitleFromWeather', 'loadWeatherFields', 'saveWeatherFields', 'resetWeatherFields'].map(name => extractFunction(name, admin)).join('\n')}
  return {loadWeatherFields, saveWeatherFields, resetWeatherFields};`)({getElementById: id => fields[id] || null}, () => {}, () => {}, () => {}, () => {});
const said = () => { const form = new Map(); api.saveWeatherFields('t', {append: (k, v) => form.set(k, v)}); return form.get('weather_forecast'); };
for (const [data, expected] of [[{sensor_decimals: 1}, 'hours'], [{sensor_decimals: 255}, 'days'], [{sensor_decimals: 0}, 'days'],
  [{sensor_decimals: 255, weather_forecast: 'hours'}, 'hours'], [{}, 'days']]) {
  api.loadWeatherFields('t', data); assert.equal(said(), expected, JSON.stringify(data));
}
api.loadWeatherFields('t', {sensor_decimals: 1}); api.resetWeatherFields('t'); assert.equal(said(), 'days');
assert.match(read('src/web/admin/tiles/snapshots.js'), /tile\.sensor_decimals = snapshot\.weather_forecast === 'hours' \? 1 : 255;/);
assert.match(read('src/web/admin/tiles/import-export.js'), /fd\.append\('weather_forecast', Number\(tile\.sensor_decimals\) === 1 \? 'hours' : 'days'\);/);
assert.match(read('src/web/admin/tiles/editor.js'), /bindLive\(weatherForecastSelect, 'change', 'weatherForecast', \(\) => \{ updateTilePreview\(tab\); updateDraft\(tab\); scheduleAutoSave\(tab\); \}\);/);

// --- A new hour fills the shown tiles again from what they have.
assert.match(read('src/tiles/runtime/tile_update_service.h'), /process_weather_hour\(\);\n\s*process_weather_update_queue\(/);
assert.match(read('src/ui/tabs/tiles/tab_tiles_unified.cpp'), /void process_weather_hour\(\) \{[\s\S]*?isInSleep\(\)[\s\S]*?hour == shown_hour\) return;[\s\S]*?enqueue_cached_tile_state\(/);
assert.match(read('src/tiles/runtime/tile_renderer.cpp'), /\(moment\.hours \? 0x85EBCA6BU \* static_cast<uint32_t>\(moment\.this_hour \+ 1\) : 0U\)/);
console.log('Weather forecast: four lines at one distance on every height, the next hours read and kept.');
