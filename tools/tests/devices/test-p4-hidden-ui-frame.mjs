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
const select = read('src/devices/hidden_ui_frame.h');
assert.match(select, /#if defined\(DEVICE_ESP32_S3_RGB_480\) \|\| defined\(DEVICE_GUITION_JC8012P4A1_V2\)\s*#define DEVICE_HIDDEN_UI_FRAME/);
const display = read('src/core/display/display_manager.cpp');
assert.match(display, /#elif defined\(DEVICE_HIDDEN_UI_FRAME\)\s*if \(lv_display_flush_is_last\(lv_disp\)\) \{\s*DeviceImpl::displayWaitDisplay\(\);/);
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
