// Waveshare ESP32-S3-Touch-LCD-7B (7 inch 1024 x 600 RGB panel, PR #198): its
// profile, the panel wiring and timing the contributor confirmed on the board,
// and the CH32V003 helper MCU that dims the backlight and keeps the USB port.
// Its driver is the Waveshare S3 7-inch's (test-waveshare-s3-lcd7-display.mjs)
// apart from that chip, the size and the microSD slot.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');

function read(relativePath) {
  return fs.readFileSync(path.join(repoRoot, relativePath), 'utf8')
    .replace(/\r\n?/g, '\n');
}

function requireMarker(source, marker, label) {
  if (!source.includes(marker)) {
    throw new Error(`${label} is missing: ${marker}`);
  }
}

const header = read(
  'src/devices/waveshare_s3_touch_lcd_7b/device_waveshare_s3_touch_lcd_7b.h');
const port = read(
  'src/devices/waveshare_s3_touch_lcd_7b/waveshare_lcd_port.h');
const driver = read(
  'src/devices/waveshare_s3_touch_lcd_7b/device_waveshare_s3_touch_lcd_7b.cpp');
const hardwareIo = read(
  'src/devices/waveshare_s3_touch_lcd_7b/hardware_io_profile.h');
const select = read('src/devices/device_select.h');

// 1. The manual build keeps its default.
const manualSelection = select.split('#if !defined(HOMETILES_CI_TARGET)\n')[1].split('#endif')[0];
assert.deepEqual(
  [...manualSelection.matchAll(/^#define (DEVICE_\w+)$/gm)].map((match) => match[1]),
  ['DEVICE_WAVESHARE_4B'],
  'Adding S3 LCD-7B must preserve the existing manual-build default',
);

// 2. The 1024x600 layout class, not the 480 one.
const layout1024Block = select.split('#if defined(DEVICE_LAYOUT_TEST_1024X600)')[1].split('#endif')[0];
assert.match(layout1024Block, /defined\(DEVICE_WAVESHARE_S3_TOUCH_LCD_7B\)/,
  'Waveshare S3 LCD-7B must use the 1024x600 layout class');

// 3. The profile. No battery is measured on this board.
for (const marker of [
  'namespace DeviceWaveshareS3TouchLCD7B',
  '"waveshare_s3_touch_lcd_7b"',
  '"Waveshare ESP32-S3-Touch-LCD-7B"',
  '    1024,\n    600,',
  'Device::RotationStepMode::QuarterTurns,\n    0,\n    2,',
  'Device::Capabilities{false, false, false, false, false, false}',
]) {
  requireMarker(header, marker, 'Waveshare S3 LCD-7B device profile');
}

// 4. The RGB pins and the 1024x600 timing.
for (const marker of [
  '#define EXAMPLE_LCD_WIDTH                       (1024)',
  '#define EXAMPLE_LCD_HEIGHT                      (600)',
  '#define EXAMPLE_LCD_RGB_IO_VSYNC           (3)',
  '#define EXAMPLE_LCD_RGB_IO_HSYNC           (46)',
  '#define EXAMPLE_LCD_RGB_IO_DE              (5)',
  '#define EXAMPLE_LCD_RGB_IO_PCLK            (7)',
  '#define EXAMPLE_LCD_RGB_IO_DATA0           (14)',
  '#define EXAMPLE_LCD_RGB_IO_DATA15          (40)',
]) {
  requireMarker(port, marker, 'Waveshare S3 LCD-7B RGB port definitions');
}

// 5. The CH32V003 instead of the CH422G, and USB_SEL stays low.
assert.doesNotMatch(driver, /kCh422g/,
  'Waveshare S3 LCD-7B must use CH32V003 instead of CH422G');
for (const marker of [
  'kCh32Address = 0x24',
  'kCh32RegDirection = 0x02',
  'kCh32RegOutput = 0x03',
  'kCh32RegPwm = 0x05',
  'kCh32PinTouchReset = 1 << 1',
  'kCh32PinLcdReset   = 1 << 3',
  'kCh32PinLcdVddEn   = 1 << 6',
  'writeCh32Reg(kCh32RegPwm, pwm)',
]) {
  requireMarker(driver, marker, 'Waveshare S3 LCD-7B CH32V003 contract');
}

// 6. No pin is offered as hardware I/O.
requireMarker(hardwareIo, 'kHardwareIoProfile{}', 'Hardware I/O profile');
if (/\{\s*\d+\s*,/.test(hardwareIo)) {
  throw new Error('Reserved Waveshare S3 LCD-7B pins must not be exposed as I/O');
}


assert.match(port, /#define EXAMPLE_LCD_RGB_TIMING_FREQ_HZ\s+\(21 \* 1000 \* 1000\)/);
const idle = driver.match(/kCh32OutputsIdle =([^;]+);/)[1];
assert.doesNotMatch(idle, /1 << 5|UsbSel/, 'the USB port stays connected');
for (const pin of ['TouchReset', 'BacklightEn', 'LcdReset', 'SdCs', 'LcdVddEn']) assert.ok(idle.includes(`kCh32Pin${pin}`), pin);

// 7. What the driver shares with the 800x480 board stays the same code.
const sister = read('src/devices/waveshare_s3_touch_lcd_7/device_waveshare_s3_touch_lcd_7.cpp');
const shared = (source) => {
  const at = source.indexOf('  class WaveshareS3Lcd7AtomicDisplay');
  const from = at >= 0 ? at : source.indexOf('class WaveshareS3Lcd7AtomicDisplay');
  assert.ok(from > 0, 'the display class');
  return source.slice(from, source.indexOf('static WaveshareS3Lcd7AtomicDisplay* g_gfx', from));
};
assert.equal(shared(driver), shared(sister), 'one display class, two sizes');
for (const name of ['pushRotatedPortrait', 'pushRotatedLandscape180', 'displaySetUpright', 'storageWriteBegin', 'storageWriteEnd', 'getTouch']) {
  const body = (source) => {
    const at = source.search(new RegExp(`^    (?:static )?(?:void|bool) ${name}\\(`, 'm'));
    assert.ok(at > 0, name);
    return source.slice(at, source.indexOf('\n    }\n', at)).replace(/\/\/[^\n]*/g, '').replaceAll('LCD-7B]', 'LCD-7]')
      .replaceAll('599', '479').replaceAll('1023', '799');
  };
  assert.equal(body(driver), body(sister), name);
}
// An upright layout is 600 wide and 1024 high.
assert.match(driver, /logical_w = g_upright \? EXAMPLE_LCD_HEIGHT : EXAMPLE_LCD_WIDTH;\n\s*const int32_t logical_h = g_upright \? EXAMPLE_LCD_WIDTH : EXAMPLE_LCD_HEIGHT;/);

console.log('Waveshare ESP32-S3-Touch-LCD-7B profile contract: PASS');
