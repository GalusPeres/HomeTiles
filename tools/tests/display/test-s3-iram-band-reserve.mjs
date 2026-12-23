// Every S3 build moves LVGL code into internal RAM (tools/s3-lvgl-iram; a
// test-build trial until 2026-12-10, user: "the improvements belong on every
// device"). The draw band must still land in SRAM there: with the full 150 KB
// reserve the band fell back to the PSRAM double buffer (b717-b720).
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const source = readFileSync(path.join(root, 'src/core/display/display_manager.cpp'), 'utf8');
const script = readFileSync(path.join(root, 'tools/build-firmware-local.ps1'), 'utf8');

// The linker script and the smaller reserve: every S3 build, local and release.
assert.match(script, /if \(\$isNativeS3\) \{\n\s+\$iramScript = /);
assert.doesNotMatch(script, /\$isNativeS3 -and \(\$ExtraDefine -contains 'HOMETILES_TEST_BETA'\)/, 'no test-build switch');
const workflow = readFileSync(path.join(root, '.github/workflows/firmware.yml'), 'utf8').replace(/\r\n/g, '\n');
assert.match(workflow, /if \[ "\$\{\{ matrix\.rx_variant \}\}" = "native-s3" \]; then\n\s+elf_flags="\$\{elf_flags\} -Wl,-T,\$\{GITHUB_WORKSPACE\}\/tools\/s3-lvgl-iram\/lvgl-iram\.ld"/,
  'the release workflow links it for every S3');
const guarded = source.replace(/\r\n/g, '\n').match(
  /#if defined\(CONFIG_IDF_TARGET_ESP32S3\)\n([\s\S]*?)#else([\s\S]*?)#endif/);
assert.ok(guarded, 'every S3 build needs its own draw band reserve');
assert.doesNotMatch(source, /CONFIG_IDF_TARGET_ESP32S3\) && defined\(HOMETILES_TEST_BETA\)\n\/\/ [^\n]*internal RAM/, 'no test-build switch');
const reserve = (text) => Number(text.match(/kInternalDrawReserveBytes = (\d+) \* 1024/)[1]);
const s3 = reserve(guarded[1]);
const others = reserve(guarded[2]);
assert.equal(others, 150, 'every other build keeps the 150 KB reserve');
// The reserve drops by less than the code that moved (20 KB since 2026-12-23,
// 42 KB before), so the freed RAM goes to the heap and not to a larger band.
assert.ok(s3 < others && others - s3 <= 20, `S3 reserve ${s3} KB out of range`);

// Single functions, not whole files (test-lvgl-iram-lists.mjs).

console.log('s3 iram band reserve: ok');
