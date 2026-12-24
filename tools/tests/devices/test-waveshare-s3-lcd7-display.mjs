// The Waveshare ESP32-S3-Touch-LCD-7 uses an 800x480 RGB panel. Data is
// launched on the falling PCLK edge and the bounce buffer spans 20 lines.
// The display lifecycle is taken from the proven ESP32-S3 RGB profiles; see
// the assertions below.
//
// The profile drives esp_lcd directly. ESP32_Display_Panel must not return:
// it depends on ESP32_IO_Expander, whose port sources link the legacy I2C
// driver and abort at boot because the touch bus uses the new driver.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const repoRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');

function read(relativePath) {
  return fs.readFileSync(path.join(repoRoot, relativePath), 'utf8').replace(/\r\n/g, '\n');
}

const port = read('src/devices/waveshare_s3_touch_lcd_7/waveshare_lcd_port.h');
const device = read(
  'src/devices/waveshare_s3_touch_lcd_7/device_waveshare_s3_touch_lcd_7.cpp');
// Comments must not defeat the configuration checks (or hide a library return).
const deviceCode = device.replace(/\/\/[^\n]*/g, '');

assert.match(
  port,
  /#define EXAMPLE_LCD_RGB_BOUNCE_BUFFER_SIZE\s+\(EXAMPLE_LCD_WIDTH \* 20\)/,
  'The bounce buffer must span 20 lines for the GDMA refill budget',
);
// The CPU refills the bounce buffers from PSRAM in an interrupt, and the
// driver restarts its DMA in every vertical blank. Both have to be done in
// time while the camera or a page change keeps the PSRAM busy: with the
// vendor's 16 MHz and 4/8/8 a buffer lasted 1.0 ms and the restart had 0.4 ms,
// and frames sat some lines too low (v0.9.11b6). Another project measured the
// interrupt about 1 ms late under such a load.
const timing = name => {
  const value = port.match(new RegExp(`#define EXAMPLE_LCD_RGB_TIMING_${name}\\s+\\((\\d+)\\)`));
  assert.ok(value, `${name} is set`);
  return Number(value[1]);
};
const pclkMhz = Number(port.match(
  /#define EXAMPLE_LCD_RGB_TIMING_FREQ_HZ\s+\((\d+) \* 1000 \* 1000\)/)?.[1]);
const bounceLines = 20;
const lineUs = (800 + timing('HPW') + timing('HBP') + timing('HFP')) / pclkMhz;
const frameLines = 480 + timing('VPW') + timing('VBP') + timing('VFP');
assert.ok(bounceLines * lineUs > 1150, 'a bounce buffer lasts longer than the interrupt runs late');
assert.ok(timing('VBP') * lineUs > 900, 'the restart in the vertical blank is done before the first visible line');
// The panel needs a line rate above about 15 kHz (ST7262) and 30 frames.
assert.ok(1000 / lineUs > 16.5, `line rate ${(1000 / lineUs).toFixed(1)} kHz`);
assert.ok(1e6 / (lineUs * frameLines) > 30, 'the panel keeps its lock above 30 frames a second');
assert.equal((480 / bounceLines) % 2, 0, 'the driver needs an even number of bounce buffers per frame');

// The panel latches on the rising edge; the peripheral must launch data on
// the falling edge. The remaining RGB timing flags stay at their idle levels.
assert.match(
  deviceCode,
  /config\.timings\.flags\.pclk_active_neg = 1;/,
  'pclk_active_neg must be enabled for the ST7262/EK9716 panel',
);
for (const flag of ['hsync_idle_low', 'vsync_idle_low', 'de_idle_high', 'pclk_idle_high']) {
  assert.match(
    deviceCode,
    new RegExp(`config\\.timings\\.flags\\.${flag} = 0;`),
    `${flag} must stay at the vendor level`,
  );
}
assert.match(
  deviceCode,
  /config\.bounce_buffer_size_px = EXAMPLE_LCD_RGB_BOUNCE_BUFFER_SIZE;/,
  'The bounce buffer size must be set before esp_lcd_new_rgb_panel()',
);
// The display lifecycle is the one of the proven ESP32-S3 RGB profiles
// (Guition ESP32-4848S040, Waveshare S3 4/4B): two framebuffers, normal
// updates into the visible one, full-screen changes as an atomic frame into
// the hidden one, one explicit driver restart after every flash write behind
// a dark backlight. The VSYNC interrupt is the difference: those profiles
// mask it, this one runs with a bounce buffer and has to keep it.
const reference = fs.readFileSync(
  path.join(repoRoot, 'src/devices/waveshare_s3_touch_lcd_4b/device_waveshare_s3_touch_lcd_4b.cpp'),
  'utf8').replaceAll('\r\n', '\n');
const methodBody = (source, name) => {
  const start = source.indexOf(`  ${name}(`) >= 0 ? source.indexOf(`  ${name}(`) : source.indexOf(` ${name}(`);
  assert.ok(start >= 0, `${name} exists`);
  const open = source.indexOf('{', start);
  let depth = 0;
  for (let i = open; i < source.length; i += 1) {
    if (source[i] === '{') depth += 1;
    if (source[i] === '}' && --depth === 0) {
      return source.slice(open, i + 1).replace(/#if HOMETILES_WAVESHARE_S3_DIAGNOSTICS_ACTIVE\n[\s\S]*?#endif\n/g, '')
        .replace(/\/\/[^\n]*/g, '').replace(/\s+/g, ' ');
    }
  }
  throw new Error(`${name} has no body`);
};
// The lifecycle methods are the reference code, not a re-implementation.
for (const name of ['bool beginAtomicFrame', 'bool commitAtomicFrame', 'void service',
  'bool canonicalizeForStorage']) {
  assert.equal(methodBody(device, name).replaceAll('WaveshareS3Lcd7AtomicDisplay', 'WaveshareAtomicRgbDisplay'),
    methodBody(reference, name), `${name} matches the Waveshare S3 4B profile`);
}
assert.match(deviceCode, /config\.num_fbs = 2;/);
assert.match(deviceCode, /config\.flags\.double_fb = true;/);
assert.match(deviceCode, /esp_err_t err = esp_lcd_new_rgb_panel\(&config, &panel_handle_\);/);
// With a bounce buffer the driver's place in the frame is software state
// that only its restart in the VSYNC interrupt puts back after a lost EOF
// interrupt; a masked interrupt left the picture offset and wrapped (b854).
assert.match(deviceCode, /config\.bounce_buffer_size_px = EXAMPLE_LCD_RGB_BOUNCE_BUFFER_SIZE;/);
assert.doesNotMatch(deviceCode, /lcd_ll_enable_interrupt\(/,
  'the VSYNC interrupt of a bounce-buffer panel is never masked');
assert.doesNotMatch(deviceCode, /maskVsyncInterrupt|enableVsyncInterruptOneShot/);
assert.match(methodBody(device, 'esp_err_t restartAfterStorage'),
  /esp_lcd_rgb_panel_restart\(panel_handle_\);[\s\S]*?restart_vsync_seen_[\s\S]*?waitForFrameCompletions\(/);
assert.match(methodBody(device, 'static bool IRAM_ATTR onVsync'),
  /restart_one_shot_armed_ = false; self->restart_eof_baseline_ = self->frame_complete_count_; self->restart_vsync_seen_ = true;/);
// Test builds print how late the refills are, releases measure nothing. The
// VSYNC is noted on every frame, not only on the restart after a flash write.
assert.match(device,
  /#if defined\(HOMETILES_TEST_BUILD\) \|\| defined\(HOMETILES_TEST_BETA\)\n#define HT7_REFILL_TIMING 1\n#else\n#define HT7_REFILL_TIMING 0\n#endif/);
assert.match(methodBody(device, 'static bool IRAM_ATTR onVsync'),
  /#if HT7_REFILL_TIMING if \(self\) \{ noteVsync\([^;]*; \} #endif if \(!self \|\| !self->restart_one_shot_armed_\) return false;/);
for (const call of ['noteVsync(esp_timer', 'noteRefill(esp_timer', 'logRefillTiming();']) {
  const at = deviceCode.indexOf(call);
  assert.ok(at > 0 && deviceCode.lastIndexOf('#if HT7_REFILL_TIMING', at) > deviceCode.lastIndexOf('#endif', at),
    `${call} runs in test builds only`);
}
// The profiles that mask the interrupt scan the framebuffer directly.
assert.match(reference, /#define HOMETILES_WAVESHARE_S3_RGB_BOUNCE_ROWS 0/);
// LVGL's partial copies go into the framebuffer the class currently draws to;
// the driver is only called to switch whole framebuffers.
assert.doesNotMatch(deviceCode, /esp_lcd_panel_draw_bitmap\(\s*g_panel/);
// The quarter turns by row or by strip and the panel's own orientation, and
// upside down in place (test-turned-rgb-boards.mjs).
assert.equal((deviceCode.match(/g_gfx->writeRect\(/g) ?? []).length, 3);
assert.equal((deviceCode.match(/g_gfx->writeTurned\(/g) ?? []).length, 1);
assert.match(deviceCode, /bool displayBeginAtomicFrame\(const char\* reason\)\s*\{\s*return g_display_ready && g_gfx && g_gfx->beginAtomicFrame\(reason\);/);
assert.match(deviceCode, /void displayWaitDisplay\(\)\s*\{\s*if \(g_display_ready && g_gfx\) \{\s*g_gfx->commitAtomicFrame\(\);/);
assert.match(deviceCode, /void update\(\)\s*\{\s*if \(g_gfx\) \{\s*g_gfx->service\(\);/);
// A flash write: dark backlight, picture to framebuffer 0, restart afterwards.
assert.match(deviceCode,
  /void storageWriteBegin\(\)[\s\S]*?applyBacklight\(false\);[\s\S]*?g_gfx->canonicalizeForStorage\(\)/);
assert.match(deviceCode,
  /void storageWriteEnd\(\)[\s\S]*?g_gfx->restartAfterStorage\(restart_wait_ms\)[\s\S]*?applyBacklight\(true\);/);
// The backlight is CH422G EXIO2, on/off only; sleep and wake use it.
assert.match(deviceCode, /kCh422gPinBacklight = 1 << 2;/);
assert.match(deviceCode, /void displaySleep\(\)\s*\{\s*applyBacklight\(false\);/);
assert.match(deviceCode, /void displayWake\(\)\s*\{\s*applyBacklight\(g_brightness != 0\);/);
// The board shares the S3 memory, storage and OTA handling of the group.
assert.match(fs.readFileSync(path.join(repoRoot, 'src/devices/device_select.h'), 'utf8'),
  /defined\(DEVICE_BTT_PANDA_TOUCH\) \|\| \\\r?\n\s+defined\(DEVICE_WAVESHARE_S3_TOUCH_LCD_7\) \|\| \\\r?\n\s+defined\(DEVICE_WAVESHARE_S3_TOUCH_LCD_7B\)\r?\n#define DEVICE_ESP32_S3_RGB_480/);

assert.doesNotMatch(port, /esp_display_panel|esp_panel::/);
assert.doesNotMatch(deviceCode, /esp_display_panel|esp_panel::|LCD\*|BusRGB/);
const sketch = read('sketch.yaml');
const profile = sketch.match(
  /^  waveshare_s3_touch_lcd_7:\n([\s\S]*?)(?=\n  [a-z][a-z0-9_]*:\n)/m,
);
assert.ok(profile, 'the Waveshare S3 7" profile is present in sketch.yaml');
assert.doesNotMatch(
  profile[1],
  /ESP32_Display_Panel|ESP32_IO_Expander|esp-lib-utils/,
  'the profile must not depend on the display panel or I2C expander libraries',
);

// Every sketch .cpp compiles for every profile; the S3-only headers must sit
// behind the board's define (b849: the P4 builds failed on Arduino_GFX_Library.h).
const firstInclude = device.indexOf('#include <');
const guard = device.indexOf('#if defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7)');
assert.ok(guard > 0 && guard < firstInclude, 'the board guard comes before the first system header');
assert.match(device, /#endif  \/\/ DEVICE_WAVESHARE_S3_TOUCH_LCD_7\n$/);

console.log('Waveshare ESP32-S3-Touch-LCD-7 display contract OK');
