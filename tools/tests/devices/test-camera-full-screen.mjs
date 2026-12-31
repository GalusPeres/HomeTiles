// Camera full screen (#65): the Bridge sends frames already in the panel's
// own framebuffer size and orientation, and the hardware JPEG decoder writes
// them straight into the framebuffer the panel does not scan (no PPA, no
// scaling). Enlarging the 752 x 424 stream by PPA reached 30 FPS on the V2
// (b314) but looked pixelated, missed the screen edge by the PPA's 1/16
// steps and built the black cover up through LVGL in ~0.5 s. Entering keeps
// a copy of the UI, which stays on screen until the first full frame; leaving
// swaps the copy back with the popup's first picture in it.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (relativePath) =>
  fs.readFileSync(path.join(repoRoot, relativePath), 'utf8').replace(/\r\n/g, '\n');

const presenter = read('src/devices/common/p4_dsi_camera_presenter.cpp');
const dispatch = read('src/devices/device.cpp');
const stream = read('src/video/camera_stream.cpp');
const popup = read('src/ui/popups/camera/camera_popup.cpp');
const mqtt = read('src/network/mqtt/mqtt_handlers.cpp');

const body = (source, signature) => {
  const start = source.indexOf(signature);
  assert.notEqual(start, -1, `${signature} is missing`);
  const end = source.indexOf('\n}\n', start);
  return source.slice(start, end + 2);
};

