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

// 1. Manuellen Standard-Build unverändert lassen
const manualSelection = select.split('#if !defined(HOMETILES_CI_TARGET)\n')[1].split('#endif')[0];
assert.deepEqual(
  [...manualSelection.matchAll(/^#define (DEVICE_\w+)$/gm)].map((match) => match[1]),
  ['DEVICE_WAVESHARE_4B'],
  'Adding S3 LCD-7B must preserve the existing manual-build default',
);

// 2. 1024x600 Layout-Klasse in device_select.h sicherstellen (nicht 480er-Klasse!)
const layout1024Block = select.split('#if defined(DEVICE_LAYOUT_TEST_1024X600)')[1].split('#endif')[0];
assert.match(layout1024Block, /defined\(DEVICE_WAVESHARE_S3_TOUCH_LCD_7B\)/,
  'Waveshare S3 LCD-7B must use the 1024x600 layout class');

// 3. Profil-Header prüfen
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

// 4. Exakte RGB-Pins & 1024x600-Timings in waveshare_lcd_port.h prüfen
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

// 5. CH32V003 Expander & USB_SEL-Schutz prüfen (kein CH422G!)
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

// 6. Hardware I/O Profil leer halten
requireMarker(hardwareIo, 'kHardwareIoProfile{}', 'Hardware I/O profile');
if (/\{\s*\d+\s*,/.test(hardwareIo)) {
  throw new Error('Reserved Waveshare S3 LCD-7B pins must not be exposed as I/O');
}

console.log('Waveshare ESP32-S3-Touch-LCD-7B profile contract: PASS');
