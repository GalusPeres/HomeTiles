// A task created with xTaskCreate...WithCaps ends with vTaskDeleteWithCaps:
// ESP-IDF never frees the stack and control block after a plain vTaskDelete().
// The camera task lost 16 KB of PSRAM and about 0.4 KB of internal RAM with
// every opening (S3 log of b850, 2026-12-15).
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const files = fs.readdirSync(path.join(root, 'src'), {recursive: true})
  .map(file => path.join('src', file)).filter(file => /\.(cpp|h|c)$/.test(file));

let creators = 0;
for (const file of files) {
  const source = fs.readFileSync(path.join(root, file), 'utf8').replace(/\/\/[^\n]*/g, '');
  if (!/\bxTaskCreate\w*WithCaps\s*\(/.test(source)) continue;
  creators += 1;
  assert.doesNotMatch(source, /\bvTaskDelete\s*\(/, `${file} leaks the stack of a WithCaps task`);
}
assert.ok(creators >= 5, `found ${creators} files with WithCaps tasks`);

const camera = fs.readFileSync(path.join(root, 'src/video/camera_stream.cpp'), 'utf8').replace(/\r\n/g, '\n');
assert.match(camera, /static void camera_task\(void\*\) \{[\s\S]*?vTaskDeleteWithCaps\(nullptr\);\n\}/);
assert.match(camera, /#include <freertos\/idf_additions\.h>/);
console.log(`WithCaps tasks: ${creators} files, none ends with vTaskDelete()`);
