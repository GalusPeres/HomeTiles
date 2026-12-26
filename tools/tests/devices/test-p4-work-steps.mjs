// How often a page really has a new picture while the finger pulls it, on a
// panel that gets its pictures out of the work pages (p4_work_pages.h). With the
// figures of the panels themselves (2026-12-26: a copy of the whole screen 25.8
// ms on the V2, 10.0 on the Waveshare 4B): up and down on the V2 all of the page
// was copied again for three places of four, every second picture came twice, and
// the new page was drawn 100 ms later because the drawing waited for the copies.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({label: 'P4 work steps', harness: String.raw`
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cmath>
#include <vector>
#include "src/devices/common/p4_work_pages.h"
#include "src/ui/navigation/page_slide_motion.h"
using namespace p4_work_pages; using namespace p4_dsi_slide;
struct Screen { int w, h; bool lies; int head; double period, mpx; const char* name; };
int main() {
  static Parts picture, spare, rest; static Plan plan; static RowFrame frame;
  const Screen screens[] = {{800,1280,false,128,14564,39.7,"V2"},{720,1280,false,120,16700,39.7,"WS5"},{720,720,true,110,16884,51.7,"4B"}};
  for (const Screen& s : screens) for (int w : {0,2,4}) for (int better = 0; better < 2; ++better) {
    const Shape shape{s.w, s.h}; const PageWay way = static_cast<PageWay>(w);
    Panel panel; panel.width = s.w; panel.rows = s.h; panel.lies = s.lies; panel.flipped = false; panel.step = 1; panel.head = s.head;
    const int length = way_length(panel, way);
    const bool along = way_is_upright(way) != s.lies;
    std::vector<uint16_t> a(static_cast<size_t>(s.w) * s.h), b(a.size());
    for (int speed : {60, 200, 500, 1200, 2500}) {
      page_slide::Motion motion; motion.begin(length, 16);
      WorkPage holds[2]; holds[0].begin(); holds[1].begin();
      int shown = -1, last = 0, waiting = -1; double ready_at = 0; bool opened = false;
      int fresh = 0, moving = 0; double before_open = 0, copied_us = 0, worst = 0, err = 0; int made = 0;
      const double open_us = 100000, stop_us = 100000 + std::min(900000.0, 0.8 * length / speed * 1e6);
      double next_touch = 0;
      for (double t = 0; t < stop_us; t += s.period) {
        while (next_touch <= t) { motion.follow(static_cast<int>(speed * next_touch / 1e6), static_cast<uint32_t>(next_touch) + 1000); next_touch += 8000; }
        if (!opened && t >= open_us) { opened = true; motion.open(); holds[0].changed(1); holds[1].changed(1); }
        bool is_fresh = false;
        if (waiting >= 0 && ready_at <= t) { shown = waiting; waiting = -1; is_fresh = true; }
        if (opened && t > open_us + 60000) { ++moving; if (is_fresh) ++fresh; }
        if (waiting >= 0) continue;
        const int place = motion.next(static_cast<uint32_t>(t) + 1000);
        const int k = shown == 0 ? 1 : 0;
        const int at = better && along ? place_in(k, place, made ? last : (place > 0 ? -4 : 0), length) : place;
        if (made && at == last && !(opened && last == 0)) continue;
        compose_rows(frame, panel, way, std::max(0, at), a.data(), b.data(), opened && at * 2 > length ? b.data() : a.data(), Moving());
        parts_of(frame, shape, a.data(), b.data(), picture);
        holds[k].plan(shape, picture, plan, spare, rest);
        double px = 0; for (uint32_t c = 0; c < plan.count; ++c) px += plan.copies[c].w * plan.copies[c].h;
        const double us = px / s.mpx + plan.count * 40 + 300;
        holds[k].done(shape, picture, plan.layout);
        waiting = k; ready_at = t + us; last = at; ++made; if (made > 2) { copied_us += us; worst = std::max(worst, us); err = std::max(err, std::fabs(double(place - at))); }
        if (!opened) before_open += us;
      }
      std::printf("%s|%d|%d|%d|%d|%.0f|%.0f|%.0f\n", s.name, w, better, speed, moving ? 100 * fresh / moving : 0, made > 2 ? copied_us / (made - 2) : 0, before_open, err);
      (void)worst;
    }
  }
}
`});
if (out === null) process.exit(0);
const rows = new Map(out.trim().split('\n').map((line) => {
  const [panel, way, better, speed, fresh, us, before, off] = line.split('|');
  return [`${panel} ${way} ${speed} ${better}`, {fresh: +fresh, us: +us, before: +before, off: +off}];
}));
if (process.env.LOOK) for (const [name, row] of rows) console.log(name, JSON.stringify(row));
const at = (panel, way, speed, better = 1) => rows.get(`${panel} ${way} ${speed} ${better}`);
// Up on a panel that stands upright (V2, Waveshare 5), and to the side on one
// that lies (4B): the ways along the rows.
for (const panel of ['V2', 'WS5']) {
  assert.ok(at(panel, 2, 200).fresh >= 98, `${panel}: a slow page has a new picture every time`);
  assert.ok(at(panel, 2, 500).fresh >= 88, `${panel}: once all is laid out anew in the middle`);
  assert.ok(at(panel, 2, 200, 0).fresh < 65, 'which is what it was without the places of its own');
  assert.ok(at(panel, 2, 200).before < 65000, `${panel}: two whole copies before the page is drawn, no more`);
  assert.ok(at(panel, 0, 500).fresh >= 98 && at(panel, 0, 500).off === 0, `${panel}: to the side as before`);
}
for (const speed of [200, 500, 1200]) {
  assert.ok(at('4B', 0, speed).fresh >= 98 && at('4B', 0, speed).us < 3000, `4B at ${speed} px/s`);
}
for (const [name, row] of rows) assert.ok(row.off <= 3, `${name}: ${row.off} pixels behind`);
console.log('P4 work pages: a new picture every time while a finger pulls slowly, and at most three pixels behind it');
