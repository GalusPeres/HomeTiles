// A DHT22's and a DHT11's answer (src/io/dht_frame.h): the bits by the length
// of their high phase, checksum, negative temperatures and what is no answer.
import assert from 'node:assert/strict';

import {compileAndRun} from '../../lib/cpp-host.mjs';

// The data sheet's own example, frost, a hot day and a DHT11 in a room.
const cases = [
  {dht11: false, data: [0x02, 0x8C, 0x01, 0x5F], want: '35.1 65.2'},
  {dht11: false, data: [0x02, 0x92, 0x80, 0x65], want: '-10.1 65.8'},
  {dht11: false, data: [0x03, 0xE7, 0x02, 0x8A], want: '65.0 99.9'},
  {dht11: true, data: [47, 0, 23, 4], want: '23.4 47.0'},
  {dht11: true, data: [60, 0, 5, 0x83], want: '-5.3 60.0'},
  {dht11: false, data: [0, 0, 0, 0], want: 'none', what: 'a line that is always low'},
  {dht11: false, data: [0x04, 0x01, 0x01, 0x5F], want: 'none', what: '102.5 % humidity'},
  {dht11: false, data: [0x02, 0x8C, 0x03, 0xFF], want: 'none', what: '102.3 degrees'},
  {dht11: false, data: [0x02, 0x8C, 0x01, 0x5F], sum: 1, want: 'none', what: 'a wrong checksum'},
  {dht11: false, data: [0x02, 0x8C, 0x01, 0x5F], drop: 1, want: '35.1 65.2', what: 'without the request\'s own high phase'},
  {dht11: false, data: [0x02, 0x8C, 0x01, 0x5F], drop: 3, want: 'none', what: 'a bit is missing'},
  {dht11: false, data: [0x02, 0x8C, 0x01, 0x5F], long: 20, want: 'none', what: 'a phase that is no bit'},
];
const highs = ({data, sum = 0, drop = 0, long}) => {
  const bytes = [...data, (data.reduce((a, b) => a + b, 0) + sum) & 0xFF];
  // Real phases are never exact: 22 to 30 us and 68 to 75 us.
  const bits = bytes.flatMap((byte, i) => [...Array(8).keys()].map(bit => (byte >> (7 - bit)) & 1 ? 68 + (i + bit) % 8 : 22 + (i * bit) % 9));
  if (long !== undefined) bits[long] = 140;
  return [30, 82, ...bits].slice(drop);
};
const output = compileAndRun({label: 'DHT frame', harness: `#include <cstdio>
#include "src/io/dht_frame.h"
static void run(bool dht11, const uint16_t* highs, size_t count) {
  dht_frame::Values v;
  if (dht_frame::decode(highs, count, dht11, v)) std::printf("%.1f %.1f\\n", v.temperature, v.humidity);
  else std::printf("none\\n");
}
int main() {
${cases.map(c => { const h = highs(c); return `  { const uint16_t h[] = {${h}}; run(${c.dht11}, h, ${h.length}); }`; }).join('\n')}
  run(false, nullptr, 0);
}
`});
if (output !== null) {
  const lines = output.trim().split('\n');
  cases.forEach((c, i) => assert.equal(lines[i], c.want, c.what ?? String(c.data)));
  assert.equal(lines[cases.length], 'none', 'no answer at all');
}
console.log('DHT22 and DHT11 answers are read');
