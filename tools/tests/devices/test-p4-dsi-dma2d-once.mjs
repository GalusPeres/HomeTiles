// ESP-IDF 6 switches DMA2D copies on at the created DPI panel
// (esp_lcd_dpi_panel_enable_dma2d) and refuses a second call for the same
// panel with ESP_ERR_INVALID_STATE. The Waveshare 5-inch's vendor driver made
// the call itself and the board driver again, so v0.9.11 stopped in
// BoardHAL::init (#199). Every ESP32-P4 board makes it exactly once: in its
// board driver, never in the vendor code.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const devices = path.join(root, 'src/devices');
const sources = dir => fs.readdirSync(dir, { withFileTypes: true }).flatMap(entry => {
  const full = path.join(dir, entry.name);
  return entry.isDirectory() ? sources(full) : /\.(c|cpp|h)$/.test(entry.name) ? [full] : [];
});
const code = file => fs.readFileSync(file, 'utf8')
  .replace(/\/\*[\s\S]*?\*\//g, '')
  .replace(/\/\/.*$/gm, '');

const boards = [];
for (const entry of fs.readdirSync(devices, { withFileTypes: true })) {
  if (!entry.isDirectory()) continue;
  const calls = sources(path.join(devices, entry.name)).flatMap(file =>
    [...code(file).matchAll(/\besp_lcd_dpi_panel_enable_dma2d\s*\(/g)]
      .map(() => path.relative(devices, file).replace(/\\/g, '/')));
  if (!calls.length) continue;
  boards.push(entry.name);
  assert.equal(calls.length, 1, `${entry.name} switches DMA2D on ${calls.length} times: ${calls.join(', ')}`);
  assert.ok(!calls[0].includes('/vendor/'), `${calls[0]}: the board driver makes this call, not the vendor code`);
}
assert.ok(boards.length >= 15 && boards.includes('waveshare_touch_lcd_5'), `Only ${boards.length} boards found`);
console.log(`PASS: ${boards.length} ESP32-P4 boards switch DMA2D on once`);
