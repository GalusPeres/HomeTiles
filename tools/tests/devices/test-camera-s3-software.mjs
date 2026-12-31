// The ESP32-S3 panels show the camera too (user 2026-10-09): the same TCP
// stream as the P4, decoded in software (esp_new_jpeg since b850, tjpgd before).
// The popup's frames beside the camera task, drawn by LVGL; the full screen's, the
// whole picture with nothing cut, straight into the framebuffer as on the P4
// (test-s3-full-frames.mjs runs that part).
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
// The full screen's always in one call: a tick after each of 36 rows is lost.
assert.match(stream, /const bool whole_mcus = !always_whole && width % 8U == 0U && height % 8U == 0U;/);
assert.match(stream, /SoftJpegDecoder g_soft_decoder\(false\);\nSoftJpegDecoder g_full_decoder\(true\);/);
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
// Also once pages had followed the finger: 46 KB were left there (b61 log), and
// 4 of its 9.4 KB had no room at 34 with 47 KB free in the full screen (b1 log
// 2026-12-31, INTERNAL; about 3 KB of that cannot be used for DMA).
assert.ok(reserve >= guard + 6, 'the work memory never brings the stream near its own safety stop');
assert.ok(reserve + 9.4 <= 47 - 3, 'all of it has room in the full screen');
// What was opened outside comes in as soon as there is room for it.
assert.match(stream, /if \(handle && outside && millis\(\) - outside_since_ms >= kJpegHomeRetryMs\) \{\s*outside_since_ms = millis\(\);[^}]*?>= kJpegReserve \+ outside\) close\(\);\s*\}/);
assert.match(stream, /const size_t psram_before = g_jpeg_psram_bytes;\s*error = jpeg_dec_open\([\s\S]*?outside = g_jpeg_psram_bytes - psram_before;/);
assert.match(stream, /if \(heap_caps_get_free_size\(MALLOC_CAP_INTERNAL \| MALLOC_CAP_DMA\) >= kJpegReserve \+ size\) \{\s*memory = heap_caps_aligned_calloc\(aligned, 1, size, MALLOC_CAP_INTERNAL \| MALLOC_CAP_8BIT\);/);
assert.match(stream, /if \(!memory\) \{\s*memory = heap_caps_aligned_calloc\(aligned, 1, size, MALLOC_CAP_SPIRAM \| MALLOC_CAP_8BIT\);/);
const workflow = read('.github/workflows/firmware.yml');
const localBuild = read('tools/build-firmware-local.ps1');
assert.match(workflow, /lvgl-iram\.ld"\n[^\n]*\n[^\n]*\n\s*for jpeg_alloc in jpeg_calloc jpeg_calloc_inner jpeg_calloc_align jpeg_calloc_align_inner; do\n\s*elf_flags="\$\{elf_flags\} -Wl,--wrap=\$\{jpeg_alloc\}"/);
assert.match(localBuild, /if \(\$isNativeS3\) \{[\s\S]{0,400}?foreach \(\$jpegAlloc in @\('jpeg_calloc', 'jpeg_calloc_inner', 'jpeg_calloc_align', 'jpeg_calloc_align_inner'\)\) \{\s*\$elfFlags = "\$elfFlags -Wl,--wrap=\$jpegAlloc"/);
// The popup's frames exactly its size; the full screen's the whole picture
// without bars (Bridge fit "inside", b330: the bars were almost half of each
// 480 x 480 frame), any size within the panel's.
assert.match(stream, /const bool size_ok = width == g_frame_w && height == g_frame_h;/);
assert.match(stream, /decoder\.width > g_full_width \|\| decoder\.height > g_full_height/);
assert.match(stream, /g_images\[i\]\.header\.cf = LV_COLOR_FORMAT_RGB565;/, 'native RGB565: LVGL copies the frames unconverted');
// The full screen: the camera task queues the JPEG, the UI's loop on the other
// core decodes it. Beside the task it would share its core with the network.
assert.match(stream, /const bool full = g_full_mode;/);
assert.match(stream, /if \(!full && !g_picture_beside\.start\(/, 'no decoder task for frames the loop decodes');
assert.match(stream, /g_full_shown = full_screen;/);
const stop = stream.slice(stream.indexOf('void camera_stream_stop()'), stream.indexOf('bool active = false;', stream.indexOf('void camera_stream_stop()')));
assert.match(stop, /g_full_shown = false;[\s\S]*#if !CAMERA_STREAM_HW_JPEG\n  close_full_decoder\(\);\n#endif/, 'the loop\'s decoder is closed in the loop');
assert.match(stream, /lv_image_cache_drop\(&g_images\[ready\]\);\s*lv_image_header_cache_drop\(&g_images\[ready\]\);[\s\S]{0,300}?\} else \{\s*lv_image_set_src\(image, &g_images\[ready\]\);\s*lv_obj_invalidate\(image\);/,
  'a reused buffer with new pixels or a new size is drawn again, where it did not go to the panel itself (test-s3-camera-window.mjs)');
// b327: the other view's last frame showed while switching.
assert.match(stream, /#if !CAMERA_STREAM_DIRECT\n[^#]*take_frame = take_frame && !g_stop_requested;\n#endif\n  if \(take_frame\) \{/);

// The full screen's size is the panel's own on every S3: 800x480 and 1024x600
// got 480x270 as well until v0.9.13 (#188).
assert.match(geometry, /#if defined\(DEVICE_ESP32_S3_RGB_480\)[\s\S]*?kFps = 30;\s*inline constexpr uint8_t kFallbackFps = 20;/);
for (const source of [geometry, stream, popup]) assert.doesNotMatch(source, /kSoftFull|soft_full|soft_still/);
// b329's JPEG quality 5 looked no different and cost FPS: the Bridge's own.
assert.match(geometry, /#if defined\(DEVICE_ESP32_S3_RGB_480\)[\s\S]*?kJpegQuality = 0;[\s\S]*?kFullFit = "inside";[\s\S]*?#else[\s\S]*?kFullFit = "contain";/);
const mqttHandlers = read('src/network/mqtt/mqtt_handlers.cpp');
assert.match(mqttHandlers, /\\"fit\\":\\"%s\\",[\s\S]{0,400}?camera_geometry::kFullFit,/);
assert.doesNotMatch(mqttHandlers, /DEVICE_ESP32_S3_RGB_480\)\n  uint16_t width/, 'the other view has the panel\'s size and turn');

// The popup: the camera tile is no longer left out, the S3 keeps its
// internal draw band.
assert.doesNotMatch(registry, /#if !defined\(DEVICE_ESP32_S3_RGB_480\)\s*\{\s*TILE_CAMERA/);
assert.match(popup, /constexpr bool kLargeDrawBuffer = false;/);
// A saved tile is declared to the Bridge even without MQTT routes: a new
// camera tile was "unknown_camera" until a restart (S3 b325).
const tileSave = read('src/web/server/handlers/web_admin_tiles.cpp');
assert.match(tileSave, /Bridge routes unchanged \(no rebuild for style\/layout\)"\);\s*\}[\s\S]{0,300}?entity_search::scheduleTilesReport\(\);/);

// The line about a full screen's first pictures is in the test builds: the
// switch for them comes from firmware_version.h (b43 had none without it).
assert.match(stream, /#include "src\/core\/firmware\/firmware_version\.h"/);
assert.match(stream, /#if defined\(HOMETILES_BETA_BUILD\) \|\| defined\(HOMETILES_TEST_BUILD\)\n\/\/ When the first pictures/);

console.log('Camera on the S3: software decode, the popup through LVGL, the full screen into the framebuffer');
