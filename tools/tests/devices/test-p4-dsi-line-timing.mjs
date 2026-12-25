// The DSI host and its bridge agree when a line's picture starts, on every P4
// panel. The chip divides the pixel clock from 240 MHz by a whole number; where
// it comes out slower than asked (52, 51.2 and 51 MHz become 48), ESP-IDF 6.1.1
// starts the host's line early, on chip revision 3.x one color instead of the
// picture (espressif/esp-idf#19188, fixed there on 2026-10-13). Found while
// looking at the JC1060P470C V3 (#201) on 2026-12-25.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {repoRoot} from '../../lib/admin-source.mjs';

const devices = path.join(repoRoot, 'src/devices');
const read = (file) => fs.readFileSync(file, 'utf8').replace(/\r\n/g, '\n');
const walk = (dir) => fs.readdirSync(dir, {withFileTypes: true}).flatMap((e) => e.isDirectory() ? walk(path.join(dir, e.name)) : [path.join(dir, e.name)]);
const slower = (hz) => 240 / Math.round(240 / (hz / 1e6)) < hz / 1e6 - 0.01;

// Every driver with a MIPI DSI panel, by the clock its board file asks for.
const checked = {};
for (const name of fs.readdirSync(devices)) {
  const dir = path.join(devices, name);
  if (name === 'common' || !fs.statSync(dir).isDirectory()) continue;
  const files = walk(dir).filter((f) => /\.(h|c|cpp)$/.test(f)), all = files.map(read).join('\n');
  if (!/esp_lcd_new_panel_dpi|dpi_clock_freq_mhz|kTab5DisplayConfig/.test(all)) continue;
  const board = files.filter((f) => /displays?_config\.h$|board\.h$/.test(f)).map(read).join('\n');
  const clocks = [...board.matchAll(/^\s+(?:\.prefer_speed = )?(\d{8}),/gm)].map((m) => Number(m[1]));
  assert.ok(clocks.length, `${name}: its pixel clock`);
  const calls = [...all.matchAll(/p4_dsi_line_timing::match\(/g)].length;
  assert.equal(calls, clocks.some(slower) ? 1 : 0, `${name}: ${clocks} Hz ${clocks.some(slower) ? 'needs the host line at the real clock' : 'needs no correction'}`);
  if (calls) {
    const driver = read(path.join(dir, `device_${name}.cpp`));
    const at = driver.indexOf('  p4_dsi_line_timing::match(dpi_cfg, bus_cfg.lane_bit_rate_mbps);\n');
    assert.ok(at > driver.search(/err = esp_lcd_new_panel_\w+\(g_panel_io, &panel_cfg, &g_panel\);/) && at < driver.indexOf('esp_lcd_panel_init(g_panel)'),
      `${name}: after the panel is created, before its picture starts`);
  }
  checked[name] = clocks;
}
assert.ok(Object.keys(checked).length >= 16, `All P4 panels: ${Object.keys(checked).length}`);
assert.deepEqual(Object.keys(checked).filter((n) => checked[n].some(slower)).sort(), ['elecrow_crowpanel_10_1', 'elecrow_crowpanel_10_1_v10',
  'guition_jc1060p470c', 'guition_jc1060p470c_v2', 'waveshare_touch_lcd_7b']);

// The values, against the fixed ESP-IDF (mipi_dsi_hal.c, 1445aefb82).
const boards = [[24, 136, 1024, 160, 52, 750], [24, 136, 1024, 160, 51.2, 750], [70, 160, 1024, 160, 51, 1000], [10, 160, 1024, 160, 52, 1000], [20, 50, 720, 50, 38, 480], [20, 20, 800, 40, 80, 1500]];
const out = compileAndRun({
  label: 'DSI line timing',
  harness: `#define P4_DSI_LINE_TIMING_HOST_TEST
#include <cstdio>
#include "src/devices/common/p4_dsi_line_timing.h"
int main() {
${boards.map(([s, b, w, f, mhz, lane]) => `  { const auto l = p4_dsi_line_timing::host_line(${s}, ${b}, ${w}, ${f}, ${mhz.toFixed(1)}f, ${lane}.0f); std::printf("%u %u %u %d\\n", static_cast<unsigned>(l.sync), static_cast<unsigned>(l.back), static_cast<unsigned>(l.total), p4_dsi_line_timing::slower_than_asked(${mhz.toFixed(1)}f)); }`).join('\n')}
}
`,
});
if (out !== null) {
  const got = out.trim().split('\n').map((line) => line.split(' ').map(Number));
  boards.forEach(([sync, back, width, front, mhz, lane], i) => {
    const real = 240 / Math.round(240 / mhz), total = sync + back + width + front, bridge = Math.round(real / mhz * total), bytes = lane / real / 8;
    assert.deepEqual(got[i], [Math.round(sync * bytes), Math.round(back * bytes), Math.round(bridge * bytes), Number(slower(mhz * 1e6))], `${mhz} MHz`);
    // The host's picture starts with the bridge's, and both lines take the same time.
    if (!got[i][3]) return;
    const us = lane / 8;
    assert.ok(Math.abs((got[i][0] + got[i][1]) / us - (sync + back) / real) < 0.01, `${mhz} MHz: the picture starts together`);
    assert.ok((sync + back) / real - (sync + back) / mhz > 0.2, `${mhz} MHz: without the correction it did not`);
    assert.ok(Math.abs(got[i][2] / us - bridge / real) < 0.006, `${mhz} MHz: lines of one length`);
  });
}
console.log(`DSI line timing: ${Object.keys(checked).length} P4 panels, 5 corrected`);
