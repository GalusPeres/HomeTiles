// On the P4 a plain malloc up to 4 KB took internal RAM
// (CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL), so every full network packet did:
// a 48 KB picture or 72 KB camera frames arriving while the loop was busy
// took the internal RAM down to 27 KB and the largest DMA block to 1 KB
// (V2 b845). From 1 KB on an allocation prefers PSRAM; small objects stay.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const read = (path) => readFileSync(new URL(`../../../${path}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const sketch = read('HomeTiles.ino');

assert.match(sketch, /#if defined\(CONFIG_IDF_TARGET_ESP32P4\)\n(?:\/\/[^\n]*\n)+constexpr size_t kP4InternalMallocMax = 1024;\n#endif/,
             'the limit is one value for every P4 board, below a full network packet');
const call = sketch.indexOf('heap_caps_malloc_extmem_enable(kP4InternalMallocMax);');
assert.ok(call > 0, 'the P4 sets the limit');
assert.ok(call < sketch.indexOf('BoardHAL::init()'), 'before the board, the network and the UI allocate');
assert.match(sketch.slice(sketch.lastIndexOf('#if', call), call), /^#if defined\(CONFIG_IDF_TARGET_ESP32P4\)\n\s*$/,
             'for the chip, not for one board');
// The S3 keeps its own, lower limit.
assert.match(sketch, /kS3InternalMallocMax = 32;/);
console.log('p4 internal malloc: ok');
