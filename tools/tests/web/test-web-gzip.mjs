// The Web Admin's own gzip packer (src/web/server/web_gzip.h). A mistake in it
// would lock everybody out of the Web Admin, so zlib unpacks what it made of
// thousands of texts: every short length, random bytes, repeats at every
// border deflate has (length 3/4 and 258, distance 32768 and beyond, the
// table's 65536), any size of the pieces, and the Web Admin's real files.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import zlib from 'node:zlib';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile, repoRoot} from '../../lib/admin-source.mjs';

const folder = path.join(repoRoot, 'build', 'tests');
fs.mkdirSync(folder, {recursive: true});
const work = fs.mkdtempSync(path.join(folder, 'web-gzip-'));
try {
  // A small generator of its own, so a failure comes back the same.
  let seed = 20261225;
  const random = below => { seed = (Math.imul(seed, 1103515245) + 12345) >>> 0; return Math.floor((seed / 4294967296) * below); };
  const noise = (length, kinds = 256) => Buffer.from(Array.from({length}, () => random(kinds)));
  const cases = [];
  const add = (data, room = 4000) => cases.push({data: Buffer.from(data), room});
  for (let length = 0; length <= 300; ++length) {
    add(noise(length), 64 + random(200));
    add(Buffer.alloc(length, 120), 64);
    add(noise(length, 2), 64 + random(64));
  }
  // One text again at an exact distance, and a repeat of an exact length.
  for (const distance of [1, 2, 3, 4, 5, 7, 8, 9, 16, 17, 255, 256, 257, 1024, 1025, 4096, 8193, 16384, 16385, 24576, 24577, 32767, 32768,
    32769, 40000, 65535, 65536, 65537, 65540, 98304, 131072]) {
    for (const length of [3, 4, 5, 10, 11, 12, 18, 19, 34, 35, 66, 67, 130, 131, 227, 257, 258, 259, 516, 517, 1000]) {
      const word = noise(length);
      const between = noise(Math.max(0, distance - length), 200);
      add(distance >= length ? Buffer.concat([word, between, word, noise(9)]) : Buffer.concat([Buffer.alloc(distance + length, noise(distance)), noise(9)]),
        64 + random(4000));
    }
  }
  // Text with repeats of every kind, longer than the table's half places.
  for (let i = 0; i < 60; ++i) {
    const parts = [];
    for (let size = 0; size < 90000;) {
      const old = parts.length && random(3) ? parts[random(parts.length)] : noise(1 + random(random(5) ? 40 : 3000), 1 + random(255));
      const part = old.subarray(random(old.length), old.length);
      parts.push(part);
      size += part.length + 1;
    }
    add(Buffer.concat(parts), 64 + random(6000));
  }
  const real = ['src/web/assets/admin.js', 'src/web/assets/admin.css', 'src/core/i18n/i18n.cpp'].map(file => Buffer.from(readRepoFile(file)));
  for (const data of real) add(data, 4083);

  const number = value => { const b = Buffer.alloc(4); b.writeUInt32LE(value); return b; };
  const input = path.join(work, 'in.bin'), output = path.join(work, 'out.bin');
  fs.writeFileSync(input, Buffer.concat(cases.flatMap(({data, room}) => [number(data.length), number(room), data])));
  const quoted = file => JSON.stringify(file.replaceAll('\\', '/'));
  const out = compileAndRun({
    label: 'Web gzip',
    harness: `#include "src/web/server/web_gzip.h"
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>
int main() {
  FILE* in = std::fopen(${quoted(input)}, "rb");
  FILE* out = std::fopen(${quoted(output)}, "wb");
  if (!in || !out) return 1;
  std::vector<uint16_t> places(web_gzip::kPlaces, 0x5555);
  uint32_t head[2];
  while (std::fread(head, 4, 2, in) == 2) {
    // Exactly as large as the text and the room: a byte beyond either is found
    // by the sanitizers and by the mark behind the room.
    std::unique_ptr<uint8_t[]> data(new uint8_t[head[0] ? head[0] : 1]);
    if (head[0] && std::fread(data.get(), 1, head[0], in) != head[0]) return 2;
    std::vector<uint8_t> packed;
    std::unique_ptr<uint8_t[]> room(new uint8_t[head[1] + 4]);
    web_gzip::Packer packer;
    packer.begin(data.get(), head[0], places.data());
    for (;;) {
      for (int i = 0; i < 4; ++i) room[head[1] + i] = 0xA5;
      const size_t length = packer.next(room.get(), head[1]);
      if (length > head[1]) return 3;
      for (int i = 0; i < 4; ++i) if (room[head[1] + i] != 0xA5) return 4;
      packed.insert(packed.end(), room.get(), room.get() + length);
      if (packer.done()) break;
      if (!length) return 5;
    }
    if (packer.next(room.get(), head[1]) != 0) return 6;
    const uint32_t size = static_cast<uint32_t>(packed.size());
    std::fwrite(&size, 4, 1, out);
    std::fwrite(packed.data(), 1, size, out);
  }
  std::fclose(out);
  std::printf("%u", static_cast<unsigned>(web_gzip::kTableBytes));
}
`,
  });
  if (out !== null) {
    assert.equal(out, '8192');
    const packed = fs.readFileSync(output);
    let at = 0;
    const sizes = [];
    cases.forEach(({data, room}, index) => {
      const length = packed.readUInt32LE(at);
      const file = packed.subarray(at + 4, at + 4 + length);
      at += 4 + length;
      let text;
      try { text = zlib.gunzipSync(file); } catch (error) { assert.fail(`case ${index} (${data.length} bytes, room ${room}): ${error.message}`); }
      assert.ok(text.equals(data), `case ${index} (${data.length} bytes, room ${room}) came back different`);
      // Never much more than the text itself: nine bits for a byte.
      assert.ok(length <= Math.ceil(data.length * 9 / 8) + 20, `case ${index}: ${data.length} -> ${length}`);
      sizes.push(length);
    });
    assert.equal(at, packed.length);
    const js = sizes[cases.length - 3], stored = zlib.gzipSync(real[0], {level: 1, strategy: zlib.constants.Z_FIXED}).length;
    assert.ok(js < stored * 1.15, `admin.js ${js}, zlib's fastest with the same codes ${stored}`);
    console.log(`Web gzip: ${cases.length} texts back through zlib, admin.js ${real[0].length} -> ${js}`);
  }
} finally {
  assert.ok(path.resolve(work).startsWith(path.resolve(folder) + path.sep));
  fs.rmSync(work, {recursive: true, force: true});
}
