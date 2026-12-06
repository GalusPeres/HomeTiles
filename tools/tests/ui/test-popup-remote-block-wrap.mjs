// A popup holds remote updates back for a short while after the user's own
// change. The Climate and Light popups compared the end of that block as
// "millis() < until" and keep it between openings: once millis() wrapped
// (49.7 days of uptime) every older end lay ahead again, and an open popup
// ignored changes made elsewhere until its next touch. A signed difference
// has the same hole 24.8 days after the last change. One shared rule serves
// all three popups: a block holds only while its end lies ahead by no more
// than its own length.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const code = file => read(file).replace(/\/\/.*$/gm, '');

for (const popup of ['climate', 'light', 'cover']) {
  const source = code(`src/ui/popups/${popup}/${popup}_popup.cpp`);
  assert.match(source, /#include "src\/ui\/popups\/popup_remote_block\.h"/, `${popup}: uses the shared block rule`);
  assert.match(source, /popup_remote_block::(active|remaining_ms)\([\s\S]{0,90}?block_remote_until_ms,[\s\S]{0,80}?kRemoteBlockMs\)/,
    `${popup}: asks the shared rule with its own block length`);
  assert.doesNotMatch(source, /(millis\(\)|\bnow\b)\s*[<>]=?\s*[\w>.-]*block_remote_until_ms/, `${popup}: no end time compared as a plain number`);
  assert.doesNotMatch(source, /block_remote_until_ms\s*[<>]=?\s*(millis\(\)|\bnow\b)/, `${popup}: no end time compared as a plain number`);
  assert.doesNotMatch(source, /static_cast<int32_t>\([^)]*block_remote_until_ms\)/, `${popup}: no end time compared by signed difference`);
}

// The cover download's idle timeout moves with every chunk; it is compared
// the same way.
const renderer = code('src/tiles/runtime/tile_renderer.cpp');
assert.match(renderer, /while \(http\.connected\(\) && static_cast<int32_t>\(millis\(\) - deadline\) < 0\) \{/,
  'the cover download waits by signed difference');
assert.doesNotMatch(renderer, /millis\(\) < deadline/, 'no download end compared as a plain number');

const out = compileAndRun({
  label: 'Popup remote block',
  harness: `
#include <cstdio>
#include <cstdint>
#include "src/ui/popups/popup_remote_block.h"

using popup_remote_block::active;
using popup_remote_block::remaining_ms;

int main() {
  const uint32_t block = 2200;
  // Plain case, far from the wrap.
  uint32_t set = 100000;
  uint32_t until = set + block;
  std::printf("plain %d %u %d %u\\n", active(until, set, block), remaining_ms(until, set, block),
              active(until, set + block, block), remaining_ms(until, set + block, block));
  // Set 1 s before the wrap: the end lies after it.
  set = 0xFFFFFFFFu - 1000;
  until = set + block;
  std::printf("across %d %u %d %u %d\\n", active(until, set, block), remaining_ms(until, set, block),
              active(until, set + 1500, block), remaining_ms(until, set + 1500, block),
              active(until, set + block + 1, block));
  // A change on day 40, looked at one minute after the wrap: over. The plain
  // comparison "now < until" held here.
  until = 40u * 86400000u;
  std::printf("after_wrap %d %u plain %d\\n", active(until, 60000, block), remaining_ms(until, 60000, block),
              60000u < until);
  // A change, then nothing for 25 days: over. The signed difference held here.
  until = 100000 + block;
  uint32_t now = until + 25u * 86400000u;
  std::printf("after_25_days %d %u signed %d\\n", active(until, now, block), remaining_ms(until, now, block),
              static_cast<int32_t>(now - until) < 0);
  // No block at all, at any uptime.
  std::printf("none %d %d %u\\n", active(0, 5, block), active(0, 0xC0000000u, block), remaining_ms(0, 0xC0000000u, block));
  return 0;
}
`,
});
assert.equal(out, 'plain 1 2200 0 0\nacross 1 2200 1 700 0\nafter_wrap 0 0 plain 1\nafter_25_days 0 0 signed 1\nnone 0 0 0\n');

console.log('popup remote block wrap: ok');
