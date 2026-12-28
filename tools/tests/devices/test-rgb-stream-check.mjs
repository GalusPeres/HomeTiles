// A Guition S3 went black and answered no touch any more while its Web Admin
// went on (user 2026-12-27): the panel's picture had stopped, and nobody
// looked. rgb_stream_check.h sees it, every S3 board starts its picture anew.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const ran = compileAndRun({
  label: 'S3 stream check',
  harness: String.raw`
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include "src/devices/common/rgb_stream_check.h"
#define CHECK(x) do { if (!(x)) { std::printf("FAILED line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)
struct Panel {
  RgbStreamCheck check;
  uint32_t now, frames = 7, part = 0, period = 24, revived = 0, last_ms = 0;
  bool stands = false, unsure = false, cures = true;
  explicit Panel(uint32_t at = 5000) : now(at) {}
  void pass(uint32_t ms, bool interrupts = true) {
    now += ms;
    if (!stands && interrupts) { part += ms; frames += part / period; part %= period; }
    if (!check.lost(frames, unsure, now)) return;
    ++revived;
    last_ms = now;
    if (cures) stands = unsure = false;
  }
  void run(uint32_t ms, uint32_t step = 5) { for (uint32_t t = 0; t < ms; t += step) pass(step); }
};
int main() {
  for (const uint32_t start : {5000u, 0xFFFFFF00u}) {   // millis() wraps
    for (const uint32_t period : {24u, 48u, 60u}) {     // the update check's slower clock too
      Panel panel(start);
      panel.period = period;
      panel.run(60000);
      // The loop held up for seconds, with the interrupts and without.
      for (const uint32_t held : {300u, 700u, 3000u, 20000u}) {
        panel.pass(held);
        panel.run(1000);
        panel.pass(held, false);
        panel.run(1000);
      }
      CHECK(!panel.revived);
      // It stops: going again within a second.
      const uint32_t stopped = panel.now;
      panel.stands = true;
      panel.run(3000);
      CHECK(panel.revived == 1 && panel.last_ms - stopped <= 700 && !panel.stands);
      panel.run(60000);
      CHECK(panel.revived == 1);
      // The driver never saw its restart: at once, frames or not.
      panel.unsure = true;
      panel.pass(5);
      CHECK(panel.revived == 2);
    }
  }
  // What does not help is not tried forever, and later it gets its tries again.
  Panel panel;
  panel.run(1000);
  panel.cures = false;
  panel.stands = true;
  panel.run(120000);
  CHECK(panel.revived == RgbStreamCheck::kMostTries);
  panel.stands = false;
  panel.run(61000);
  panel.cures = panel.stands = true;
  panel.run(2000);
  CHECK(panel.revived == RgbStreamCheck::kMostTries + 1u);
  std::printf("OK\n");
}
`,
});
if (ran !== null) assert.match(ran, /^OK$/m);

const read = file => readRepoFile(file).replace(/\r\n?/g, '\n');
// One place asks for all boards, once per loop pass.
const device = read('src/devices/device.cpp');
assert.match(device, /void update\(\) \{\s*DeviceImpl::update\(\);\s*#if S3_STORAGE_GUARD\s*service_panel_stream\(\);\s*#endif\s*\}/);
assert.match(device, /if \(!panel\.frames \|\| !panel\.revive\) return;/);
// Every board says how its picture starts anew. The square ones share a class.
const guard = device.match(/#if (.*)\n#define S3_STORAGE_GUARD 1/)[1];
assert.equal(guard, 'defined(DEVICE_ESP32_S3_RGB_480) || defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7_FAMILY)');
for (const file of ['src/devices/common/rgb_sliding_display.h',
  'src/devices/waveshare_s3_touch_lcd_7/device_waveshare_s3_touch_lcd_7.cpp',
  'src/devices/waveshare_s3_touch_lcd_7b/device_waveshare_s3_touch_lcd_7b.cpp',
  'src/devices/waveshare_s3_touch_lcd_5b/device_waveshare_s3_touch_lcd_5b.cpp',
  'src/devices/btt_panda_touch/device_btt_panda_touch.cpp']) {
  const source = read(file);
  assert.match(source, /panel\.revive = \[\] ?\{[\s\S]*?rgb_pause::offer\(panel\);/, file);
  assert.match(source, /rgb_stream::start_anew\(/, file);
}
// On the square boards the VSYNC interrupt has to be off again right after the
// start, and a stream that was stopped for a write counts as lost until the
// driver saw it start.
const shared = read('src/devices/common/rgb_sliding_display.h');
assert.match(shared, /start_anew\(panel_handle_\);\s*PERIPH_RCC_ATOMIC\(\) \{\s*lcd_ll_enable_interrupt\(&LCD_CAM, LCD_LL_EVENT_RGB, false\);/);
assert.match(shared, /void stopStream\(\) \{\s*endSlide\(true\);\s*watch_\.stop\(\);\s*stream_stopped_ = true;/);
assert.match(shared, /void streamRestarted\(\) \{[^}]*stream_stopped_ = false;\s*\}/);
assert.match(read('src/devices/common/rgb_stream_start.h'), /let_go\(\);\s*esp_err_t err = esp_lcd_panel_reset\(panel\);\s*if \(err == ESP_OK\) err = esp_lcd_panel_init\(panel\);/);
console.log('S3 panels: a picture that stops is started anew within a second: PASS');
