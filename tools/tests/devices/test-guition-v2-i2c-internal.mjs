// Guition V2 I2C bus object in internal RAM (2026-12-14, arduino-esp32 4.0).
// The V2 profile carried a backport of ESP-IDF 37758ef327f9 for Arduino
// 3.3.7 (IDF 5.5.2): the I2C master bus object holds atomics and must never
// be allocated in PSRAM. ESP-IDF 6.1.1, which arduino-esp32 4.0.0 ships,
// allocates it from internal RAM itself, so the backport is gone and the V2
// links the SDK driver like every other profile.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const vendor = path.join(root, 'src/devices/guition_jc8012p4a1_v2/vendor');
assert.ok(!fs.existsSync(path.join(vendor, 'i2c_master_internal.c')), 'no replacement I2C driver');
assert.ok(!fs.existsSync(path.join(vendor, 'i2c_private.h')), 'no copied private I2C header');
const build = fs.readFileSync(path.join(root, 'tools/build-firmware-local.ps1'), 'utf8');
assert.match(build, /\$coreVersion = '4\.0\.0'/, 'the fix relies on the ESP-IDF of arduino-esp32 4.0.0');
console.log('Guition V2 I2C: the SDK driver of ESP-IDF 6.1.1 keeps the bus object internal');
