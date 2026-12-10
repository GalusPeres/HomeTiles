// A log line without a TX buffer waits in the caller until it fits the UART's
// 128-byte FIFO: 10 ms per page turn on the S3 (b712) and on the 4B (b793).
// Every board whose log is a UART gets the buffer, not only the S3 (user
// 2026-12-10: the improvements belong on every device).
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const sketch = fs.readFileSync(path.join(root, 'HomeTiles.ino'), 'utf8').replace(/\r\n/g, '\n');
const setup = sketch.slice(sketch.indexOf('void setup() {'));

const buffer = setup.indexOf('Serial.setTxBufferSize(4096);');
const begin = setup.indexOf('Serial.begin(115200);');
assert.ok(buffer >= 0 && begin > buffer, 'the buffer is set before Serial.begin');
const guard = setup.slice(setup.lastIndexOf('#if', buffer), buffer);
assert.match(guard, /^#if !ARDUINO_USB_CDC_ON_BOOT\n/, 'every UART board, no chip guard');
assert.doesNotMatch(guard, /CONFIG_IDF_TARGET_ESP32S3/);

console.log('serial tx buffer: every UART board');
