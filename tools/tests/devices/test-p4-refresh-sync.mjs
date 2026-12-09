// A small area written into the framebuffer while the panel reads those rows
// shows for one frame as two pictures side by side (V2 videos 2026-12-09: a
// strip ahead of a quickly dragged brightness bar). The write-back waits
// until the read-out is clear of the area's rows (p4_dsi_refresh_sync.h).
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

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

// The V2 measures the frame in its refresh callback and waits before the
// turn, in local test builds only: turned pixels lie in the cache, and lines
// the cache gives up early showed as vertical strokes when the wait came
// between turn and write-back (b751).
assert.match(device, /on_refresh_done\([^)]*\) \{\s*const uint32_t now_us = static_cast<uint32_t>\(esp_timer_get_time\(\)\);/);
assert.match(device, /#if defined\(HOMETILES_ISSUE38_BETA\)\s*wait_for_panel_readout\(dst_y, dst_h\);\s*const uint32_t copy_start_us[^;]*;\s*#endif\s*p4_dsi_cpu_rotate::rotate_into\(fb,[^;]*;\s*flush_framebuffer_rect\(fb, dst_x, dst_y, dst_w, dst_h\);\s*#if defined\(HOMETILES_ISSUE38_BETA\)\s*note_small_copy\(/);
assert.match(device, /rows\) \* g_small_copy_us_per_row\);/, 'the wait uses the measured copy time');
assert.match(device, /if \(wait_us > kLongestWaitUs\) \{\s*\+\+skipped;/);
// The upright layout goes through the shared presenter: a board that sets the
// timing waits there too, before the copy; a board that sets none is unchanged.
const presenter = read('src/devices/common/p4_dsi_camera_presenter.cpp');
const presenterHeader = read('src/devices/common/p4_dsi_camera_presenter.h');
assert.match(presenter, /if \(before_write_ && !hidden_ui_\) before_write_\(dst_y, h\);\s*const uint32_t copy_start_us = micros\(\);\s*p4_dsi_cpu_rotate::copy_into\(/);
assert.match(presenter, /if \(after_write_\) after_write_\(h, micros\(\) - copy_start_us\);/);
assert.match(presenterHeader, /BeforeWrite before_write_ = nullptr;/);
assert.match(device, /#if defined\(HOMETILES_ISSUE38_BETA\)[^#]{0,200}g_camera_presenter\.setWriteTiming\(wait_for_panel_readout, note_small_copy\);\s*#endif/);
console.log('p4 refresh sync: ok');
