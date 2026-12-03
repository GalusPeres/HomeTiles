// Waveshare LCD-4B / ESP32-P4-86-Panel-ETH-2RO: newer units carry a JD9365DA
// ("8904ANT") panel instead of the ST7703; the ST7703 table alone leaves them
// black while touch and backlight work (#172, #173). The board probes the
// panel ID before Arduino_GFX creates its DSI bus and picks the matching
// timings and init table; an unreadable ID keeps the ST7703 path.
import assert from 'node:assert/strict';
import fs from 'node:fs';

function read(path) {
  return fs.readFileSync(path, 'utf8').replace(/\r\n/g, '\n');
}

function requireMarker(source, marker, label) {
  assert.ok(source.includes(marker), `${label} is missing: ${marker}`);
}

const base = 'src/devices/waveshare_4b';
const driver = read(`${base}/device_waveshare_4b.cpp`);
const config = read(`${base}/vendor/displays_config.h`);
const table = read(`${base}/vendor/jd9365_720_720_init.h`);
const probe = read(`${base}/panel_probe.cpp`);

// Probe: DCS 0x04 for the ST7703 ID, JD9365 page 1 ID 0x8D/0x8E, bounded wait.
requireMarker(probe, 'bounded_dcs_read(0x04, result.dcs_id', 'DCS ID read');
requireMarker(probe, 'result.dcs_id[0] == 0x38 && result.dcs_id[1] == 0x21', 'ST7703 ID');
requireMarker(probe, '{0xE0, 0x00}, {0xE1, 0x93}, {0xE2, 0x65}, {0xE3, 0xF8}, {0xE0, 0x01}',
              'JD9365 page unlock');
requireMarker(probe, 'result.jd_id[0] == 0x93 && result.jd_id[1] == 0x65', 'JD9365 ID');
requireMarker(probe, 'constexpr int64_t kProbeTimeoutUs = 100000;', 'probe deadline');
requireMarker(probe, 'esp_lcd_del_dsi_bus(bus);', 'probe bus released before Arduino_GFX');
// Without the DBI IO the host stays in HS mode and the DCS read times out
// (hardware-tested on an 86-Panel-ETH-2RO).
const dbiAt = probe.indexOf('esp_lcd_new_panel_io_dbi(bus, &dbi_cfg, &io)');
assert.ok(dbiAt >= 0 && probe.indexOf('identify(result);') > dbiAt,
          'probe creates the DBI IO (LP command mode) before reading the ID');
requireMarker(probe, 'esp_lcd_panel_io_del(io);', 'probe DBI IO released');
assert.ok(probe.includes('#if defined(DEVICE_WAVESHARE_4B)'), 'probe is guarded by the 4B profile');

// Selection: probe after power and reset, before the DSI panel is created.
const init = driver.slice(driver.indexOf('bool init_display() {'));
const probeAt = init.indexOf('select_panel_config();');
const resetAt = init.indexOf('pulse_panel_reset();');
const panelAt = init.indexOf('new DeviceWaveshare4B::DsiDisplay(');
assert.ok(resetAt >= 0 && probeAt > resetAt && panelAt > probeAt,
          'panel probe runs after the reset pulse and before the DSI panel');
requireMarker(driver, 'g_panel_cfg = &SCREEN_JD9365;', 'JD9365 selection');
requireMarker(driver, 'g_panel_cfg = &SCREEN_DEFAULT;', 'ST7703 fallback');
requireMarker(init, 'g_panel_cfg->hsync_pulse_width,', 'timings from the selected panel');
requireMarker(init, 'g_panel_cfg->init_cmds,', 'init table from the selected panel');

// ST7703 path unchanged.
requireMarker(config, '.hsync_pulse_width = 20,\n    .hsync_back_porch = 50,', 'ST7703 timing');
requireMarker(config, '.prefer_speed = 38000000,', 'ST7703 pixel clock');
requireMarker(config, '{0xB9, (uint8_t[]){0xF1, 0x12, 0x83}, 3, 0},', 'ST7703 table');

// JD9365 timings from Waveshare's set_jd9365_720_square_timing. 34 MHz selects
// divider 7 of the 240 MHz source like the BSP's 240/7 MHz.
const jd = config.slice(config.indexOf('const DisplayConfig SCREEN_JD9365'));
for (const marker of [
  '.hsync_pulse_width = 24,', '.hsync_back_porch = 30,', '.hsync_front_porch = 30,',
  '.vsync_pulse_width = 2,', '.vsync_back_porch = 16,', '.vsync_front_porch = 12,',
  '.prefer_speed = 34000000,', '.lane_bit_rate = 480,', '.lcd_rst = 27,',
  '.init_cmds = waveshare_4b_jd9365_init_cmds,',
]) {
  requireMarker(jd, marker, 'JD9365 config');
}
assert.equal(Math.round(240 / 34), 7, 'IDF divider for 34 MHz');
assert.equal(Math.round(240 / 36), 7, 'IDF divider for 36 MHz');
const htotal = 24 + 30 + 720 + 30;
const compensation = (mhz) => Math.round((240 / 7) / mhz * htotal) - htotal;
assert.ok(30 + compensation(34) > 0, '34 MHz keeps a valid bridge front porch');
assert.ok(30 + compensation(36) < 0, '36 MHz would break the bridge front porch');

// Table: driver preamble + Waveshare's 210 commands, 2 lanes, sleep out, on.
const commands = table.match(/^\s*\{0x[0-9A-F]{2}, \(uint8_t\[\]\)\{/gm) || [];
assert.equal(commands.length, 214, 'JD9365 command count (4 preamble + 210 Waveshare)');
requireMarker(table, '{0x3A, (uint8_t[]){0x55}, 1, 0},', 'COLMOD RGB565');
requireMarker(table, '{0x80, (uint8_t[]){0x01}, 1, 0}, // 0x03: 4-lane, 0x01: 2-lane', '2-lane DSI');
requireMarker(table, '{0x11, (uint8_t[]){0x00}, 1, 120},\n    {0x29, (uint8_t[]){0x00}, 1, 20},\n};',
              'sleep out and display on');

console.log('waveshare 4b panel probe ok');
