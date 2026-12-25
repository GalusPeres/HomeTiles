// The self-test of a sliding page (p4_slide_tests.h): one start that ends in
// the middle of it, or one test that fails, must not take the fixed head away
// until the next firmware (V2 b22, 2026-12-23).
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({
  label: 'P4 slide tests',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <functional>
#include "src/devices/common/p4_slide_tests.h"
using namespace p4_slide_tests;
struct Reset {};
struct Panel {
  Tested stored;           // NVS
  bool has = false;
  int starts = 0;
  int tests = 0;
  uint32_t version = 1;    // of the tests
  std::function<int(int, What, int)> answer;  // start, what, kind: 1 ok, 0 no, -1 the start ends, -2 the panel hangs
  bool hangs = false;
  // One start of the firmware; false: it ended early.
  bool start(uint32_t firmware) {
    ++starts;
    hangs = false;
    Tested tested = has ? stored : Tested();
    bool kept = has && still_true(tested, version, firmware);
    struct Hooks {
      Panel& panel; Tested& tested;
      bool run(What what, int kind) {
        if (tested.count >= kMostTrials) return false;
        Trial& trial = tested.trials[tested.count++];
        trial.what = static_cast<uint8_t>(what);
        trial.kind = static_cast<uint8_t>(kind);
        keep();
        ++panel.tests;
        const int result = panel.answer(panel.starts, what, kind);
        if (result == -1) throw Reset();
        if (result == -2) { panel.hangs = true; trial.stopped = 1; return false; }
        trial.ok = result == 1;
        trial.pictures = 16;
        return result == 1;
      }
      bool by_timer() { return true; }
      bool panel_runs() { return !panel.hangs; }
      void keep() { tested.tests = panel.version; panel.stored = tested; panel.has = true; }
      void restart() { throw Reset(); }
    } hooks{*this, tested};
    try {
      if (rows_due(tested, kept)) test_rows(tested, kept, firmware, 14564, 4, 13, hooks);
    } catch (const Reset&) { return false; }
    return true;
  }
  bool rows() const { return stored.finished && stored.sideways >= 0 && stored.upright >= 0; }
};
int fail(const char* what) { std::puts(what); return 1; }
int main() {
  Panel good; good.answer = [](int, What, int) { return 1; };
  if (!good.start(1) || !good.rows() || good.tests != 3) return fail("good panel");
  if (!good.start(1) || good.tests != 3) return fail("tested once only");
  if (!good.start(2) || good.tests != 6 || good.stored.starts != 1) return fail("a new firmware tests what is not finished again");
  // Everything can be done, the copies and cards too: never again, whatever
  // firmware comes, until the tests are other ones.
  good.stored.finished = kAllTested; good.stored.copies = 1;
  if (!good.start(3) || !good.start(4) || good.tests != 6) return fail("a panel that can is not tested after an update");
  Panel other = good; other.version = 2;
  if (!other.start(4) || other.tests != 9) return fail("other tests are made");
  for (int missing = 0; missing < 2; ++missing) {
    Panel some = good;
    if (missing) some.stored.no_cards = 1; else some.stored.copies = 0;
    if (!some.start(2) || some.tests != 6) return fail("the same firmware knows it");
    if (!some.start(5) || some.tests != 9) return fail("one that cannot do all is tested with every firmware");
  }
  // A reset at every place of the first start: the next one tests anew.
  for (int at = 1; at <= 3; ++at) {
    Panel panel; int asked = 0;
    panel.answer = [&](int, What, int) { return ++asked == at ? -1 : 1; };
    if (panel.start(1) || !panel.start(1) || !panel.rows()) return fail("a start that ended early");
  }
  // One failed test, or a panel that hung once.
  for (int result : {0, -2}) for (int at = 1; at <= 3; ++at) {
    Panel panel; int asked = 0;
    panel.answer = [&](int, What, int) { ++asked; return asked == at ? result : panel.hangs ? 0 : 1; };
    for (int i = 0; i < 3; ++i) if (panel.start(1)) break;
    if (!panel.rows()) return fail("one failed test");
  }
  // A panel that cannot: three starts at most, then none of it for good.
  Panel bad; bad.answer = [&](int, What, int) { return -2; };
  int restarts = 0;
  while (!bad.start(1)) if (++restarts > 5) return fail("restarts without an end");
  if (restarts != 3 || bad.rows()) return fail("a panel that hangs");
  const int tests = bad.tests;
  if (!bad.start(1) || bad.tests != tests) return fail("given up for this firmware");
  Panel resets; resets.answer = [&](int, What, int) { return -1; };
  restarts = 0;
  while (!resets.start(1)) if (++restarts > 5) return fail("resets without an end");
  if (restarts != 3 || resets.rows()) return fail("a test that always resets");
  // Stops at a slide: the third takes the way away.
  Tested tested = good.stored;
  if (stopped(tested, What::Ring) || stopped(tested, What::Ring) || tested.sideways < 0) return fail("two stops");
  if (!stopped(tested, What::Ring) || tested.sideways >= 0 || rows_due(tested, true)) return fail("the third stop");
  std::puts("ok");
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), 'ok');
console.log('P4 slide tests: an interrupted or failed one is made again, a panel that cannot is left alone after three starts');
