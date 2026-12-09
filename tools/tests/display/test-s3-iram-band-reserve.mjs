// S3 test builds move LVGL code into internal RAM (tools/s3-lvgl-iram). The
// draw band must still land in SRAM there: with the full 150 KB reserve the
// band fell back to the PSRAM double buffer (b717-b720).
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const source = readFileSync(path.join(root, 'src/core/display/display_manager.cpp'), 'utf8');
const script = readFileSync(path.join(root, 'tools/build-firmware-local.ps1'), 'utf8');

// The linker script and the smaller reserve hang on the same two conditions.
assert.match(script, /\$isNativeS3 -and \(\$ExtraDefine -contains 'HOMETILES_TEST_BETA'\)/);
const guarded = source.match(
  /#if defined\(CONFIG_IDF_TARGET_ESP32S3\) && defined\(HOMETILES_TEST_BETA\)([\s\S]*?)#else([\s\S]*?)#endif/);
assert.ok(guarded, 'S3 test builds need their own draw band reserve');
const reserve = (text) => Number(text.match(/kInternalDrawReserveBytes = (\d+) \* 1024/)[1]);
const s3 = reserve(guarded[1]);
const others = reserve(guarded[2]);
assert.equal(others, 150, 'every other build keeps the 150 KB reserve');
// The reserve drops by less than the code that moved (about 42 KB), so the
// free internal heap stays above what the S3 had before b717 minus that code.
assert.ok(s3 < others && others - s3 <= 42, `S3 reserve ${s3} KB out of range`);

console.log('s3 iram band reserve: ok');
