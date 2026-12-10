// A popup changing its card color redrew the whole V2 screen in 26 visible
// pieces (user 2026-12-09). The V2 now draws such a frame into the framebuffer
// the panel does not read and shows it at the frame's last flush, as the S3
// RGB panels do; the shared P4 presenter owns the two framebuffers.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const body = (source, signature) => {
  const start = source.indexOf(signature);
  assert.ok(start >= 0, `${signature} exists`);
  return source.slice(start, source.indexOf('\n}\n', start));
};

const presenter = read('src/devices/common/p4_dsi_camera_presenter.cpp');
const begin = body(presenter, 'bool Presenter::beginHiddenUi() {');
// Never while a camera stream or the camera full screen owns the second
// framebuffer, and never into a framebuffer the panel may still read.
assert.match(begin, /if \(!ready_ \|\| double_buffer_active_ \|\| full_frames_\) return false;/);
assert.ok(begin.indexOf('finishPendingSwap();') < begin.indexOf('active_index_ ^= 1U;'));
assert.match(begin, /syncCache\(hidden, framebufferBytes\(\), false\)/);
assert.match(begin, /active_index_ \^= 1U;\s*hidden_ui_ = true;/);

const show = body(presenter, 'bool Presenter::showHiddenUi() {');
assert.match(show, /if \(!hidden_ui_\) return false;/, 'a frame drawn in sight swaps nothing');
assert.match(show, /esp_lcd_panel_draw_bitmap\(\s*panel_, 0, 0, config_\.panel_width, config_\.panel_height,\s*framebuffers_\[active_index_\]\);/);
// A refused swap leaves the UI in the framebuffer the panel reads.
assert.match(show, /if \(swap_err != ESP_OK\) \{[^}]*active_index_ \^= 1U;/);
assert.match(show, /drainRefreshSignal\(\);\s*refresh_pending_ = true;/);

// A stream or the full screen starting under a hidden frame shows it first.
assert.match(body(presenter, 'bool Presenter::begin(bool covers_panel) {'), /if \(double_buffer_active_\) return true;[^;]*\s*showHiddenUi\(\);/);
assert.match(body(presenter, 'bool Presenter::beginFullFrames() {'), /showHiddenUi\(\);\s*finishPendingSwap\(\);/);
// A hidden frame is not read by the panel: its writes wait for no read-out.
assert.match(presenter, /if \(before_write_ && !hidden_ui_\) before_write_\(dst_y, h\);/);

