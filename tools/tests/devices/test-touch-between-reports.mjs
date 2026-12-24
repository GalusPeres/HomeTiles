// A touch chip has a new point only now and then, and a dragged control asks
// more often (every 4 ms, src/ui/shared/drag_frames.cpp). Between two reports
// the finger is where it was. The Waveshare 4B's driver forgot its points with
// every reading and said "lifted" in between: a slider let go and the one next
// to it took over (user 2026-12-24, 4B b43: "massive Slider-Probleme"). Every
// copy of the GT911 driver runs here against a chip that reports every 5 to
// 20 ms, asked every 1 to 16 ms. Drivers with their own reading must hold the
// point too.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {repoRoot} from '../../lib/admin-source.mjs';

const devices = path.join(repoRoot, 'src/devices');
const walk = (dir) => fs.readdirSync(dir, {withFileTypes: true}).flatMap((entry) =>
  entry.isDirectory() ? walk(path.join(dir, entry.name)) : [path.join(dir, entry.name)]);
const read = (file) => fs.readFileSync(file, 'utf8').replace(/\r\n/g, '\n');
const files = walk(devices).filter((file) => file.endsWith('.cpp'));
const definition = (text, start, file) => {
  const at = [...text.matchAll(start)].map((match) => match.index).pop();
  assert.ok(at !== undefined, file);
  return text.slice(at, text.indexOf('\n}\n', at) + 3);
};

const copies = files.filter((file) => path.basename(file) === 'gt911.cpp');
assert.ok(copies.length >= 14, String(copies.length));
const name = (file) => path.relative(devices, file).split(path.sep)[0];
const parts = copies.map((file) => {
  const text = read(file);
  return `namespace ${name(file)} {
${definition(text, /static esp_err_t esp_lcd_touch_gt911_read_data\(esp_lcd_touch_handle_t tp\)\s*\{/g, file)}
${definition(text, /static bool esp_lcd_touch_gt911_get_xy\([^;{]*\)\s*\{/g, file)}
}`;
}).join('\n');
const out = compileAndRun({
  label: 'touch between reports',
  harness: String.raw`
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#define ESP_LCD_TOUCH_MAX_POINTS 5
#define ESP_LCD_TOUCH_MAX_BUTTONS 1
#define ESP_GT911_TOUCH_MAX_BUTTONS 4
#define ESP_LCD_TOUCH_GT911_READ_KEY_REG 0x8093
#define ESP_LCD_TOUCH_GT911_READ_XY_REG 0x814E
#define TAG "t"
#define ESP_RETURN_ON_ERROR(err, tag, text) do { if (err) return err; } while (0)
#define portENTER_CRITICAL(lock) (void)(lock)
#define portEXIT_CRITICAL(lock) (void)(lock)
using esp_err_t = int;
constexpr int ESP_OK = 0;
struct esp_lcd_touch_s {
  struct { uint8_t points; struct { uint8_t track_id; uint16_t x, y, strength; } coords[5]; uint8_t buttons; struct { uint8_t status; } button[1]; int lock; } data;
  struct { uint16_t x_max = 720, y_max = 720; } config;
};
uint16_t s_gt911_x_res = 720, s_gt911_y_res = 720;
uint16_t gt911_to_panel(uint16_t raw, uint16_t, uint16_t) { return raw; }
using esp_lcd_touch_handle_t = esp_lcd_touch_s*;
// The chip: a report now and then, until it is read and cleared.
uint8_t status = 0, point[8] = {};
esp_err_t touch_gt911_i2c_read(esp_lcd_touch_handle_t, uint16_t reg, uint8_t* data, uint8_t len) {
  if (reg == ESP_LCD_TOUCH_GT911_READ_XY_REG) { assert(len == 1); data[0] = status; }
  else { assert(len <= 8); std::memcpy(data, point, len); }
  return ESP_OK;
}
esp_err_t touch_gt911_i2c_write(esp_lcd_touch_handle_t, uint16_t, uint8_t) { status = 0; return ESP_OK; }
#pragma clang diagnostic ignored "-Wunused-function"
${parts}
using Read = esp_err_t (*)(esp_lcd_touch_handle_t);
using Get = bool (*)(esp_lcd_touch_handle_t, uint16_t*, uint16_t*, uint16_t*, uint8_t*, uint8_t);
int check(const char* board, Read read, Get get) {
  for (int reports = 5; reports <= 20; ++reports) for (int asks = 1; asks <= 16; ++asks) {
    esp_lcd_touch_s tp{};
    status = 0;
    bool seen = false; int gone_at = -1;
    for (int ms = 1; ms <= 700; ++ms) {
      const bool down = ms <= 500;
      if (ms % reports == 0) {
        status = static_cast<uint8_t>(0x80 | (down ? 1 : 0));
        point[0] = 0; point[1] = static_cast<uint8_t>(ms & 0xFF); point[2] = static_cast<uint8_t>(ms >> 8); point[3] = 100; point[4] = 0;
      }
      if (ms % asks) continue;
      uint16_t x[1] = {}, y[1] = {}, strength[1] = {}; uint8_t count = 0;
      read(&tp);
      const bool touched = get(&tp, x, y, strength, &count, 1) && count > 0;
      if (touched) { seen = true; if (!down && ms > 500 + reports + asks) { std::printf("%s: a report every %d ms, asked every %d: the lift is not seen at %d\n", board, reports, asks, ms); return 1; } }
      else if (seen && ms <= 500) { std::printf("%s: a report every %d ms, asked every %d: lifted at %d ms\n", board, reports, asks, ms); return 1; }
      else if (seen && gone_at < 0) gone_at = ms;
    }
    if (!seen || gone_at < 0) { std::printf("%s: never seen\n", board); return 1; }
  }
  return 0;
}
int main() {
  int bad = 0;
${copies.map((file) => `  bad += check("${name(file)}", ${name(file)}::esp_lcd_touch_gt911_read_data, ${name(file)}::esp_lcd_touch_gt911_get_xy);`).join('\n')}
  if (bad) return 1;
  std::puts("OK");
}
`,
});
if (out !== null) assert.equal(out.trim(), 'OK');

// Drivers that read their chip themselves hold the point between its reports;
// the Tab5's library does (M5GFX, Touch_GT911::getTouchRaw keeps its last data).
const own = files.filter((file) => /getTouch\(int16_t& x, int16_t& y\)\s*\{/.test(read(file)) && !read(file).includes('esp_lcd_touch_read_data(') && path.dirname(file) !== devices);
assert.ok(own.length >= 9, String(own.length));
for (const file of own) {
  if (name(file) === 'm5stacks_tab5') continue;
  const code = read(file);
  assert.match(code.slice(code.lastIndexOf('getTouch(int16_t& x, int16_t& y)')).slice(0, 4000), /g_touch_active/, `${name(file)} holds the finger between two reports`);
}
// Whatever a driver says: a dragged control keeps its finger for longer than
// any chip here takes for its next report.
assert.match(read(path.join(repoRoot, 'src/ui/shared/drag_frames.cpp')), /kLiftedUs = 40000;[\s\S]*bool may_be_down\(\) \{\s*return g_control && micros\(\) - g_seen_us < kLiftedUs;/);
console.log(`Touch between two reports: ${copies.length} GT911 drivers and ${own.length} of their own keep the finger, and see the lift with the chip's next report`);
