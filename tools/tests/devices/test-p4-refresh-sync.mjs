// A small area written into the framebuffer while the panel reads those rows
// shows for one frame as two pictures side by side (V2 videos 2026-12-09: a
// strip ahead of a quickly dragged brightness bar). The write-back waits
// until the read-out is clear of the area's rows (p4_dsi_refresh_sync.h).
import assert from 'node:assert/strict';
import { readFileSync, readdirSync } from 'node:fs';

const read = (path) => readFileSync(new URL(`../../../${path}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const header = read('src/devices/common/p4_dsi_refresh_sync.h');
const device = read('src/devices/guition_jc8012p4a1_v2/device_guition_jc8012p4a1_v2.cpp');

const body = header.match(/inline uint32_t wait_before_copy_us\([^)]*\) \{([\s\S]*?)\n\}/);
assert.ok(body, 'wait_before_copy_us');
// Integer division as in C.
const source = body[1].replace(/const uint32_t/g, 'const').replace(/(\w+ \* \w+) \/ (\w+)/g, 'Math.floor($1 / $2)');
const wait = new Function('phase_us', 'period_us', 'panel_rows', 'first_row', 'last_row', 'copy_us', source);

const period = 16667;
const rows = 1280;
const at = (row) => Math.ceil(row * period / rows);
// The brightness bar: landscape x 560..719 is framebuffer rows 560..719, its
// write-back takes about 3.5 ms.
const bar = [560, 719, 3520];
// Read-out past the bar: at once.
assert.equal(wait(at(800), period, rows, ...bar), 0);
// Read-out far ahead of the bar (row 100 reaches row 560 in 6 ms): at once.
assert.equal(wait(at(100), period, rows, ...bar), 0);
// Read-out about to enter the bar (row 500, 0.8 ms away): wait until it has
// passed row 719, about 2.9 ms plus the margin.
const before = wait(at(500), period, rows, ...bar);
assert.ok(before > 2800 && before < 3400, `waits for the read-out to pass, got ${before}`);
// Read-out inside the bar: wait for the rest of it.
const inside = wait(at(640), period, rows, ...bar);
assert.ok(inside > 1000 && inside < 1500, `waits for the rest, got ${inside}`);
// The phase may run past one frame (a missed callback): it wraps.
assert.equal(wait(at(800) + period, period, rows, ...bar), 0);
// No frame time known yet: no wait.
assert.equal(wait(1000, 0, rows, ...bar), 0);

// Every P4 board waits for the read-out (user 2026-12-10: the V2's trial of
// b751-b753 belongs on every device, not behind a test-build switch). The
// shared code measures the frame in the refresh interrupt and waits before
// the copy: copied pixels lie in the cache, and lines the cache gives up early
// showed as vertical strokes when the wait came after the copy (b751).
const readout = read('src/devices/common/p4_dsi_readout.h');
assert.match(readout, /inline void IRAM_ATTR noteRefresh\(\) \{\s*const uint32_t now_us = static_cast<uint32_t>\(esp_timer_get_time\(\)\);/);
assert.match(readout, /static_cast<uint32_t>\(rows\) \* g_copy_us_per_row\);/, 'the wait uses the measured copy time');
assert.match(readout, /if \(wait_us > 0 && wait_us <= kLongestWaitUs\) delayMicroseconds\(wait_us\);/, 'a wait over 8 ms is skipped');
assert.match(readout, /return width < \(panel_width < kNarrowWidth \? panel_width : kNarrowWidth\);/, 'full-width bands go at once');
assert.match(readout, /#if defined\(HOMETILES_ISSUE38_BETA\) \|\| defined\(HOMETILES_TEST_BETA\)\n\s*\/\/ Measurement, test builds only/, 'only the log line is test-only');
// A frame that redraws a quarter of the screen or more is put together over
// several panel frames anyway: its narrow pieces (an opening popup's corners
// and shadow strips, the released tile) do not wait (V2 b842: 8-17 ms of
// every popup opening). LVGL's frame start tells the size.
const noteFrame = readout.match(/inline void noteFrame\(uint32_t dirty_pixels, uint32_t screen_pixels\) \{\s*g_large_frame = ([^;]+);/);
assert.ok(noteFrame, 'noteFrame');
const isLarge = new Function('dirty_pixels', 'screen_pixels', `return ${noteFrame[1].replace('screen_pixels / 4', 'Math.floor(screen_pixels / 4)')};`);
const screen = 1280 * 800;
assert.equal(isLarge(830 * 800 + 194 * 152, screen), true, 'an opening popup');
assert.equal(isLarge(160 * 400, screen), false, 'a dragged brightness bar is not large: it waits while it is dragged');
// More than two bands without a dragged control (a tile lights up): every
// band of it lies on the same rows on a turned panel and waited again.
const twoBands = readout.match(/constexpr uint32_t kTwoBands = ([^;]+);/);
assert.equal(new Function('return ' + twoBands[1])(), 40960);
assert.match(readout, /g_many_bands = dirty_pixels > kTwoBands;/);
assert.ok(404 * 320 > 40960 && 299 * 152 > 40960, 'a pressed tile goes at once');
assert.ok(426 * 48 + 90 * 45 < 40960, 'a bar with its number waits in any case');
assert.match(readout, /inline void beforeWrite\(int32_t first_row, int32_t rows\) \{\s*if \(g_large_frame \|\| \(g_many_bands && !frame_pace::g_active\)\) return;/, 'a large frame does not wait, many bands only while a control is dragged');
const areaJoin = read('src/ui/shared/area_join.cpp');
assert.match(areaJoin, /if \(!display->inv_area_joined\[i\]\) pixels \+= lv_area_get_size\(&display->inv_areas\[i\]\);/);
assert.match(areaJoin, /#if defined\(AREA_JOIN_NOTES_FRAME\)\s*lv_display_add_event_cb\(display, note_frame_size, LV_EVENT_REFR_START, nullptr\);\s*#endif/);
// The upright layout's writes go through the shared presenter, which waits
// by default with the panel's rows.
const presenter = read('src/devices/common/p4_dsi_camera_presenter.cpp');
const presenterHeader = read('src/devices/common/p4_dsi_camera_presenter.h');
assert.match(presenter, /if \(before_write_ && !hidden_ui_\) before_write_\(dst_y, h\);\s*const uint32_t copy_start_us = micros\(\);\s*p4_dsi_cpu_rotate::copy_into\(/);
assert.match(presenter, /if \(after_write_\) after_write_\(h, micros\(\) - copy_start_us\);/);
assert.match(presenterHeader, /BeforeWrite before_write_ = p4_dsi_readout::beforeWrite;\s*AfterWrite after_write_ = p4_dsi_readout::afterWrite;/);
assert.match(presenter, /if \(ready_\) p4_dsi_readout::setPanelRows\(static_cast<uint32_t>\(config_\.panel_height\)\);/);

// Every presenter board: the refresh noted in its interrupt, the narrow
// direct write and the CPU's small area wait before the copy.
const deviceSelect = read('src/devices/device_select.h');
const groupEnd = deviceSelect.indexOf('#define DEVICE_P4_IDF_DSI\n');
const boards = [...deviceSelect.slice(deviceSelect.lastIndexOf('#if ', groupEnd), groupEnd).matchAll(/defined\((DEVICE_\w+)\)/g)].map((m) => m[1]);
assert.ok(boards.length >= 13, 'every presenter board');
const catalog = JSON.parse(read('tools/device-profiles.json')).profiles;
const dirs = new Set(boards.map((define) => catalog.find((p) => p.define === define).metadataDeviceKey));
for (const dir of dirs) {
  const files = readdirSync(new URL('../../../src/devices/' + dir, import.meta.url), { recursive: true })
    .filter((f) => f.endsWith('.cpp')).map((f) => read('src/devices/' + dir + '/' + f.replace(/\\/g, '/')));
  const driver = files.find((f) => f.includes('g_camera_presenter.init('));
  assert.ok(driver, dir + ' driver');
  assert.match(driver, /bool IRAM_ATTR on_refresh_done\(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t\*, void\*\) \{(?:\s*\/\/[^\n]*)*\s*p4_dsi_readout::noteRefresh\(\);/, dir + ' notes every refresh');
  assert.match(driver, /const bool narrow = p4_dsi_readout::narrow\(w, panel_w\);\s*if \(narrow && !g_camera_presenter\.hiddenUi\(\)\) p4_dsi_readout::beforeWrite\(y, h\);\s*const uint32_t copy_start_us = micros\(\);\s*copy_rect_to_fb\(fb, x, y, w, h, data\);/, dir + ' narrow direct write waits');
  assert.match(driver, /if \(!g_camera_presenter\.hiddenUi\(\)\) p4_dsi_readout::beforeWrite\(dst_y, (?:dst_h|w)\);\s*const uint32_t copy_start_us = micros\(\);\s*p4_dsi_cpu_rotate::rotate_into\(fb,/, dir + ' CPU small area waits before the turn');
  assert.doesNotMatch(driver, /HOMETILES_ISSUE38_BETA/, dir + ' has no test-build switch');
}

// The Tab5 and the 4B with their own panels.
const tab5 = read('src/devices/m5stacks_tab5/device_m5stacks_tab5.cpp');
assert.match(tab5, /on_full_refresh_done\([^)]*\) \{\s*\/\/[^\n]*\n\s*p4_dsi_readout::noteRefresh\(\);/);
assert.match(tab5, /init_tab5_ppa\(\);(?:\s*\/\/[^\n]*)*\s*p4_dsi_readout::setPanelRows\(kPanelHeight\);\s*ensure_full_refresh_signal\(\);/, 'the Tab5 notes refreshes from the start');
assert.match(tab5, /if \(!g_hidden_active\) p4_dsi_readout::beforeWrite\(dst_y, h\);\s*const uint32_t copy_start_us = micros\(\);\s*p4_dsi_cpu_rotate::copy_into\(fb,/);
assert.match(tab5, /if \(!g_hidden_active\) p4_dsi_readout::beforeWrite\(dst_y, w\);\s*const uint32_t copy_start_us = micros\(\);\s*p4_dsi_cpu_rotate::rotate_into\(fb,/);
const b4Panel = read('src/devices/waveshare_4b/dsi_display.cpp');
const b4 = read('src/devices/waveshare_4b/device_waveshare_4b.cpp');
assert.match(b4Panel, /bool IRAM_ATTR on_refresh_done\([^)]*\) \{(?:\s*\/\/[^\n]*)*\s*p4_dsi_readout::noteRefresh\(\);/);
assert.match(b4Panel, /p4_dsi_readout::setPanelRows\(static_cast<uint32_t>\(_fb_height\)\);/);
assert.match(b4, /const bool narrow = p4_dsi_readout::narrow\(w, g_gfx->width\(\)\);\s*int32_t rows = 0;\s*if \(narrow && !g_gfx->hiddenFrame\(\)\) \{/);
// The rows Arduino_DSI_Display writes back per rotation.
assert.match(b4, /if \(rotation == 1\) \{ first_row = x; rows = w; \}\s*else if \(rotation == 2\) first_row = panel_rows - y - h;\s*else if \(rotation == 3\) \{ first_row = panel_rows - x - w; rows = w; \}/);
console.log('p4 refresh sync: ok');
