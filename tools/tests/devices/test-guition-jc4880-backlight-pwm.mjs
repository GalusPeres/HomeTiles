// Issue #168: the Guition JC4880P443 whined audibly whenever the brightness
// was between 0 and 100 %. Its backlight is an MP3202 boost driver dimmed
// through the EN pin at 5 kHz; the MP3202DJ-LF-Z-MS datasheet asks for an
// unfiltered 20 kHz to 1 MHz PWM there. The panel now runs 20 kHz at 10 bit,
// like the other Guition P4 boards. One driver file serves both JC4880 images
// (pre-v3 and rev3).
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (relativePath) =>
  fs.readFileSync(path.join(root, relativePath), 'utf8').replaceAll('\r\n', '\n');

const driver = read(
  'src/devices/guition_jc4880p443_portrait/device_guition_jc4880p443_portrait.cpp');

const frequencyMatch = driver.match(/constexpr uint32_t kBacklightFreq = (\d+);/);
assert.ok(frequencyMatch, 'The JC4880 backlight PWM frequency must be a named constant');
const frequency = Number(frequencyMatch[1]);

const bitsMatch = driver.match(/constexpr ledc_timer_bit_t kBacklightBits = LEDC_TIMER_(\d+)_BIT;/);
assert.ok(bitsMatch, 'The JC4880 backlight PWM resolution must be a named constant');
const bits = Number(bitsMatch[1]);

// MP3202DJ EN dimming range: 20 kHz to 1 MHz (above the audible band).
assert.ok(frequency >= 20000,
          `JC4880 backlight PWM ${frequency} Hz is audible (issue #168); use at least 20 kHz`);
assert.ok(frequency <= 1000000,
          `JC4880 backlight PWM ${frequency} Hz is above the MP3202 EN dimming range`);

// The LEDC timer must reach that rate at this resolution (80 MHz source clock).
assert.ok(frequency * 2 ** bits <= 80000000,
          `${frequency} Hz at ${bits} bit exceeds the 80 MHz LEDC clock`);

// The duty math and the timer use the same 10-bit range.
assert.equal(bits, 10, 'The JC4880 duty math assumes a 10-bit backlight timer');
assert.ok(driver.includes('constexpr uint32_t kMaxDuty = (1u << 10) - 1u;'),
          'The JC4880 maximum duty must match the 10-bit timer');
assert.ok(driver.includes('timer_cfg.freq_hz = kBacklightFreq;'),
          'The backlight timer must use the named frequency');
assert.ok(driver.includes('timer_cfg.duty_resolution = kBacklightBits;'),
          'The backlight timer must use the named resolution');

console.log(`JC4880 backlight PWM: ${frequency} Hz at ${bits} bit`);
