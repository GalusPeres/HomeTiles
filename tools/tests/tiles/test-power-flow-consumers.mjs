// Consumers behind the home of the Power flow tile (user 2026-12-28, mockup
// build/design-mockups/vergleich/1-leistungsfluss.png): up to two above and
// below the home, more in a column on its right, names from a wide tile on,
// none on two cells. The panel's geometry (flow_geometry.h) compiled on the
// host and the Web Admin preview (admin.js) place every node and every point
// of every line the same; nodes and lines stay inside the tile and apart. The
// record keeps a consumer's own icon beside its entity, subscriptions and the
// Bridge's list take the entity alone.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import {fileURLToPath} from 'node:url';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

// The V2's sizes (flow_metrics.h at scale 1) and the S3's (two thirds).
const V2 = {ring: 36, disc: 30, insetX: 18, insetY: 14, spacing: 18, useRight: 122, useRightNamed: 216, useLink: 142, useLinkNamed: 184,
  partStacked: 412, partStackedNamed: 520, partColumn: 336, useGap: 8};
const two = v => Math.trunc((v * 2 + 1) / 3);
const S3 = {...Object.fromEntries(Object.entries(V2).map(([key, v]) => [key, two(v)])), ring: 25, disc: 21};
const metrics = read('src/types/power_flow/flow_metrics.h');
for (const [key, name] of Object.entries({useRight: 'use_right', useRightNamed: 'use_right_named', useLink: 'use_link',
  useLinkNamed: 'use_link_named', partStacked: 'part_stacked', partStackedNamed: 'part_stacked_named', partColumn: 'part_column', useGap: 'use_gap'})) {
  assert.ok(metrics.includes(`m.${name} = tile_layout::scale(${V2[key]});`), `${name} on the device`);
  assert.ok(read('src/types/power_flow/web_scripts.cpp').includes(`static_cast<int>(m.${name})`), `${name} for the preview`);
}
const v2 = (cols, rows) => [cols * 194 + (cols - 1) * 16, rows * 152 + (rows - 1) * 16];
const s3 = (cols, rows) => [cols * 106 + (cols - 1) * 11, rows * 106 + (rows - 1) * 11];
const header = m => 2 * m.ring - m.insetY;
// size, metrics, header, consumers -> shown, in a column, with names.
const cases = [
  [v2(2, 2), V2, 0, 2, [0, false, false]],
  [v2(2, 3), V2, 0, 5, [0, false, false]],
  [v2(3, 2), V2, 0, 1, [1, false, false]],
  [v2(3, 2), V2, 0, 2, [2, false, false]],
  [v2(4, 2), V2, 0, 2, [2, false, true]],
  [v2(3, 2), V2, 0, 3, [3, true, false]],
  [v2(3, 2), V2, 0, 5, [3, true, false]],
  [v2(3, 3), V2, 0, 4, [4, true, false]],
  [v2(3, 3), V2, 0, 5, [5, true, false]],
  [v2(4, 3), V2, 0, 5, [5, true, true]],
  [v2(6, 4), V2, 0, 5, [5, true, true]],
  [v2(2.5, 2), V2, 0, 3, [2, false, false]],
  [v2(4, 2), V2, 1, 3, [3, true, true]],
  [s3(2, 2), S3, 0, 2, [0, false, false]],
  [s3(3, 2), S3, 0, 2, [2, false, false]],
  [s3(4, 2), S3, 0, 2, [2, false, true]],
  [s3(4, 2), S3, 0, 3, [3, true, true]],
  [s3(4, 3), S3, 1, 5, [5, true, true]],
  [v2(3, 2), V2, 0, 0, [0, false, false]]
];
const tileConfig = read('src/tiles/config/tile_config.h');
const fn = name => {
  const found = cppFunctionDefinitions(tileConfig).find(candidate => candidate.name === name);
  assert.ok(found, name);
  return found.source;
};
const search = cppFunctionDefinitions(read('src/network/bridge/entity_search.cpp')).find(f => f.name === 'addEntityLines');
const output = compileAndRun({
  label: 'the Power flow consumers',
  harness: String.raw`
#include <cstdio>
#include <string>
#include <vector>
#include "src/types/power_flow/flow_geometry.h"
#include "src/types/camera/camera_entries.h"
using namespace power_flow;
class String : public std::string {
 public:
  using std::string::string;
  using std::string::operator=;
  String() = default;
  String(const std::string& s) : std::string(s) {}
  bool startsWith(const String& s) const { return rfind(s, 0) == 0; }
};
enum TileType { TILE_CAMERA = 18, TILE_POWER_FLOW = 28, TILE_VACUUM = 29 };
struct Tile { TileType type = TILE_POWER_FLOW; String flow_entities; };
static constexpr size_t kWeatherSensorEntityMax = 128, kFlowEntityLinesMax = 12, kFlowUseFirstLine = 7, kFlowIconMax = 48;
${['normalizeWeatherSensorEntity', 'tileKeepsFlowEntities', 'normalizeFlowUse', 'normalizeFlowEntities', 'flowLineAt', 'flowEntityAt', 'flowIconAt'].map(fn).join('\n')}
namespace entity_declaration { struct Declaration { std::vector<std::string> names; void add(const char*, const char* id) { names.push_back(id); } }; }
const char* listOfSource(const char*) { return "sensors"; }
${search.source}
void put(const std::string& text) {
  std::putchar('"');
  for (char c : text) c == '\n' ? std::fputs("\\n", stdout) : c == '\t' ? std::fputs("\\t", stdout) : std::putchar(c);
  std::putchar('"');
}
void bend(const Bend& b, int first, int last) {
  std::printf("[%d,%d,%d,%d,%d,%d,%d,%d]", b.present ? 1 : 0, b.cx, b.cy, b.radius, b.start_angle, b.end_angle, first, last);
}
int main() {
  struct Case { float w, h, ring, disc, x, y, spacing, right, right_named, link, link_named, stacked, stacked_named, column, gap; int head, wanted; };
  static const Case cases[] = {
${cases.map(([[w, h], m, head, wanted]) => `    {${[w, h, m.ring, m.disc, m.insetX, m.insetY, m.spacing, m.useRight, m.useRightNamed, m.useLink, m.useLinkNamed, m.partStacked, m.partStackedNamed, m.partColumn, m.useGap, head, wanted].join(', ')}},`).join('\n')}
  };
  std::printf("{\"layouts\":[");
  bool first_case = true;
  for (const Case& c : cases) {
    Metrics m;
    m.ring = c.ring; m.disc = c.disc; m.inset_x = c.x; m.inset_y = c.y; m.spacing = c.spacing;
    m.use_right = c.right; m.use_right_named = c.right_named; m.use_link = c.link; m.use_link_named = c.link_named;
    m.part_stacked = c.stacked; m.part_stacked_named = c.stacked_named; m.part_column = c.column; m.use_gap = c.gap;
    const Layout l = layout(c.w, c.h, m, c.head ? header_top(m) : 0.0f, c.wanted);
    std::printf("%s{\"plan\":[%d,%s,%s],\"nodes\":[", first_case ? "" : ",", l.uses.count, l.uses.column ? "true" : "false", l.uses.named ? "true" : "false");
    first_case = false;
    for (int n = 0; n < kNodeCount + l.uses.count; ++n) std::printf("%s[%.4f,%.4f]", n ? "," : "", l.node[n].x, l.node[n].y);
    std::printf("],\"lines\":[");
    for (int i = 0; i < l.uses.count; ++i) {
      const Polyline& line = l.line[kLineCount + i];
      std::printf("%s{\"p\":[", i ? "," : "");
      for (int p = 0; p < line.count; ++p) std::printf("%s[%.4f,%.4f]", p ? "," : "", line.p[p].x, line.p[p].y);
      std::printf("],\"bends\":[");
      bend(line.bend, line.bend_first, line.bend_last);
      std::printf(",");
      bend(line.bend2, line.bend2_first, line.bend2_last);
      // The stroke covers every point of the path: no gap at a bend.
      static uint8_t mask[1300 * 700];
      render_stroke(mask, 1300, 700, 0, 0, line, 4.0f);
      int least = 255;
      for (float at = 0.0f; at <= polyline_length(line); at += 1.0f) {
        const Point p = point_at(line, at);
        const int v = mask[static_cast<int>(p.y) * 1300 + static_cast<int>(p.x)];
        if (v < least) least = v;
      }
      std::printf("],\"least\":%d}", least);
    }
    std::printf("]}");
  }
  std::printf("],\"records\":[");
  const char* const records[] = {
    "sensor.pv\n\n\n\n\n\n\nsensor.wp\theat-pump\nsensor.ww",
    "\n\n\n\n\n\n\n\n sensor.wp \tev-station\r",
    "sensor.pv\tsolar-power\n\n\n\n\n\n\nsensor.wp\tBad Icon\nsensor.x\t",
    "\n\n\n\n\n\n\nnot an entity\theat-pump\nsensor.a\ta\nsensor.b\tb\nsensor.c\tc\nsensor.d\td\nsensor.e\te"};
  bool first_record = true;
  for (const char* text : records) {
    Tile tile;
    tile.flow_entities = text;
    normalizeFlowEntities(tile);
    std::printf("%s{\"record\":", first_record ? "" : ",");
    first_record = false;
    put(tile.flow_entities);
    std::printf(",\"eighth\":[");
    put(flowEntityAt(tile.flow_entities, 7));
    std::printf(",");
    put(flowIconAt(tile.flow_entities, 7));
    std::printf("],\"declared\":[");
    entity_declaration::Declaration declaration;
    addEntityLines(declaration, tile.flow_entities.c_str());
    for (size_t i = 0; i < declaration.names.size(); ++i) { if (i) std::printf(","); put(declaration.names[i]); }
    std::printf("]}");
  }
  std::printf("]}\n");
}
`
});
if (output !== null) {
  const device = JSON.parse(output);
  const context = vm.createContext({Math, Number, String, Object, Array, document: {addEventListener() {}}});
  vm.runInContext(read('src/types/power_flow/admin.js') + '\nthis.api = {powerFlowLayout, powerFlowUsesOf, powerFlowLines};', context);
  const {powerFlowLayout} = context.api;
  const near = (a, b, label, eps = 0.02) => assert.ok(Math.abs(a - b) <= eps, `${label}: ${a} vs ${b}`);
  cases.forEach(([[w, h], m, head, wanted, plan], i) => {
    const name = `${w}x${h}, ${wanted} consumers${head ? ', header' : ''}`, d = device.layouts[i];
    assert.deepEqual(d.plan, plan, name);
    const l = powerFlowLayout(w, h, m, head ? header(m) : 0, wanted);
    assert.deepEqual([l.uses.count, l.uses.column, l.uses.named], plan, `${name}: the preview`);
    [l.node.pv, l.node.grid, l.node.home, l.node.battery, ...l.use].forEach((p, n) => {
      near(p[0], d.nodes[n][0], `${name} node ${n} x`); near(p[1], d.nodes[n][1], `${name} node ${n} y`);
    });
    d.lines.forEach((line, n) => {
      const own = l.useLines[n];
      assert.equal(own.p.length, line.p.length, `${name} line ${n} points`);
      own.p.forEach((p, k) => { near(p[0], line.p[k][0], `${name} line ${n} ${k} x`); near(p[1], line.p[k][1], `${name} line ${n} ${k} y`); });
      [[own.bend, own.bendFirst, own.bendLast], [own.bend2, own.bend2First, own.bend2Last]].forEach(([bend, first, last], k) => {
        const want = line.bends[k];
        assert.deepEqual(bend ? [1, bend.cx, bend.cy, bend.radius, Math.min(bend.fromAngle, bend.toAngle), Math.max(bend.fromAngle, bend.toAngle), first, last] : [0],
          want[0] ? want : [0], `${name} line ${n} bend ${k}`);
        if (want[0]) for (const [x, y] of line.p.slice(want[6], want[7] + 1)) near(Math.hypot(x - want[1], y - want[2]), want[3], `${name} line ${n} on its bend ${k}`);
      });
      assert.ok(line.least > 100, `${name} line ${n}: one stroke without a gap (${line.least})`);
      // From the home's disc to the consumer's (a lane lies on whole pixels),
      // never backwards.
      const home = d.nodes[2], use = d.nodes[4 + n], start = line.p[0], end = line.p[line.p.length - 1];
      near(Math.hypot(start[0] - home[0], start[1] - home[1]), m.disc, `${name} line ${n} leaves the home's disc`, 0.6);
      near(Math.hypot(end[0] - use[0], end[1] - use[1]), m.disc, `${name} line ${n} ends on the consumer's disc`, 0.6);
      if (plan[1]) line.p.slice(1).forEach((p, k) => assert.ok(p[0] >= line.p[k][0] - 0.01, `${name} line ${n} runs to the right`));
    });
    // Every ring inside the tile, none over another one.
    d.nodes.forEach(([x, y], n) => {
      assert.ok(x - m.ring >= 0 && x + m.ring <= w && y - m.ring >= 0 && y + m.ring <= h, `${name} node ${n} inside`);
      d.nodes.slice(n + 1).forEach(([x2, y2], k) => assert.ok(Math.abs(x - x2) >= 2 * m.ring || Math.abs(y - y2) >= 2 * m.ring,
        `${name} nodes ${n} and ${n + 1 + k} apart`));
    });
  });
  // The four nodes of a tile without consumers stand where they always did.
  assert.deepEqual(device.layouts.at(-1).nodes, [[307, 50], [54, 160], [560, 160], [307, 270]]);

  const [plain, gap, wrong, many] = device.records;
  assert.equal(plain.record, 'sensor.pv\n\n\n\n\n\n\nsensor.wp\theat-pump\nsensor.ww');
  assert.deepEqual(plain.eighth, ['sensor.wp', 'heat-pump']);
  assert.deepEqual(plain.declared, ['sensor.pv', 'sensor.wp', 'sensor.ww'], 'the Bridge hears the entities alone');
  assert.equal(gap.record, '\n\n\n\n\n\n\n\nsensor.wp\tev-station', 'trimmed, its line kept');
  assert.equal(wrong.record, '\n\n\n\n\n\n\nsensor.wp\nsensor.x', 'a node takes no icon, a consumer no wrong one');
  assert.equal(many.record, '\n\n\n\n\n\n\n\nsensor.a\ta\nsensor.b\tb\nsensor.c\tc\nsensor.d\td', 'five lines, no more');
  assert.deepEqual(many.eighth, ['', '']);
  assert.deepEqual(JSON.parse(JSON.stringify(context.api.powerFlowUsesOf(context.api.powerFlowLines(many.record)))),
    ['a', 'b', 'c', 'd'].map(id => ({entity: 'sensor.' + id, icon: id})), 'the preview moves them up over the empty line');
}

// The states come by the entity alone, the panel draws what the plan says.
assert.ok(read('src/network/mqtt/mqtt_handlers.cpp').includes('const size_t entity_length = strcspn(extra, "\\t\\n");'));
const renderer = read('src/types/power_flow/renderer.cpp');
const colors = (text, from) => [...text.slice(text.indexOf(from) + from.length).split(/[}\]]/)[0].matchAll(/(?:0x|#)([0-9A-F]{6})/g)].map(m => m[1]);
assert.deepEqual(colors(renderer, 'kUseColor[kUseMax]'), colors(read('src/types/power_flow/admin.js'), 'POWER_FLOW_USE_COLORS ='), 'one palette');
assert.equal(new Set(colors(renderer, 'kUseColor[kUseMax]')).size, 5);
for (const marker of ['build_layout(st->layout, width, height, metrics,', 'if (path.bend2.present) {',
  'for (uint8_t i = 0; i < uses; ++i) st->line_shown[kLineCount + i] = true;']) assert.ok(renderer.includes(marker), marker);
assert.doesNotMatch(renderer, /st->layout = layout\(/, 'the lines\' points do not pass over the stack');
console.log('Power flow consumers: places, lines and names the same on the panel and in the preview, the record with icons');
