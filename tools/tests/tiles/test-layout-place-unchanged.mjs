// A place that did not change leaves the layout file alone. The entries were
// compared as memory, with the byte that fills up the struct: it holds
// whatever stood on the stack, so a save that moved nothing often counted as a
// change and wrote layouts.json again (on the S3 with one more dark moment;
// found by clang-tidy, 2026-12-25). The real set() runs on memory that is
// filled differently before each call.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const source = readRepoFile('src/tiles/config/tile_layouts.cpp').replace(/\r\n?/g, '\n');
assert.doesNotMatch(source, /memcmp\(/, 'entries are compared by their fields');
const entry = source.match(/struct Entry \{[\s\S]*?\n\};/);
assert.ok(entry, 'struct Entry');
const functions = cppFunctionDefinitions(source);
const set = functions.find(f => f.name === 'set' && f.source.includes('const Place& place'));
assert.ok(set, 'set()');
const out = compileAndRun({
  label: 'Unchanged layout places',
  harness: `#include <cassert>
#include <cstdint>
#include <cstring>
#include <new>
#include <vector>
${entry[0]}
static_assert(sizeof(Entry) == 10, "one byte fills it up");
int main() {
  alignas(Entry) unsigned char a[sizeof(Entry)], b[sizeof(Entry)];
  for (int fill = 0; fill < 256; ++fill) {
    std::memset(a, fill, sizeof(a));
    std::memset(b, 255 - fill, sizeof(b));
    Entry* one = new (a) Entry;
    Entry* two = new (b) Entry;
    for (Entry* e : {one, two}) { e->folder = 3; e->view = 300; e->layout = 1; e->col2 = -2; e->row2 = 5; e->w2 = 2; e->h2 = 4; }
    assert(*one == *two);
    Entry other = *one;
    other.folder = 4; assert(!(other == *one)); other = *one;
    other.view = 301; assert(!(other == *one)); other = *one;
    other.layout = 2; assert(!(other == *one)); other = *one;
    other.col2 = -1; assert(!(other == *one)); other = *one;
    other.row2 = 6; assert(!(other == *one)); other = *one;
    other.w2 = 3; assert(!(other == *one)); other = *one;
    other.h2 = 5; assert(!(other == *one));
  }
}
`,
});
assert.match(set.source, /else if \(!\(\*entry == wanted\)\) \{\s*\*entry = wanted;\s*touch\(\);/);
if (out !== null) console.log('Layout places: an unchanged place writes nothing');
