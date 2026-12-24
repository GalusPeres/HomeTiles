// Issue #148: on a JC1060P470C (P4 rev1.x) touches landed lower than the
// element and the lower half did not react. The GT911 reports raw points in
// the range of its own stored configuration (0x8048); the driver took them as
// panel pixels. All three revisions read that range, log it once and scale to
// the panel when it differs, as ESPHome does. A range matching the panel keeps
// the raw points. The V3, the same panel with a newer P4, came without it.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const body = (source, signature) => {
  const start = source.indexOf(signature);
  assert.ok(start >= 0, `${signature} exists`);
  return source.slice(start, source.indexOf('\n}\n', start));
};

for (const [dir, tag] of [['guition_jc1060p470c', 'Guition JC1060P470C'],
                          ['guition_jc1060p470c_v2', 'Guition JC1060P470C V2'],
                          ['guition_jc1060p470c_v3', 'Guition JC1060P470C V3']]) {
  const driver = read(`src/devices/${dir}/vendor/gt911.cpp`);
  assert.match(driver, /#define ESP_LCD_TOUCH_GT911_RESOLUTION_REG\s+\(0x8048\)/);

  const scale = body(driver, 'static uint16_t gt911_to_panel(uint16_t raw, uint16_t res, uint16_t panel)');
  assert.match(scale, /if \(res == 0 \|\| panel == 0 \|\| res == panel\) \{\s*return raw;/, `${dir}: a matching range keeps the raw points`);
  assert.match(scale, /\(static_cast<uint32_t>\(raw\) \* panel\) \/ res/);
  assert.match(scale, /scaled >= panel \? panel - 1 : scaled/, `${dir}: never past the panel's last pixel`);

  const readData = body(driver, 'static esp_err_t esp_lcd_touch_gt911_read_data(esp_lcd_touch_handle_t tp)\n{');
  assert.match(readData, /coords\[i\]\.x = gt911_to_panel\([\s\S]*?s_gt911_x_res, tp->config\.x_max\);/);
  assert.match(readData, /coords\[i\]\.y = gt911_to_panel\([\s\S]*?s_gt911_y_res, tp->config\.y_max\);/);

  const readCfg = body(driver, 'static esp_err_t touch_gt911_read_cfg(esp_lcd_touch_handle_t tp)\n{');
  assert.match(readCfg, /touch_gt911_i2c_read\(tp, ESP_LCD_TOUCH_GT911_RESOLUTION_REG, res, sizeof\(res\)\)/);
  assert.match(readCfg, /x_res = static_cast<uint16_t>\(res\[0\] \| \(res\[1\] << 8\)\)/, `${dir}: low byte first`);
  assert.match(readCfg, /y_res = static_cast<uint16_t>\(res\[2\] \| \(res\[3\] << 8\)\)/);
  assert.match(readCfg, /plausible && \(x_res != tp->config\.x_max \|\| y_res != tp->config\.y_max\)/);
  assert.ok(readCfg.includes(`[Device/${tag}] Touch resolution %ux%u, panel %ux%u%s`), `${dir}: one English log line at start`);
}

console.log('JC1060 V1/V2/V3 touch: GT911 stored resolution read and scaled to the panel');
