// Push buttons and rotary encoders on free GPIOs (src/io/input_gestures.h):
// short, double and long press, contact bounce, clicks of an encoder, and the
// order of presses when a drawn frame held the loop up. Runs on the host.
import assert from 'node:assert/strict';

import {compileAndRun} from '../../lib/cpp-host.mjs';

const output = compileAndRun({label: 'Input gestures', harness: String.raw`
#include <cstdio>
#include <string>
#include "src/io/input_gestures.h"
using namespace input_gestures;
int failed = 0;
void check(const std::string& got, const std::string& want, const char* what) {
  if (got != want) { std::printf("FAILED %s: got '%s', want '%s'\n", what, got.c_str(), want.c_str()); failed = 1; }
}
std::string events(Button& button, uint32_t now) {
  std::string out;
  for (Event e = button.next(now); e != Event::None; e = button.next(now)) { if (!out.empty()) out += ' '; out += name(e); }
  return out;
}
int main() {
  // 1. A short press is reported once no second one can follow.
  { Button b; b.edge(true, 1000); check(events(b, 1050), "", "while held");
    b.edge(false, 1100); check(events(b, 1390), "", "a second press may still come");
    check(events(b, 1400), "press", "short"); check(events(b, 5000), "", "once"); }
  // 2. Two presses in a row: reported with the second one, no press besides.
  { Button b; b.edge(true, 0); b.edge(false, 80); b.edge(true, 200); check(events(b, 200), "double_press", "double");
    b.edge(false, 260); check(events(b, 5000), "", "nothing after it"); }
  // 3. Too slow for a double press: two presses.
  { Button b; b.edge(true, 0); b.edge(false, 80); b.edge(true, 500); b.edge(false, 560); check(events(b, 2000), "press press", "two single ones"); }
  // 4. Held: reported while still held, nothing on the release.
  { Button b; b.edge(true, 0); check(events(b, 599), "", "not yet"); check(events(b, 600), "long_press", "long");
    check(events(b, 3000), "", "once"); b.edge(false, 3100); check(events(b, 9000), "", "release"); }
  // 5. The loop was held up: the edges come late, but with their own times.
  { Button b; b.edge(true, 0); b.edge(false, 60); b.edge(true, 160); b.edge(false, 220); check(events(b, 900), "double_press", "late double"); }
  { Button b; b.edge(true, 0); b.edge(false, 60); b.edge(true, 700); b.edge(false, 1400); check(events(b, 1500), "press long_press", "late press and long"); }
  // An edge may be newer than the time the loop looked at the clock.
  { Button b; b.edge(true, 1000); check(events(b, 995), "", "clock before the edge"); b.edge(false, 1050); check(events(b, 1040), "", "still before");
    check(events(b, 1350), "press", "then as usual"); }
  // 6. Held already at the start: no event for its release.
  { Button b; b.edge(false, 100); check(events(b, 9000), "", "release without a press"); b.edge(true, 9100); b.edge(false, 9150); check(events(b, 9500), "press", "the next one counts"); }
  // 7. The millisecond clock wraps after 49 days.
  { Button b; b.edge(true, 0xFFFFFFF0u); b.edge(false, 0x20u); check(events(b, 0x20u + 299), "", "wrap, waiting"); check(events(b, 0x20u + 300), "press", "wrap"); }
  // 8. Contacts bounce: one edge per press, a spike is none.
  { Debounce d; d.reset(false); int edges = 0;
    for (bool level : {true, false, true, false, true, true, true, true, true, true}) edges += d.sample(level);
    if (edges != 1 || !d.pressed()) { std::printf("FAILED bounce: %d edges\n", edges); failed = 1; }
    for (bool level : {false, true, false, false, true, true, true}) edges += d.sample(level);
    if (edges != 1 || !d.pressed()) { std::printf("FAILED spike: %d edges\n", edges); failed = 1; } }
  // 9. Encoder clicks: four counts each, both ways, in any portions.
  { Encoder e; int32_t right = 0, left = 0; uint32_t t = 0;
    for (int i = 0; i < 12; ++i) right += e.add(1, 4, t += 5);
    for (int i = 0; i < 4; ++i) left += e.add(-3, 4, t += 5);
    if (right != 3 || left != -3) { std::printf("FAILED clicks: %d %d\n", (int)right, (int)left); failed = 1; }
    if (e.add(22, 4, t += 5) != 5 || e.add(2, 4, t += 5) != 1) { std::printf("FAILED a fast turn keeps its rest\n"); failed = 1; } }
  { Encoder e; if (e.add(2, 2, 0) != 1 || e.add(-1, 1, 5) != -1) { std::printf("FAILED other encoders\n"); failed = 1; } }
  // 10. Bounce counts forth and back and makes no click.
  { Encoder e; int32_t clicks = 0; uint32_t t = 0; for (int c : {1, -1, 1, -1, 1, 1, 1, -1, 1, 1}) clicks += e.add(c, 4, t += 1);
    if (clicks != 1) { std::printf("FAILED encoder bounce: %d\n", (int)clicks); failed = 1; } }
  // 11. A lost edge: after a rest the next click comes at its detent again.
  { Encoder e; e.add(3, 4, 0); for (uint32_t t = 10; t <= 300; t += 10) e.add(0, 4, t);
    if (e.add(3, 4, 310) != 0 || e.add(1, 4, 315) != 1) { std::printf("FAILED lost edge\n"); failed = 1; } }
  std::printf("%s %s %s %s %s", name(Event::Press), name(Event::DoublePress), name(Event::LongPress), name(Event::TurnLeft), name(Event::TurnRight));
  return failed;
}
`});
if (output !== null) {
  assert.equal(output.trim(), 'press double_press long_press turn_left turn_right', 'the event types Home Assistant knows');
}
console.log('Buttons and encoders report what was done with them');