const device = read('src/devices/guition_jc8012p4a1_v2/device_guition_jc8012p4a1_v2.cpp');
assert.match(device, /DeviceGuitionJC8012P4A1V2::displayBeginAtomicFrame\(const char\* reason\) \{\s*\(void\)reason;\s*return g_panel_fb_ready && g_camera_presenter\.beginHiddenUi\(\);/);
assert.match(device, /DeviceGuitionJC8012P4A1V2::displayWaitDisplay\(\) \{\s*if \(g_panel_fb_ready\) g_camera_presenter\.showHiddenUi\(\);/);
assert.match(device, /void wait_for_panel_readout\(int32_t first_row, int32_t rows\) \{[^}]*?if \(g_camera_presenter\.hiddenUi\(\)\) return;/);

// One capability for the callers; the frame is shown at its last flush.
// Every board with the shared presenter takes part (user 2026-12-10: the
// 4B showed the stripes the S3 and the V2 no longer had; "the improvements
// of yesterday must be in for every device").
const select = read('src/devices/hidden_ui_frame.h');
assert.match(select, /#if defined\(DEVICE_ESP32_S3_RGB_480\) \|\| defined\(DEVICE_P4_IDF_DSI\) \|\| \\\s*defined\(DEVICE_WAVESHARE_4B\) \|\| defined\(DEVICE_M5STACKS_TAB5\)\s*#define DEVICE_HIDDEN_UI_FRAME/);

// The 4B keeps Arduino_GFX's panel: its DsiDisplay asks the DPI panel for a
// second framebuffer and switches to it like the presenter does.
const b4Panel = read('src/devices/waveshare_4b/dsi_display.cpp');
assert.match(b4Panel, /dpi_cfg\.num_fbs = 2;/);
assert.match(b4Panel, /esp_lcd_dpi_panel_get_frame_buffer\(panel_, 2, &frame_buffer0, &frame_buffer1\)/);
assert.match(b4Panel, /cbs\.on_refresh_done = on_refresh_done;/);
const b4Begin = body(b4Panel, 'bool DsiDisplay::beginHiddenFrame() {');
assert.ok(b4Begin.indexOf('xSemaphoreTake(refresh_done_, pdMS_TO_TICKS(kRefreshTimeoutMs))') < b4Begin.indexOf('_framebuffer = framebuffers_[shown_ ^ 1U];'),
  'never into a framebuffer the panel may still scan');
const b4Show = body(b4Panel, 'bool DsiDisplay::showHiddenFrame() {');
assert.match(b4Show, /if \(!hidden_\) return false;/);
assert.ok(b4Show.indexOf('while (xSemaphoreTake(refresh_done_, 0) == pdTRUE)') < b4Show.indexOf('esp_lcd_panel_draw_bitmap('));
assert.match(b4Show, /esp_lcd_panel_draw_bitmap\(panel_, 0, 0, _fb_width, _fb_height,\s*framebuffers_\[drawn\]\);/);
assert.match(b4Show, /if \(err != ESP_OK\) \{\s*\/\/[^\n]*\n\s*_framebuffer = framebuffers_\[shown_\];/);
assert.match(b4Show, /shown_ = drawn;\s*swap_pending_ = true;/);
const b4Device = read('src/devices/waveshare_4b/device_waveshare_4b.cpp');
assert.match(b4Device, /DeviceWaveshare4B::displayWaitDisplay\(\) \{\s*if \(g_gfx\) \{\s*g_gfx->flush\(\);\s*g_gfx->showHiddenFrame\(\);/);
assert.match(b4Device, /DeviceWaveshare4B::displayBeginAtomicFrame\(const char\* reason\) \{\s*\(void\)reason;\s*return g_gfx && !g_full_active && g_gfx->beginHiddenFrame\(\);/);
// The Tab5 keeps M5GFX, whose DSI panel has one framebuffer (0.3.1 too): the
// DPI panel is created again with two at the start, and a frame drawn out of
// sight goes into the one the panel does not scan and is switched to, like the
// 4B (user 2026-12-10: the copy of b794 still showed a sweep; "bau das mit dem
// zweiten framebuffer"). A frame begun but not drawn yet is never shown.
const tab5 = read('src/devices/m5stacks_tab5/device_m5stacks_tab5.cpp');
assert.match(tab5, /uint16_t\* ui_fb\(\) \{ return g_hidden_active \? g_hidden_fb : g_panel_fb; \}/);
assert.match(body(tab5, 'bool ppa_rotate_to_panel('), /oper\.out\.buffer = ui_fb\(\);/);
const tab5Push = body(tab5, 'void push_pixels_with_ppa_fallback(');
assert.match(tab5Push, /^[^\n]*\n[^\n]*\n\s*if \(g_hidden_active\) g_hidden_drawn = true;/, 'every UI flush marks the hidden frame drawn');
assert.ok(!/g_panel_fb[^\n]*\n/.test(tab5Push.slice(tab5Push.indexOf('if (g_upright)'), tab5Push.indexOf('M5.Display.pushImageDMA'))), 'the CPU paths write where the UI writes');
const tab5Init = body(tab5, 'bool init_double_framebuffer() {');
// b795 cut the running video stream and started a new one: the picture
// stayed shifted ("underrun happens", user 2026-12-10). The controller sleeps
// first, and the new panel starts like M5GFX's cold start.
const order = (text, parts, message) => parts.reduce((at, part) => {
  const next = text.indexOf(part, at);
  assert.ok(next > at || (at === 0 && next >= 0), message + ': ' + part);
  return next;
}, 0);
order(tab5Init, ['sleep_panel(panel);', 'esp_lcd_panel_del(old_handle);', 'start_dpi_panel(panel, bus, dpi, 2, &fb0, &fb1)'],
  'one DPI panel per DSI bus, its controller asleep');
order(tab5Init, ['start_dpi_panel(panel, bus, dpi, 2, &fb0, &fb1)', 'sleep_panel(panel);', 'start_dpi_panel(panel, bus, dpi, 1, &fb0, nullptr)'],
  'without a second framebuffer the panel comes back as M5GFX had it');
assert.match(tab5Init, /esp_restart\(\);/, 'M5GFX never draws into a freed framebuffer');
assert.match(tab5Init, /detail\.buffer = fb0;\s*panel->config_detail\(detail\);/);
assert.match(tab5Init, /point_m5gfx_at\(fb0\);/);
assert.match(tab5Init, /if \(fb1\) ensure_full_refresh_signal\(\);/);
assert.match(body(tab5, 'void sleep_panel(lgfx::Panel_DSI* panel) {'), /panel->setSleep\(true\);\s*vTaskDelay\(pdMS_TO_TICKS\(120\)\);/);
const tab5Start = body(tab5, 'bool start_dpi_panel(');
order(tab5Start, ['dpi.num_fbs = fbs;', 'esp_lcd_new_panel_dpi(', 'PanelDsiAccess::set_handle(panel, handle);',
  'PanelDsiAccess::run_init_panel(panel)', 'esp_lcd_dpi_panel_get_frame_buffer(handle, 2, fb0, fb1)'], 'a cold start on the new panel');
assert.ok(!tab5Start.includes('esp_lcd_panel_init('), "the stream starts inside M5GFX's init_panel, after the controller's init list");
assert.match(tab5, /static bool run_init_panel\(lgfx::Panel_DSI\* panel\) \{\s*return panel && \(panel->\*\(&PanelDsiAccess::init_panel\)\)\(\);/);
assert.match(body(tab5, 'void point_m5gfx_at(void* fb) {'), /lines\[y\] = row \+ static_cast<size_t>\(y\) \* kRowBytes;/, "M5GFX's rows follow the shown framebuffer");
const tab5Display = body(tab5, 'bool init_display() {');
assert.ok(tab5Display.indexOf('init_double_framebuffer();') > tab5Display.indexOf('M5.begin(cfg);') &&
  tab5Display.indexOf('init_double_framebuffer();') < tab5Display.indexOf('M5.Display.fillScreen(0x0000);'), 'before the first pixel, backlight off');
assert.match(body(tab5, 'bool init_tab5_ppa() {'), /if \(!g_panel_fb\) g_panel_fb = /, 'the PPA never takes back a switched framebuffer');
const tab5Show = body(tab5, 'void show_hidden_frame() {');
assert.match(tab5Show, /if \(!drawn \|\| !g_hidden_fb\) return;/);
assert.ok(tab5Show.indexOf('while (xSemaphoreTake(g_full_refresh, 0) == pdTRUE)') < tab5Show.indexOf('esp_lcd_panel_draw_bitmap('), 'signals from before the switch say nothing');
assert.match(tab5Show, /esp_lcd_panel_draw_bitmap\(PanelDsiAccess::handle\(panel\), 0, 0, kPanelWidth,\s*kPanelHeight, g_hidden_fb\);/);
assert.match(tab5Show, /g_shown_fb \^= 1U;\s*g_panel_fb = g_fbs\[g_shown_fb\];\s*point_m5gfx_at\(g_panel_fb\);\s*g_swap_pending = true;/);
assert.ok(!/memcpy|ppa_do_scale_rotate_mirror/.test(tab5Show) && !tab5.includes('ppa_copy_hidden_frame'), 'switched, never copied');
assert.match(tab5, /DeviceM5StacksTab5::displayWaitDisplay\(\) \{[^}]*\}\s*M5\.Display\.waitDMA\(\);\s*show_hidden_frame\(\);/);
const tab5Begin = body(tab5, 'bool DeviceM5StacksTab5::displayBeginAtomicFrame(const char* reason) {');
assert.match(tab5Begin, /if \(!g_display_ready \|\| !g_fbs\[1\] \|\| !g_full_refresh \|\| g_full_active\) return false;/);
assert.ok(tab5Begin.indexOf('xSemaphoreTake(g_full_refresh, pdMS_TO_TICKS(kSwapRefreshTimeoutMs))') < tab5Begin.indexOf('g_hidden_fb = g_fbs[g_shown_fb ^ 1U];'),
  'never into a framebuffer the panel may still scan');
// ESP-IDF 5.5.2 (arduino-esp32 3.3.7) signals the bridge VSYNC, not the
// switch: two signals prove it (espp m5stack-tab5 PR #877).
assert.match(tab5Begin, /for \(int i = 0; i < 2; \+\+i\) \{\s*if \(xSemaphoreTake\(g_full_refresh, pdMS_TO_TICKS\(kSwapRefreshTimeoutMs\)\) != pdTRUE\)/);
assert.match(body(tab5, 'bool DeviceM5StacksTab5::displayBeginFullFrames() {'), /if \(g_full_active\) return true;[^;]*\s*show_hidden_frame\(\);/);
assert.match(read('src/devices/m5stacks_tab5/device_m5stacks_tab5.h'), /bool displayBeginAtomicFrame\(const char\* reason\);/);
const display = read('src/core/display/display_manager.cpp');
assert.match(display, /#elif defined\(DEVICE_HIDDEN_UI_FRAME\)\s*if \(lv_display_flush_is_last\(lv_disp\)\) \{\s*DeviceImpl::displayWaitDisplay\(\);/);

// Each presenter board starts the hidden frame and shows it in the function
// display_manager calls at the frame's last flush: displayCommit for the
// boards of its first branch, displayWaitDisplay for the others.
const deviceSelect = read('src/devices/device_select.h');
const group = (name) => {
  const end = deviceSelect.indexOf(`#define ${name}\n`);
  assert.ok(end >= 0, `${name} is defined`);
  return [...deviceSelect.slice(deviceSelect.lastIndexOf('#if ', end), end).matchAll(/defined\((DEVICE_\w+)\)/g)].map((m) => m[1]);
};
const commitBranch = display.slice(display.indexOf('static inline void commit_display_if_last'), display.indexOf('#elif defined(DEVICE_HIDDEN_UI_FRAME)'));
const commitBoards = new Set([...commitBranch.matchAll(/defined\((DEVICE_\w+)\)/g)].flatMap((m) =>
  m[1].endsWith('_FAMILY') || m[1] === 'DEVICE_WAVESHARE_TOUCH_LCD_X' ? group(m[1]) : [m[1]]));
const catalog = JSON.parse(read('tools/device-profiles.json')).profiles;
const sourcesOf = (dir) => fs.readdirSync(path.join(root, dir), { recursive: true })
  .filter((name) => name.endsWith('.cpp')).map((name) => read(path.join(dir, name))).join('\n');
const presenterBoards = group('DEVICE_P4_IDF_DSI');
assert.ok(presenterBoards.length >= 13, 'every presenter board is listed');
for (const define of presenterBoards) {
  const profile = catalog.find((entry) => entry.define === define);
  assert.ok(profile, `${define} has a profile`);
  const source = sourcesOf(`src/devices/${profile.metadataDeviceKey}`);
  assert.match(source, /::displayBeginAtomicFrame\(const char\* reason\) \{\s*\(void\)reason;\s*return g_panel_fb_ready && g_camera_presenter\.beginHiddenUi\(\);/,
    `${define} draws a frame out of sight`);
  const flush = commitBoards.has(define) ? 'displayCommit' : 'displayWaitDisplay';
  assert.match(source, new RegExp(`::${flush}\\(\\) \\{(?:\\s*//[^\\n]*)*\\s*if \\(g_panel_fb_ready\\) g_camera_presenter\\.showHiddenUi\\(\\);`),
    `${define} shows it at the last flush (${flush})`);
}
for (const [file, fn] of [
  ['src/tiles/runtime/tile_icon_source.cpp', 'void show_popup_color_step(uint32_t color) {'],
  ['src/tiles/runtime/tile_renderer.cpp', 'static void draw_cover_frame_hidden(lv_obj_t* cover_image) {'],
  ['src/ui/popups/media/media_popup.cpp', 'static void draw_next_frame_hidden(const MediaPopupContext* ctx) {'],
]) {
  const fnBody = body(read(file), fn);
  assert.ok(fnBody.includes('#if defined(DEVICE_HIDDEN_UI_FRAME)') && fnBody.includes('DeviceImpl::displayBeginAtomicFrame('), `${file} draws hidden on every board that can`);
  // Never through the active screen: it is hidden under the screensaver and
  // LVGL drops its invalidation, so the old hidden picture came up (b754).
  assert.ok(fnBody.includes('hidden_ui_frame_redraw_all();') && !fnBody.includes('lv_obj_invalidate(lv_screen_active())'), `${file} redraws the whole display into the hidden frame`);
}
assert.match(select, /inline void hidden_ui_frame_redraw_all\(\) \{ lv_obj_invalidate\(lv_layer_top\(\)\); \}/);
console.log('p4 hidden ui frame: ok');
