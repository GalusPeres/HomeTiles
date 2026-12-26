#pragma once

#include <stdint.h>

// Which ways of sending a sliding page row by row this panel keeps up with
// (p4_dsi_page_slide.h). Tested once and kept in NVS: a panel that ran dry may
// show its picture beside its place until the next start, which then finds the
// answers there. One that can do everything is not asked again after an
// update, one that cannot is with every firmware.
//
// A start that ends in the middle of the tests (a reset while a console
// connects) or a test that fails says little on its own: the tests run at up
// to kMostStarts starts before the head moves along with its page. Pure, for
// the host test.
namespace p4_slide_tests {

// Long: the ring alone in a few long pieces. Whole: a page in whole rows, three
// pieces a picture and no ring. Work: pictures put together in memory
// (p4_work_pages.h), one or two pieces each.
enum class What : uint8_t { Ring, Sideways, Upright, Card, Copies, Long, Whole, Work };

// One test, as it is kept and logged. The second half says where the DMA
// stood when no picture came any more.
struct Trial {
  uint8_t what = 0;
  uint8_t kind = 0;
  uint8_t ok = 0;
  uint8_t dry = 0;
  uint8_t by_timer = 0;
  uint16_t lowest = 0;    // what the bridge still had at least, in 8 bytes
  uint32_t copy_us = 0;   // for one framebuffer
  uint16_t pictures = 0;
  uint16_t waits = 0;
  uint32_t longest_us = 0;
  uint32_t halves = 0;    // the channel's messages
  uint32_t ticks = 0;     // the timer's
  uint32_t signals = 0;   // the channel's events that may interrupt
  uint16_t rescued = 0;   // how often the test itself had to help the DMA on
  uint8_t stopped = 0;
  uint8_t channels_on = 0;
  uint16_t piece = 0;     // in the ring; 65535: elsewhere
  uint16_t marked = 0;    // pieces of the ring that may still be sent
  uint16_t row = 0;       // the next one for the ring
  uint16_t sent = 0;      // of the piece, in 8 bytes
  uint16_t left = 0;      // in the DMA's FIFO
  uint16_t bridge = 0;    // in the bridge's
  uint32_t events = 0;    // the channel's that nobody took
};

// To be raised with every change to how the pieces of a way that passed are
// sent or tested. More ways for panels that passed with none need no new number:
// those are asked again by every firmware.
constexpr uint32_t kVersion = 1;

constexpr uint32_t kMostTrials = 14;
constexpr uint32_t kRowsTested = 1;
constexpr uint32_t kAllTested = 2;
constexpr uint8_t kMostStarts = 3;
constexpr uint8_t kMostStops = 3;

struct Tested {
  uint32_t tests = 0;       // kVersion and the ESP-IDF's
  uint32_t firmware = 0;
  uint32_t finished = 0;
  uint32_t period_us = 0;
  uint32_t count = 0;
  int32_t sideways = -1;
  int32_t upright = -1;
  uint32_t copies = 0;
  uint32_t no_cards = 0;
  uint32_t pace = 0;        // of the copies (p4_frame_copier.h)
  uint8_t paces_tried = 0;
  uint8_t starts = 0;       // that began to test the rows
  uint8_t stops = 0;        // of the panel at a slide, afterwards
  uint8_t copy_starts = 0;  // that began to test the copies
  uint32_t by_timer = 0;
  Trial trials[kMostTrials];
};

// Whether that way was tried last with success: 1 it can, 0 it cannot, -1 not
// tried.
inline int outcome(const Tested& tested, What what) {
  for (uint32_t i = tested.count < kMostTrials ? tested.count : kMostTrials; i-- > 0;) {
    if (tested.trials[i].what == static_cast<uint8_t>(what)) return tested.trials[i].ok ? 1 : 0;
  }
  return -1;
}
// Everything goes over the work pages there, nothing else is needed.
inline bool work_pages(const Tested& tested) { return outcome(tested, What::Work) == 1; }

// What is stored holds for this firmware, too.
inline bool still_true(const Tested& tested, uint32_t tests, uint32_t firmware) {
  if (tested.tests != tests || tested.count > kMostTrials) return false;
  return tested.firmware == firmware ||
         (tested.finished == kAllTested && !tested.no_cards &&
          (work_pages(tested) || (tested.sideways >= 0 && tested.upright >= 0 && tested.copies)));
}

// The work pages were tried first where the chip takes few pieces, and only
// there: a build that has another one try them leaves no answer behind.
inline bool asked_first(const Tested& tested, bool few_pieces) {
  return !tested.count || (tested.trials[0].what == static_cast<uint8_t>(What::Work)) == few_pieces;
}

// The rows are to be tested at this start. `kept`: `tested` is still true.
inline bool rows_due(const Tested& tested, bool kept) {
  return !kept || ((!tested.finished || (!work_pages(tested) && (tested.sideways < 0 || tested.upright < 0))) &&
                   tested.starts < kMostStarts && tested.stops < kMostStops);
}

// How many of the ring's pieces go together for What::Long: a picture is a
// whole number of them.
constexpr uint32_t joined(uint32_t pieces) {
  uint32_t of = 8;
  while (of < pieces && pieces % of) ++of;
  return of < pieces ? of : pieces;
}

// The kind whose pieces the bridge is told of (p4_dsi_page_slide.cpp).
constexpr uint8_t kGrouped = 4;

// A page in whole rows: 1 it can, 0 it cannot, -1 not tried.
inline int whole_rows(const Tested& tested) { return outcome(tested, What::Whole); }
// It can where the bridge is told of its two or three pieces.
inline bool whole_rows_grouped(const Tested& tested) {
  for (uint32_t i = 0; i < tested.count && i < kMostTrials; ++i) {
    const Trial& trial = tested.trials[i];
    if (trial.what == static_cast<uint8_t>(What::Whole) && trial.ok) return trial.kind == kGrouped;
  }
  return false;
}
inline void give_up(Tested& tested, What what) {
  for (uint32_t i = 0; i < tested.count && i < kMostTrials; ++i) {
    if (tested.trials[i].what == static_cast<uint8_t>(what)) tested.trials[i].ok = 0;
  }
  if (outcome(tested, what) == 0) return;
  Trial& trial = tested.trials[tested.count < kMostTrials ? tested.count++ : kMostTrials - 1];
  trial = Trial();
  trial.what = static_cast<uint8_t>(what);
  trial.stopped = 1;
}

// The ring alone, looked after by the channel's own messages or, where they do
// not come, by a timer.
template <typename Hooks>
bool ring_runs(Tested& tested, int kind, bool first, Hooks& hooks) {
  tested.by_timer = 0;
  if (hooks.run(What::Ring, kind)) return true;
  // Where the DMA stands and waits for nobody a timer cannot help either
  // (ESP32-P4 v3.2, 2026-12-25: after six of the ring's pieces).
  if (!first && !(tested.count && tested.trials[tested.count - 1].rescued)) return false;
  if (!hooks.by_timer()) return false;
  tested.by_timer = 1;
  if (hooks.run(What::Ring, kind)) return true;
  tested.by_timer = 0;
  return false;
}

// Notes each test before it runs. `order`: the kinds, the best one first;
// `upright_kinds`: a bit for each that can go up and down. hooks:
// run(What, kind), by_timer(), whole(), few_pieces(), panel_runs(), keep(),
// restart(); the last one does not come back.
template <typename Hooks>
void test_rows(Tested& tested, bool kept, uint32_t firmware, uint32_t period_us, const uint8_t* order, int kinds, int upright_kinds,
               Hooks& hooks) {
  uint8_t starts = kept ? tested.starts : 0;
  while (starts < kMostStarts) {
    tested = Tested();
    tested.firmware = firmware;
    tested.period_us = period_us;
    tested.starts = ++starts;
    // A chip that is known to stop at many pieces is not asked for them: the
    // panel would stop at each, and start once more afterwards.
    if (hooks.few_pieces() && hooks.run(What::Work, kGrouped)) {
      tested.finished = kRowsTested;
      hooks.keep();
      return;
    }
    // The first kind whose ring runs; those before it need not be asked again.
    int first = 0;
    while (first < kinds && !ring_runs(tested, order[first], first == 0, hooks)) ++first;
    for (int i = first; i < kinds && tested.sideways < 0; ++i) {
      if (hooks.run(What::Sideways, order[i])) tested.sideways = order[i];
    }
    for (int i = first; i < kinds && tested.sideways >= 0 && tested.upright < 0; ++i) {
      if ((upright_kinds >> order[i] & 1) && hooks.run(What::Upright, order[i])) tested.upright = order[i];
    }
    // No ring at all: whether it is the number of pieces says a ring of a few.
    if (first == kinds) hooks.run(What::Long, order[0]);
    // What is left then has to be true, too: the page with its head.
    if (tested.sideways < 0 && hooks.whole() && !hooks.run(What::Whole, order[0])) hooks.run(What::Whole, kGrouped);
    if (tested.sideways < 0 && !hooks.few_pieces()) hooks.run(What::Work, kGrouped);
    const bool passed = work_pages(tested) || (tested.sideways >= 0 && tested.upright >= 0);
    if (!hooks.panel_runs()) {
      // Nothing but a restart brings its picture back.
      tested.sideways = tested.upright = -1;
      if (starts >= kMostStarts) tested.finished = kAllTested;
      hooks.keep();
      hooks.restart();
      return;
    }
    if (!passed && starts < kMostStarts) continue;
    // What works is kept before the rest is tried.
    tested.finished = kRowsTested;
    hooks.keep();
    return;
  }
}

// The panel stopped at a slide. True: this way is given up now.
inline bool stopped(Tested& tested, What broken) {
  if (tested.stops < 255) ++tested.stops;
  if (tested.stops < kMostStops) return false;
  if (broken == What::Copies) tested.copies = 0;
  else if (broken == What::Whole || broken == What::Work) give_up(tested, broken);
  else tested.no_cards = 1;
  if (broken < What::Card) tested.sideways = tested.upright = -1;
  return true;
}

}  // namespace p4_slide_tests