// The Bridge's clockwise turn is the PPA's counter-clockwise one inverted:
// present() uses 90 CCW for rotation & 2 on the quarter-turned panels.
const info = body(presenter, 'bool Presenter::fullFrameInfo(');
assert.match(info, /Portrait90Or270\) \{\s*turn_cw = \(rotation & 0x02U\) \? 270 : 90;\s*\} else \{\s*turn_cw = \(rotation & 0x02U\) \? 180 : 0;/);
assert.match(presenter, /present\([\s\S]*?\{\s*\/\/ Full-screen frames own both framebuffers until endFullFrames\(\)\.\s*if \(!ready_ \|\| full_frames_ \|\|/,
  'no PPA frame may land in a full-screen framebuffer');

const begin = body(presenter, 'bool Presenter::beginFullFrames(');
assert.match(begin, /const bool black = !full_frame_paint::keep\(\);\s*bool ok = true;\s*if \(black\) \{\s*std::memset\(inactive, 0, bytes\);\s*ok = syncCache\(inactive, bytes, false\) && swapTo\(inactive\);\s*\}/,
  'the UI stays, or black at once: cleared, written back, swapped in');
assert.ok(begin.indexOf('swapTo(inactive)') < begin.indexOf('startCopy(ui_copy_, active)'),
  'the UI is kept beside that (test-presenter-copy-beside.mjs runs it)');
assert.match(body(presenter, 'uint16_t* Presenter::acquireFullFrame('),
  /if \(!settleCopy\(\)\) return nullptr;\s*finishPendingSwap\(\);\s*uint16_t\* framebuffer = inactiveFramebuffer\(\);/,
  'the decoder writes only a framebuffer the panel no longer scans and whose UI is kept');
assert.match(body(presenter, 'bool Presenter::submitFullFrame('),
  /syncCache\(frame, framebufferBytes\(\), true\)\) return false;\s*return swapTo\(frame\);/);
const end = body(presenter, 'void Presenter::endFullFrames(');
assert.match(end, /if \(!readied \|\| !settled\) std::memcpy\(inactive, ui_copy_, framebufferBytes\(\)\);\s*full_frame_paint::into\(inactive\);\s*if \(syncCache\(inactive, framebufferBytes\(\), false\)\) swapTo\(inactive\);/);
assert.match(end, /double_buffer_active_ = false;/, 'a later popup frame copies the whole UI again');

// Every P4 panel (user 09.10.: all devices) and the ESP32-S31's, which decodes
// in hardware too (test-s31-picture.mjs). The ESP32-S3 panels decode in software
// into theirs (test-s3-full-frames.mjs). The shared-presenter panels all use the same five calls; the Tab5
// (M5GFX) and the 4B (Arduino_GFX) have one framebuffer of their own.
assert.match(dispatch, /#if defined\(DEVICE_P4_IDF_DSI\) \|\| defined\(DEVICE_M5STACKS_TAB5\) \|\| defined\(DEVICE_WAVESHARE_4B\) \|\| \\\n\s*defined\(DEVICE_AVATTO_HA_XS01\) \|\| defined\(DEVICE_GUITION_JC1060F570C\)\s*bool displayFullFrameInfo[\s\S]*?#elif defined\(DEVICE_ESP32_S3_RGB_480\)[\s\S]*?return rgb_full_frames::info\(width, height, turn_cw\);[\s\S]*?#else\s*bool displayFullFrameInfo\(uint16_t&, uint16_t&, uint16_t&\) \{ return false; \}/);
const presenterDevices = ['guition_jc8012p4a1_v2', 'guition_jc8012p4a1', 'guition_jc1060p470c',
  'guition_jc1060p470c_v2', 'guition_jc4880p443_portrait', 'waveshare_touch_lcd_4_3',
  'waveshare_touch_lcd_7', 'waveshare_touch_lcd_7b', 'waveshare_touch_lcd_8', 'waveshare_touch_lcd_10_1',
  'waveshare_touch_lcd_5'];
// Boards of the shared Waveshare P4 DSI driver have its source and API.
const sharedDriver = new Set(['waveshare_touch_lcd_5']);
for (const name of presenterDevices) {
  const source = read(sharedDriver.has(name) ? 'src/devices/waveshare_touch_lcd_5/dsi_driver/waveshare_p4_dsi.cpp'
    : `src/devices/${name}/device_${name}.cpp`);
  const header = read(sharedDriver.has(name) ? 'src/devices/waveshare_touch_lcd_5/dsi_driver/waveshare_p4_dsi.h'
    : `src/devices/${name}/device_${name}.h`);
  // The panels that turn a turned layout the other way round pass the turn
  // they draw the UI with (frame_rotation, test-upright-layout.mjs).
  assert.match(source, /g_camera_presenter\.fullFrameInfo\((?:g_rotation|frame_rotation\(\)), width, height, turn_cw\)/, name);
  assert.match(source, /return g_panel_fb_ready && g_camera_presenter\.beginFullFrames\(\);/, name);
  assert.match(source, /return g_panel_fb_ready \? g_camera_presenter\.acquireFullFrame\(bytes\) : nullptr;/, name);
  assert.match(source, /return g_panel_fb_ready && g_camera_presenter\.submitFullFrame\(\);/, name);
  assert.match(source, /if \(g_panel_fb_ready\) g_camera_presenter\.endFullFrames\(\);/, name);
  assert.match(header, /bool displayFullFrameInfo\(uint16_t& width, uint16_t& height, uint16_t& turn_cw\);\s*bool displayBeginFullFrames\(\);/, name);
}
const deviceSelect = read('src/devices/device_select.h');
const dsiEnd = deviceSelect.indexOf('#define DEVICE_P4_IDF_DSI');
const dsiBlock = deviceSelect.slice(deviceSelect.lastIndexOf('#if ', dsiEnd), dsiEnd);
for (const name of presenterDevices) {
  assert.ok(dsiBlock.includes(`defined(DEVICE_${name.toUpperCase()})`), `${name} is a DEVICE_P4_IDF_DSI panel`);
}

// Frames are multiples of 16 high (JPEG blocks; the Bridge checks it): a
// 1024 x 600 panel gets 592 rows, centred on a cache line, the rest black.
const rows = body(presenter, 'bool Presenter::fullFrameRows(');
assert.match(rows, /config_\.panel_width % 16 != 0\) return false;/);
assert.match(rows, /rows = config_\.panel_height - config_\.panel_height % 16;/);
assert.match(rows, /% kCacheLineSize != 0\) --top;/);
const acquire = body(presenter, 'uint16_t* Presenter::acquireFullFrame(');
assert.match(acquire, /std::memset\(framebuffer, 0,/);
assert.match(acquire, /bytes = static_cast<size_t>\(rows\) \* row_pixels \* sizeof\(uint16_t\);\s*return framebuffer \+ static_cast<size_t>\(top\) \* row_pixels;/);

// The Tab5 (M5GFX, one framebuffer): the decoder writes the scanned
// framebuffer right after a refresh, faster than the panel reads it.
const tab5 = read('src/devices/m5stacks_tab5/device_m5stacks_tab5.cpp');
assert.match(tab5, /panel->\*\(&PanelDsiAccess::_disp_panel_handle\)/);
assert.match(tab5, /cbs\.on_refresh_done = on_full_refresh_done;/);
assert.match(body(tab5, 'uint16_t* DeviceM5StacksTab5::displayAcquireFullFrame('),
  /xSemaphoreTake\(g_full_refresh, 0\);\s*xSemaphoreTake\(g_full_refresh, pdMS_TO_TICKS\(40\)\);/);
const tab5Begin = body(tab5, 'bool DeviceM5StacksTab5::displayBeginFullFrames(');
assert.ok(tab5Begin.indexOf('std::memcpy(g_full_ui_copy, g_panel_fb') < tab5Begin.indexOf('std::memset(g_panel_fb, 0'));
assert.match(body(tab5, 'void DeviceM5StacksTab5::displayEndFullFrames('), /std::memcpy\(g_panel_fb, g_full_ui_copy, kPanelFrameBytes\);\s*sync_panel_fb\(false\);/);
const b4 = read('src/devices/waveshare_4b/device_waveshare_4b.cpp');
// The 4B: every rotation, the Bridge turns as Arduino_GFX turns the UI
// (#155; test-camera-preview-rotations runs it).
assert.match(body(b4, 'bool DeviceWaveshare4B::displayFullFrameInfo('),
  /turn_cw = static_cast<uint16_t>\(\(g_gfx->getRotation\(\) & 0x03\) \* 90U\);/,
  'the 4B: full screen in every rotation');
assert.doesNotMatch(body(b4, 'bool DeviceWaveshare4B::displayFullFrameInfo('), /& 0x01\) != 0/);
const b4Begin = body(b4, 'bool DeviceWaveshare4B::displayBeginFullFrames(');
assert.ok(b4Begin.indexOf('memcpy(g_full_ui_copy, framebuffer, bytes);') < b4Begin.indexOf('memset(framebuffer, 0, bytes);'));
assert.match(body(b4, 'bool DeviceWaveshare4B::displaySubmitFullFrame('), /ESP_CACHE_MSYNC_FLAG_DIR_M2C \| ESP_CACHE_MSYNC_FLAG_INVALIDATE/);
assert.match(body(tab5, 'bool DeviceM5StacksTab5::displayFullFrameInfo('),
  /turn_cw = \(g_rotation & 0x02\) \? 180 : 0;[\s\S]*?turn_cw = \(g_rotation & 0x02\) \? 270 : 90;/);

// The worker keeps the newest JPEG; the UI loop decodes it in the
// framebuffer's own byte order and checks the size first.
assert.match(stream, /if \(full\) return queue_full_frame\(jpeg, jpeg_bytes\);\n[\s\S]{0,220}?\n  return decode_and_keep\(jpeg, jpeg_bytes\);/);
assert.match(stream, /presented_ok = present_frame\(full, input, jpeg_bytes\);/);
const process = body(stream, 'static void process_full_frame(');
assert.match(process, /Device::displayAcquireFullFrame\(frame_bytes\)/);
assert.match(process, /info\.width != g_full_width \|\| info\.height != g_full_height/);
assert.match(process, /decode_config\.rgb_order = JPEG_DEC_RGB_ELEMENT_ORDER_BGR;/);
assert.match(process, /Dma2dArbiterGuard dma2d_guard\(100\);/);
assert.match(process, /shown = Device::displaySubmitFullFrame\(\);/);
assert.match(stream, /if \(g_full_shown\) \{\s*process_full_frame\(\);\s*return;\s*\}/);
assert.match(body(stream, 'void camera_stream_stop('), /g_stop_requested = true;[\s\S]*?g_full_shown = false;/,
  'after stop the UI never touches the slots the worker frees');

// The popup: both switches run in the loop, LVGL draws nothing meanwhile.
const enter = body(popup, 'static void enter_full_screen(');
// The Bridge is asked first and readies the frames while the panel turns
// (b64; asked last until then, 120 to 170 ms later on the V2). The old stream is
// stopped before: ended by the Bridge unasked it counts as a transport error.
// What LVGL still owes is drawn while it has the popup's picture (b67): the kept
// popup must not have a hole there, nor the panel show one.
const order = ['lv_refr_now(display);', 'lv_display_enable_invalidation(display, false);',
  'lv_image_set_src(ctx->image, nullptr);', 'lv_obj_add_flag(ctx->image, LV_OBJ_FLAG_HIDDEN);',
  'take_popup_picture(ctx, ctx->last_picture);', 'camera_stream_stop();', 'mqttPublishCameraFullScreenOpen(',
  'Device::displayBeginFullFrames(taken)', 'ctx->full = true;'];
for (let i = 1; i < order.length; ++i) {
  assert.ok(enter.indexOf(order[i - 1]) < enter.indexOf(order[i]), `${order[i - 1]} before ${order[i]}`);
}
const leave = body(popup, 'static void leave_full_screen(');
// The S3 keeps no copy of the UI: LVGL draws all of it anew, out of sight.
const backS3 = body(popup, 'static void bring_popup_back(');
assert.ok(backS3.indexOf('Device::displayEndFullFrames();') < backS3.indexOf('lv_display_enable_invalidation(display, true);'));
assert.match(backS3, /DeviceImpl::displayBeginAtomicFrame\("camera-back"\);\s*hidden_ui_frame_redraw_all\(\);/);
const back = body(popup.slice(popup.indexOf(backS3) + backS3.length), 'static void bring_popup_back(');
assert.ok(back.indexOf('Device::displayEndFullFrames(') < back.indexOf('lv_display_enable_invalidation(display, true);'));
for (const [first, then] of [['camera_stream_take_shown(ctx->last_picture);', 'camera_stream_stop();'],
  ['camera_stream_stop();', 'open_popup_stream(ctx);'], ['open_popup_stream(ctx);', 'Device::displayReadyUi();']]) {
  assert.ok(leave.indexOf(first) > 0 && leave.indexOf(first) < leave.indexOf(then), `back: ${first} before ${then}`);
}
// A quick tap back: the answer to the first request comes when the other view
// is asked already. It starts nothing, shows no error and ends no waiting.
const answered = body(popup, 'void camera_popup_handle_mqtt_status(');
assert.match(answered, /strcmp\(doc\["view"\] \| "", g_camera_popup->full \? "popup" : "full"\) == 0\) \{[^}]*return;\s*\}\s*g_camera_popup->waiting_for_bridge = false;/);
// The panel names its other view, so that the Bridge keeps it ready.
assert.equal([...mqtt.matchAll(/camera_other_view_field\(also, sizeof\(also\), (?:true|false)\);/g)].length, 2);
assert.match(mqtt, /\\"also\\":\[%u,%u,%u,\\"%s\\"\]/);
// What the popup's first picture needs beside it is copied meanwhile.
assert.match(body(popup, 'static void start_camera_stream('), /if \(!full\) Device::displayPrepareFramePreview\(\);/);
assert.match(popup, /static void video_event_cb[\s\S]*?full_request = kFullEnter;/);
assert.match(popup, /if \(full_request == kFullEnter\) \{\s*enter_full_screen\(\);[\s\S]{0,400}?\} else if \(full_request == kFullLeave\) \{\s*leave_full_screen\(true\);/);
assert.match(popup, /if \(g_camera_popup->full\) \{\s*\/\/ A Bridge before full-screen frames[\s\S]*?leave_full_screen\(true\);/,
  'an older Bridge refuses: back to the popup');
assert.match(body(popup, 'static void start_camera_stream('), /if \(camera_stream_is_active\(\)\) \{\s*ctx->pending_url = url;/,
  'a new stream waits for the previous task (stop is asynchronous)');
assert.match(body(popup, 'static void close_camera_popup('), /leave_full_screen\(false\);/);

// Every stream asks for the transport camera_transport picks (its steps:
// tools/tests/devices/test-camera-transport-steps.mjs).
const transport = read('src/video/camera_transport.cpp');
// The quality and, from b504, the camera sound request follow the window.
for (const fn of ['void mqttPublishCameraFullScreenOpen(', 'void mqttPublishCameraCommand(']) {
  assert.match(body(mqtt, fn), /\\"chunk\\":%u,\\"window\\":%u%s%s%s%s,/);
  assert.match(body(mqtt, fn), /camera_quality_field\(quality, sizeof\(quality\)\);/);
  assert.match(body(mqtt, fn), /static_cast<unsigned>\(transport\.chunk_bytes\),\s*static_cast<unsigned>\(transport\.window\), quality, also, still, camera_audio_field\(\)\);/);
  // A picture every so many seconds in place of the video (#215).
  assert.match(body(mqtt, fn), /camera_still_field\(still, sizeof\(still\)\);/);
}
assert.match(body(mqtt, 'static void camera_still_field('),
  /const uint8_t seconds = camera_popup_still_seconds\(\);\s*if \(seconds\) snprintf\(out, size, ",\\"still\\":%u", static_cast<unsigned>\(seconds\)\);/);
// The panel's JPEG quality only where it asks for one (none today: the S3's
// 5 in b329 looked no different); older Bridges ignore the field.
assert.match(body(mqtt, 'static void camera_quality_field('), /if \(camera_geometry::kJpegQuality\) \{\s*snprintf\(out, size, ",\\"quality\\":%u",/);
const geometry = read('src/video/camera_geometry.h');
assert.match(geometry, /#if defined\(DEVICE_ESP32_S3_RGB_480\)[\s\S]*?kJpegQuality = 0;[\s\S]*?#else[\s\S]*?kJpegQuality = 0;[\s\S]*?kFullFit = "contain";\s*#endif/,
  'the P4 keeps its framebuffer-sized frames with the Bridge\'s bars');
// A restart the user or an update asked for clears the "fast stream runs"
// mark (b327: an OTA during a stream fell back for the new firmware); the
// recovery restarts (network wedge, display timeout) keep it.
assert.match(transport, /void planned_restart\(\) \{\s*if \(g_run_marked\) write_run_mark\(0\);\s*\}/);
const handlerUtils = read('src/web/server/handlers/web_admin_handler_utils.h');
assert.match(body(handlerUtils, 'inline void prepareDisplayForRestart('), /camera_transport::planned_restart\(\);/);
const ino = read('HomeTiles.ino');
assert.match(ino, /\[Update\] Successful - restarting"\);\s*camera_transport::planned_restart\(\);/);
assert.match(body(ino, 'static void apply_system_reboot('), /camera_transport::planned_restart\(\);/);
for (const recovery of ['src/network/network_manager.cpp', 'src/devices/common/p4_dsi_camera_presenter.cpp']) {
  assert.doesNotMatch(read(recovery), /planned_restart/, `${recovery}: a recovery restart keeps the fallback`);
}
assert.match(stream, /constexpr size_t kCameraMaxChunkBytes = 32 \* 1024;/);
assert.match(body(stream, 'static void run_camera_task('), /chunk_bytes > kCameraMaxChunkBytes\) \{/);
assert.equal((body(stream, 'static void run_camera_task(').match(/g_transport_failed = !g_stop_requested;/g) || []).length, 4,
  'safety stop, receive, block and acknowledgement errors count as transport failures');
assert.match(popup, /if \(camera_stream_take_transport_failure\(\) && g_camera_popup->stream_fast\) \{\s*g_camera_popup->stream_fast = false;\s*camera_transport::fall_back\(/,
  'a fast stream ending in a transport error: a step slower until restart, the same view again');
assert.match(body(popup, 'static void close_camera_popup('), /camera_transport::popup_closed\(\);/);

// Never black in between (b67/b68, user 2026-12-25: the black showed at every
// change). The view that ends stays until the other one's first picture, or for
// kSwitchStillMs; test-camera-switch-views.mjs runs both. The popup's old
// picture never comes back: without a new one its place is drawn again.
assert.match(popup, /constexpr uint32_t kSwitchStillMs = 250;/);
assert.match(leave, /if \(seen \|\| !ctx->resuming\) lv_obj_invalidate\(ctx->video\);/);
assert.match(presenter, /void Presenter::end\(\) \{\s*\/\/ A stream stopping under the full screen leaves it to endFullFrames\(\)\.\s*if \(full_frames_ \|\| !double_buffer_active_\) return;/);

// Back from the full screen: only the screen outside the popup is drawn
// again; the popup keeps its picture and status until its stream shows
// (b315 showed Buffering and stalled 350 ms on a whole-screen redraw). Only a
// popup that was never drawn (the tile opened the full screen directly, b375)
// needs the whole screen again before it shows.
const skippedRedraw = /if \(ctx->shell_skipped\) lv_obj_invalidate\(lv_screen_active\(\)\);/;
assert.match(leave, skippedRedraw);
assert.doesNotMatch(leave.replace(skippedRedraw, '') + back, /lv_obj_invalidate\(lv_screen_active\(\)\)/);
assert.match(back, /lv_obj_invalidate_area\(lv_screen_active\(\), &area\)/);
assert.match(leave, /ctx->resuming = reopen && ctx->visible;/);
assert.match(popup, /g_camera_popup->resuming \? nullptr : g_camera_popup->status/);
assert.match(body(popup, 'void camera_popup_set_status('),
  /if \(!error && g_camera_popup && g_camera_popup->resuming\) \{\s*camera_stream_set_external_status\(text, error\);\s*return;/);

console.log('Camera full screen: decoder straight into the framebuffer, UI kept and restored');
