// A full-height popup's shadow strips start at its top row. Sorted by row
// alone they were drawn between the popup's head and its body, and on panels
// that draw into the visible picture the head stood alone for 10 ms longer
// (V2 b725: head strip at 18 ms, strips at 29 and 34 ms, body from 37 ms).
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';

const source = readFileSync(new URL('../../../src/ui/popups/popup_shell.cpp', import.meta.url), 'utf8')
  .replace(/\r\n/g, '\n');

const frame_pieces = Number(source.match(/constexpr int kFramePieces = (\d+);/)?.[1]);
assert.equal(frame_pieces, 7, 'frame pieces before the shadow strips');
assert.match(source, /return kFramePieces \+ area_without\(shell_outer_area\(\), frame, out \+ kFramePieces\);/);

// The order, run as written.
const order = source.match(/std::sort\(inside, inside \+ in, \[\]\(const Part& l, const Part& r\) \{([\s\S]*?)\n  \}\);/);
assert.ok(order, 'order of the popup parts');
const before = new Function('l', 'r', 'kFramePieces',
  order[1].replace(/const bool l_shadow = (.*?), r_shadow = (.*?);/, 'const l_shadow = $1, r_shadow = $2;'));
const sorted = (parts) => [...parts].sort((l, r) =>
  before(l, r, frame_pieces) ? -1 : before(r, l, frame_pieces) ? 1 : 0).map((part) => part.name);

// Weather popup 800x800 at 240,0 on the V2: its side strips are 15x800 at row 0.
const parts = [
  { name: 'shadow-left', piece: 7, area: { y1: 0 } },
  { name: 'head', piece: 1, area: { y1: 0 } },
  { name: 'shadow-right', piece: 8, area: { y1: 0 } },
  { name: 'body', piece: 0, area: { y1: 47 } },
  { name: 'foot', piece: 2, area: { y1: 753 } },
];
const result = sorted(parts);
assert.deepEqual(result.slice(0, 3), ['head', 'body', 'foot'], 'the frame top to bottom first');
assert.deepEqual(result.slice(3).sort(), ['shadow-left', 'shadow-right'], 'the shadow strips after the frame');

console.log('popup shadow strips last: ok');
