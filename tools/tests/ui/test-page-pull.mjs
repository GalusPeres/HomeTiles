// A slow swipe was not taken, and the finger had to go some way before the
// page went along (user 2026-12-23 on v0.9.12b27, "beim S3 noch viel
// schlimmer"). Taken after 140 to 610 ms on the V2 and 290 to 430 on the S3:
// touches that start in the head waited for a whole swipe's distance, and the
// V2's points came 40 ms late. page_pull.h goes by the chip's own points.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({
  label: 'page pull',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include "src/ui/navigation/page_pull.h"
using page_slide::Pull;
using Way = Pull::Way;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
struct Panel { int tap, slow, step_ms; };
int main() {
  for (const Panel& p : {Panel{20, 12, 10}, Panel{13, 8, 10}}) {
    // Steady fingers of every speed, both ways: taken two points after the
    // distance, in the right direction.
    for (int speed : {40, 60, 100, 150, 300, 1000, 3000}) for (int side : {-1, 1}) for (bool upright : {false, true}) {
      Pull pull;
      pull.begin(500, 300, p.tap, p.slow);
      int taken = -1;
      for (int ms = p.step_ms; ms < 1000 && taken < 0; ms += p.step_ms) {
        const int gone = side * speed * ms / 1000;
        pull.add(upright ? 501 : 500 + gone, upright ? 300 + gone : 302, ms);
        if (pull.way() != Way::None) taken = ms;
      }
      const int reaches = 1000 * p.slow / speed;
      CHECK(taken > 0 && taken <= (reaches < 120 ? 120 : reaches) + 3 * p.step_ms);
      CHECK(pull.way() == (upright ? side < 0 ? Way::Up : Way::Down : side < 0 ? Way::Left : Way::Right));
    }
    // A finger that rests and trembles, over a long press: never.
    { Pull pull; pull.begin(100, 100, p.tap, p.slow);
      for (int ms = 10; ms < 2000; ms += 10) { pull.add(100 + ms / 10 % 7 - 3, 100 - ms / 10 % 5 + 2, ms); CHECK(pull.way() == Way::None); } }
    // A quick tap that rolls short of a tap's distance: none.
    { Pull pull; pull.begin(100, 100, p.tap, p.slow);
      for (int ms = 10; ms < 120; ms += 10) { pull.add(100 + (p.tap - 1) * ms / 110, 100, ms); CHECK(pull.way() == Way::None); } }
    // The chip's jump right before the lift is one point only.
    { Pull pull; pull.begin(100, 100, p.tap, p.slow); for (int ms = 10; ms < 200; ms += 10) pull.add(101, 100, ms); pull.add(120, 104, 200); CHECK(pull.way() == Way::None); }
    // There and back again is no pull.
    { Pull pull; pull.begin(100, 100, p.tap, p.slow); pull.add(130, 100, 150); pull.add(70, 100, 160); CHECK(pull.way() == Way::None); pull.add(60, 100, 170); CHECK(pull.way() == Way::Left); }
    // Diagonal: neither sideways nor up and down (the head's card is pulled down).
    { Pull pull; pull.begin(100, 100, p.tap, p.slow); for (int i = 1; i < 60; ++i) { pull.add(100 + i, 100 + i, 150 + i * 10); CHECK(pull.way() == Way::None); } }
    // The next touch starts anew.
    { Pull pull; pull.begin(0, 0, p.tap, p.slow); pull.add(50, 0, 10); pull.add(60, 0, 20); CHECK(pull.way() == Way::Right); pull.begin(60, 0, p.tap, p.slow); CHECK(pull.way() == Way::None && pull.places() == 0); }
  }
  // The S3's chip keeps a slow finger in its place, then moves on in steps.
  { Pull pull; pull.begin(300, 60, 13, 8); int taken = 0;
    const int steps[] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 5, 5, 5, 9, 9, 9, 14, 14};
    for (int i = 0; i < 20 && !taken; ++i) { pull.add(300 - steps[i], 60, 10 * (i + 1)); if (pull.way() == Way::Left) taken = 10 * (i + 1); }
    CHECK(taken == 170); CHECK(pull.places() == 3 && pull.place(0).dx == 0 && pull.place(2).dx == -9 && pull.place(2).ms == 160); }
  std::printf("ok\n");
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), 'ok');

const read = (file) => fs.readFileSync(new URL(`../../../${file}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const manager = read('src/ui/ui_manager.cpp');
const body = (name) => manager.slice(manager.indexOf(name), manager.indexOf('\n}\n', manager.indexOf(name)));
// Everywhere a page swipe can start, in the head too.
assert.match(body('void UIManager::processHeadPullMotion('), /if \(access_page_swipe && \(pulledSideways\(released\) \|\|/);
assert.match(body('void UIManager::processPageSwipeMotion('), /if \(same_tab && \(pulled \|\|/);
assert.match(body('bool UIManager::slideHome('), /if \(released \|\| touch_pull\.way\(\) != pull\) \{/);
// Only the chip's new points count, and only of a touch that is watched.
assert.match(body('void UIManager::noteTouchPull('), /!touch_watched \|\| !touch_sample::recent\(sample, micros\(\), 60000\) \|\| sample\.us == touch_pull_us\) return;/);
assert.match(read('src/ui/shared/touch_rules.h'), /constexpr int kPullSlop = popup_layout::scale\(12\);/);
console.log('a slow finger pulls the page along from the start');
