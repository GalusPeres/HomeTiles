// The ESP32-S3 480 x 480 panels show the camera too (user 2026-10-09): the
// same TCP stream as the P4, decoded in software (esp_new_jpeg since b850,
// tjpgd before) in the camera task
// and drawn by LVGL; the full screen shows the whole picture (480 x 480 with
// the Bridge's black bars, nothing cut) at fewer frames per second.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (relativePath) =>
  fs.readFileSync(path.join(repoRoot, relativePath), 'utf8').replace(/\r\n/g, '\n');

const stream = read('src/video/camera_stream.cpp');
const geometry = read('src/video/camera_geometry.h');
const popup = read('src/ui/popups/camera/camera_popup.cpp');
const registry = read('src/types/types_registry.cpp');

// One stream module: the P4 hardware decoder, or esp_new_jpeg on the S3
// (b850: Espressif's decoder with the S3's SIMD, shipped with arduino-esp32
// 4.0; tjpgd took about 125 ms a popup frame, Tessera measured 33-37 ms with
// esp_new_jpeg on the same Guition, build/analysis/2026-12-15-analyse.md).
assert.match(stream, /SOC_JPEG_DECODE_SUPPORTED\n#define CAMERA_STREAM_HW_JPEG 1\n#elif defined\(DEVICE_ESP32_S3_RGB_480\)\n#define CAMERA_STREAM_HW_JPEG 0/);
assert.match(stream, /#include <esp_jpeg_dec\.h>/);
assert.doesNotMatch(stream, /tjpgd\.h|jd_prepare|jd_decomp/);
assert.match(stream, /config\.output_type = JPEG_PIXEL_FORMAT_RGB565_LE;\s*config\.block_enable = as_blocks;/,
  'native RGB565 straight from the decoder, as LVGL draws the frames');
// Whole MCU rows: one row a call with a tick between, the RGB panel scans
// out of the same PSRAM; otherwise the picture in one call.
assert.match(stream, /const bool whole_mcus = width % 8U == 0U && height % 8U == 0U;/);
assert.match(stream, /const bool blocks = readable && decoder\.blocks;/);
// One decoder for the stream (b61): opened once, not twice a picture, closed
// with the stream and after anything it could not read.
assert.equal([...stream.matchAll(/jpeg_dec_open\(/g)].length, 1);
assert.match(stream, /if \(!handle\) \{\s*jpeg_dec_config_t config/);
assert.match(stream, /run_camera_task\(\);\n#if !CAMERA_STREAM_HW_JPEG\n  g_soft_decoder\.close\(\);\n#endif/);
assert.match(stream, /if \(error != JPEG_ERR_OK\) \{\s*decoder\.close\(\);\s*release_write_buffer\(index\);/);
assert.match(stream, /error = jpeg_dec_get_process_count\(decoder\.handle, &count\);/);
assert.match(stream, /if \(blocks && i \+ 1 < count\) vTaskDelay\(kDecodeBreath\);/);
// Never past the frame buffer: checked before and while decoding.
assert.match(stream, /if \(needed > g_pixel_bytes\) \{\s*error = JPEG_ERR_NO_MEM;/);
assert.match(stream, /if \(at > g_pixel_bytes\) error = JPEG_ERR_NO_MEM;/);
// The decoder's memory internal while enough of it is left for Wi-Fi and
// lwIP, else from PSRAM (b61), in every S3 build (local and CI).
for (const name of ['jpeg_calloc', 'jpeg_calloc_inner', 'jpeg_calloc_align', 'jpeg_calloc_align_inner']) {
  assert.match(stream, new RegExp(`extern "C" void\\* __wrap_${name}\\(`));
}
const reserve = Number(stream.match(/constexpr size_t kJpegReserve = (\d+) \* 1024;/)[1]);
const guard = Number(read('src/video/tcp_ack_wire.h').match(/kMinCameraDmaHeadroomBytes = (\d+)U? \* 1024/)[1]);
// Also once pages had followed the finger: 46 KB were left there (b61 log).
assert.ok(reserve >= guard + 10 && reserve + 10 <= 46, 'the work memory never brings the stream near its own safety stop');
assert.match(stream, /if \(heap_caps_get_free_size\(MALLOC_CAP_INTERNAL \| MALLOC_CAP_DMA\) >= kJpegReserve \+ size\) \{\s*memory = heap_caps_aligned_calloc\(aligned, 1, size, MALLOC_CAP_INTERNAL \| MALLOC_CAP_8BIT\);/);
assert.match(stream, /if \(!memory\) \{\s*memory = heap_caps_aligned_calloc\(aligned, 1, size, MALLOC_CAP_SPIRAM \| MALLOC_CAP_8BIT\);/);
const workflow = read('.github/workflows/firmware.yml');
const localBuild = read('tools/build-firmware-local.ps1');
assert.match(workflow, /lvgl-iram\.ld"\n[^\n]*\n[^\n]*\n\s*for jpeg_alloc in jpeg_calloc jpeg_calloc_inner jpeg_calloc_align jpeg_calloc_align_inner; do\n\s*elf_flags="\$\{elf_flags\} -Wl,--wrap=\$\{jpeg_alloc\}"/);
assert.match(localBuild, /if \(\$isNativeS3\) \{[\s\S]{0,400}?foreach \(\$jpegAlloc in @\('jpeg_calloc', 'jpeg_calloc_inner', 'jpeg_calloc_align', 'jpeg_calloc_align_inner'\)\) \{\s*\$elfFlags = "\$elfFlags -Wl,--wrap=\$jpegAlloc"/);
// The popup's frames exactly its size; the full screen's the whole picture
// without bars (Bridge fit "inside", b330: the bars were almost half of each
// 480 x 480 frame), any size within the screen, its own size for LVGL.
assert.match(stream, /const bool size_ok = g_full_mode\s*\? width <= g_frame_w && height <= g_frame_h\s*: width == g_frame_w && height == g_frame_h;/);
// The decoder writes rows one after another: a smaller full-screen picture
// lies at its own width, so LVGL gets that row length with the size.
assert.match(stream, /g_images\[index\]\.header\.w = width;\s*g_images\[index\]\.header\.h = height;\s*g_images\[index\]\.header\.stride = static_cast<uint32_t>\(width\) \* sizeof\(uint16_t\);\s*publish_write_buffer\(index\);/);
assert.match(stream, /g_images\[i\]\.header\.cf = LV_COLOR_FORMAT_RGB565;/, 'native RGB565: LVGL copies the frames unconverted');
assert.match(stream, /const bool full = CAMERA_STREAM_HW_JPEG && g_full_mode;/, 'software decoding decodes the full screen\'s frames in the task too');
assert.match(stream, /lv_image_cache_drop\(&g_images\[ready\]\);\s*lv_image_header_cache_drop\(&g_images\[ready\]\);\s*lv_image_set_src\(image, &g_images\[ready\]\);\s*lv_obj_invalidate\(image\);/,
  'a reused buffer with new pixels or a new size is drawn again');
assert.match(stream, /g_frame_w = full_screen \? camera_geometry::kSoftFullWidth : popup_w;/);
// b327 left the S3's full screen black: the hardware full-screen flag skipped
// LVGL's presentation; and the other view's last frame showed while switching.
assert.match(stream, /g_full_shown = CAMERA_STREAM_HW_JPEG && full_screen;/);
assert.match(stream, /#if !CAMERA_STREAM_DIRECT\n[^#]*take_frame = take_frame && !g_stop_requested;\n#endif\n  if \(take_frame\) \{/);

// The S3's sizes and rate: the whole screen in full screen, a few frames.
assert.match(geometry, /#if defined\(DEVICE_ESP32_S3_RGB_480\)[\s\S]*?kFps = 20;[\s\S]*?kSoftFullWidth = 480;\s*inline constexpr uint16_t kSoftFullHeight = 480;/);
// b329's JPEG quality 5 looked no different and cost FPS: the Bridge's own.
assert.match(geometry, /#if defined\(DEVICE_ESP32_S3_RGB_480\)[\s\S]*?kJpegQuality = 0;[\s\S]*?kFullFit = "inside";[\s\S]*?#else[\s\S]*?kFullFit = "contain";/);
const mqttHandlers = read('src/network/mqtt/mqtt_handlers.cpp');
assert.match(mqttHandlers, /\\"fit\\":\\"%s\\",[\s\S]{0,400}?camera_geometry::kFullFit,/);
assert.match(popup, /lv_obj_set_size\(ctx->soft_full_image, LV_SIZE_CONTENT, LV_SIZE_CONTENT\);\s*lv_obj_center\(ctx->soft_full_image\);/,
  'the frame centred on black at its own size');

// The popup: the camera tile is no longer left out, the S3 keeps its
// internal draw band, its full screen is LVGL on black.
assert.doesNotMatch(registry, /#if !defined\(DEVICE_ESP32_S3_RGB_480\)\s*\{\s*TILE_CAMERA/);
assert.match(popup, /constexpr bool kLargeDrawBuffer = false;/);
const softEnter = popup.slice(popup.indexOf('static void enter_soft_full_screen('), popup.indexOf('static void leave_soft_full_screen('));
assert.ok(softEnter.indexOf('lv_image_set_src(ctx->image, nullptr);') < softEnter.indexOf('camera_stream_stop();'),
  'LVGL lets go of the popup frame before the stream frees it');
assert.match(softEnter, /ctx->full_width = camera_geometry::kSoftFullWidth;\s*ctx->full_height = camera_geometry::kSoftFullHeight;/,
  'the 480 x 480 answer of the Bridge is checked against the full screen (b325 refused it)');
assert.match(softEnter, /mqttPublishCameraFullScreenOpen\(ctx->entity_id\.c_str\(\), camera_geometry::kFps,\s*camera_geometry::kSoftFullWidth,\s*camera_geometry::kSoftFullHeight, 0\);/);
const softLeave = popup.slice(popup.indexOf('static void leave_soft_full_screen('), popup.indexOf('static void leave_full_screen('));
assert.ok(softLeave.indexOf('lv_image_set_src(ctx->soft_full_image, nullptr);') < softLeave.indexOf('camera_stream_stop();'));
assert.match(popup, /if \(g_camera_popup->full\) \{\s*camera_stream_process_ui\(g_camera_popup->soft_full_image, nullptr\);/);

// A saved tile is declared to the Bridge even without MQTT routes: a new
// camera tile was "unknown_camera" until a restart (S3 b325).
const tileSave = read('src/web/server/handlers/web_admin_tiles.cpp');
assert.match(tileSave, /Bridge routes unchanged \(no rebuild for style\/layout\)"\);\s*\}[\s\S]{0,300}?entity_search::scheduleTilesReport\(\);/);

console.log('Camera on the S3: software decode, LVGL frames, whole-screen full screen');
