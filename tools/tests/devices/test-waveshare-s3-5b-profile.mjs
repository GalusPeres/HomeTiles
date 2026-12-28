// Waveshare ESP32-S3-Touch-LCD-5B (5 inch 1024 x 600 RGB panel): its profile,
// the panel wiring and timing, and the two camera popup frames its PSRAM allows.
// Its driver is the Waveshare S3 7-inch's apart from the size and the grid.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { getBuildProfile } from '../../device-catalog.js';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n?/g, '\n');
const dir = 'src/devices/waveshare_s3_touch_lcd_5b';
const sisterDir = 'src/devices/waveshare_s3_touch_lcd_7';

const key = 'waveshare_s3_touch_lcd_5b';
const profile = getBuildProfile(key);
assert.equal(profile.define, 'DEVICE_WAVESHARE_S3_TOUCH_LCD_5B');
assert.equal(profile.metadataDeviceKey, key);
assert.equal(profile.chipFamily, 'ESP32-S3');
assert.equal(profile.flashSize, 16 * 1024 * 1024);
assert.equal(profile.installer.status, 'validation-pending');

const header = read(`${dir}/device_${key}.h`);
assert.match(header, /1024,\s*600,/);

const port = read(`${dir}/waveshare_lcd_port.h`);
for (const [name, value] of [['WIDTH', 1024], ['HEIGHT', 600]]) {
  assert.match(port, new RegExp(`#define EXAMPLE_LCD_${name}\\s+\\(${value}\\)`));
}
assert.match(port, /#define EXAMPLE_LCD_RGB_TIMING_FREQ_HZ\s+\(16 \* 1000 \* 1000\)/);
for (const number of [30, 145, 170, 23, 12]) assert.ok(port.includes(`(${number})`), `timing ${number}`);
const sisterPort = read(`${sisterDir}/waveshare_lcd_port.h`);
const pins = (source) => source.match(/#define EXAMPLE_\w*(?:IO|PIN)\w*\s+\(?-?\w+\)?/g);
assert.deepEqual(pins(port), pins(sisterPort), 'wired like the 7-inch');

const driver = read(`${dir}/device_${key}.cpp`);
assert.match(driver, /logical_w = g_upright \? EXAMPLE_LCD_HEIGHT : EXAMPLE_LCD_WIDTH;/);
assert.match(read(`${dir}/hardware_io_profile.h`), /kHardwareIoProfile\{\}/);

// The popup's third frame would leave no PSRAM for the JPEG input buffer.
const stream = read('src/video/camera_stream.cpp');
assert.match(stream,
  /#if defined\(DEVICE_WAVESHARE_S3_TOUCH_LCD_5B\)\n(?:\/\/[^\n]*\n)*constexpr uint8_t kFrameBufferCount = 2;\n#else\nconstexpr uint8_t kFrameBufferCount = 3;/);
assert.match(stream,
  /#if defined\(DEVICE_WAVESHARE_S3_TOUCH_LCD_5B\)\n(?:\/\/[^\n]*\n)*constexpr size_t kMaxJpegBytes = 128U \* 1024U;\n#else\nconstexpr size_t kMaxJpegBytes = 256U \* 1024U;/);
// With two, a Ready frame stays until the UI loop has shown it.
assert.match(stream, /if \(selected < 0 && kFrameBufferCount > 2\) \{/);

console.log('Waveshare ESP32-S3-Touch-LCD-5B profile contract: PASS');
