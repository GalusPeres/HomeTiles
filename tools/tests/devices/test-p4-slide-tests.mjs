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
  bool waits = false;      // a test found the DMA waiting for its messages
  bool timed = false;      // by the timer now
  bool few = false;        // a chip known to take few pieces only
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
        panel.timed = tested.by_timer != 0;
        const int result = panel.answer(panel.starts, what, kind);
        if (result == -1) throw Reset();
        if (result == -2) { panel.hangs = true; trial.stopped = 1; return false; }
        trial.ok = result == 1;
        trial.pictures = 16;
        trial.rescued = result != 1 && panel.waits;
        return result == 1;
      }
      bool by_timer() { return true; }
      bool whole() { return true; }
      bool few_pieces() { return panel.few; }
      bool panel_runs() { return !panel.hangs; }
      void keep() { tested.tests = panel.version; panel.stored = tested; panel.has = true; }
      void restart() { throw Reset(); }
    } hooks{*this, tested};
    try {
      if (rows_due(tested, kept)) {
        static constexpr uint8_t order[] = {0, 4, 5, 3, 1, 2};
        test_rows(tested, kept, firmware, 14564, order, 6, 0x3D, hooks);
      }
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
  // The ESP32-P4 v3.2: the DMA stands after a few pieces, the panel goes on
  // with the driver's picture. Every other way is tried within one start.
  const auto newer = [](int runs) {
    Panel panel;
    panel.answer = [runs](int, What what, int kind) { return what >= What::Long ? 0 : kind == runs ? 1 : 0; };
    return panel;
  };
  for (int runs : {3, 4, 5}) {
    Panel panel = newer(runs);
    if (!panel.start(1) || !panel.rows() || panel.stored.sideways != runs || panel.stored.upright != runs || panel.stored.by_timer) return fail("another way");
    if (whole_rows(panel.stored) != -1) return fail("whole rows are not needed then");
    if (panel.stored.count + 2 > kMostTrials) return fail("no room for the copies");
    const int tests = panel.tests;
    if (!panel.start(1) || panel.tests != tests) return fail("another way is kept");
  }
  // One that goes to the side only in long steps: up and down needs a finer one.
  Panel coarse; coarse.answer = [](int, What, int kind) { return kind == 1 || kind == 2 ? 1 : 0; };
  if (!coarse.start(1) || coarse.stored.sideways != 1 || coarse.stored.upright != 2) return fail("long steps");
  // Its messages do not come, and only the fourth way runs: with the timer.
  Panel timer; timer.waits = true;
  timer.answer = [&](int, What, int kind) { return kind == 3 && timer.timed ? 1 : 0; };
  if (!timer.start(1) || !timer.rows() || !timer.stored.by_timer || timer.stored.sideways != 3) return fail("another way by the timer");
  // The manual's way comes right after the driver's.
  Panel told = newer(kGrouped);
  if (!told.start(1) || told.stored.trials[2].kind != kGrouped || told.stored.count != 5) return fail("the manual's way first");
  // None of them: all are asked, then a few long pieces and whole rows, these
  // also with the bridge told of them.
  for (int runs : {-1, 0, static_cast<int>(kGrouped)}) {
    const int whole = runs >= 0;
    Panel none; none.answer = [runs](int, What what, int kind) { return what == What::Whole && kind == runs ? 1 : 0; };
    if (!none.start(1) || none.rows() || none.stored.count != (runs ? 11U : 10U) || !none.stored.finished) return fail("no ring at all");
    if (whole_rows_grouped(none.stored) != (runs == kGrouped)) return fail("whole rows in a group");
    if (none.stored.trials[7].what != static_cast<uint8_t>(What::Long) || whole_rows(none.stored) != whole) return fail("what is left");
    if (rows_due(none.stored, true)) return fail("not again with this firmware");
    // Whole rows that stop the panel later: given up at the third stop.
    if (stopped(none.stored, What::Whole) || stopped(none.stored, What::Whole) || whole_rows(none.stored) != whole) return fail("two stops of whole rows");
    if (!stopped(none.stored, What::Whole) || whole_rows(none.stored) != 0) return fail("whole rows given up");
  }
  // Pictures put together in memory where no ring runs: everything goes that way,
  // and what works stays known after an update.
  for (bool few : {false, true}) {
    Panel work; work.few = few; work.answer = [](int, What what, int) { return what == What::Work ? 1 : 0; };
    if (!work.start(1) || !work_pages(work.stored) || work.stored.starts != 1) return fail("work pages");
    // A chip that is known to need them is not asked for a ring it stops at.
    if (few != (work.tests == 1) || asked_first(work.stored, few) != true || asked_first(work.stored, !few)) return fail("work pages first");
    work.stored.finished = kAllTested;
    const int asked = work.tests;
    if (!work.start(1) || !work.start(2) || work.tests != asked) return fail("work pages are asked for once");
    if (stopped(work.stored, What::Work) || stopped(work.stored, What::Work) || !work_pages(work.stored)) return fail("two stops of the work pages");
    if (!stopped(work.stored, What::Work) || work_pages(work.stored) || rows_due(work.stored, true)) return fail("the work pages are given up");
  }
  // They do not run there either: then as without them.
  { Panel other; other.few = true; other.answer = [](int, What what, int kind) { return what == What::Whole && kind == kGrouped ? 1 : 0; };
    if (!other.start(1) || work_pages(other.stored) || !whole_rows_grouped(other.stored) || other.stored.trials[0].what != static_cast<uint8_t>(What::Work)) return fail("whole rows after the work pages"); }
  Tested full = good.stored; full.count = kMostTrials; give_up(full, What::Whole);
  if (whole_rows(good.stored) != -1 || whole_rows(full) != 0 || full.count != kMostTrials) return fail("noted also where no place is left");
  for (uint32_t pieces : {900U, 1000U, 720U, 7U, 1U, 997U}) {
    const uint32_t of = joined(pieces);
    if (!of || pieces % of || (pieces == 900 && of != 9) || (pieces == 1000 && of != 8)) return fail("whole long pieces");
  }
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
console.log('P4 slide tests: a chip that stops at the first way is asked for the others, an interrupted or failed one is made again, a panel that cannot is left alone after three starts');
