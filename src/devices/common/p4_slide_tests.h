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

enum class What : uint8_t { Ring, Sideways, Upright, Card, Copies };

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

// To be raised with every change to how the pieces are sent or tested.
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

// What is stored holds for this firmware, too.
inline bool still_true(const Tested& tested, uint32_t tests, uint32_t firmware) {
  if (tested.tests != tests || tested.count > kMostTrials) return false;
  return tested.firmware == firmware ||
         (tested.finished == kAllTested && tested.sideways >= 0 && tested.upright >= 0 && tested.copies && !tested.no_cards);
}

// The rows are to be tested at this start. `kept`: `tested` is still true.
inline bool rows_due(const Tested& tested, bool kept) {
  return !kept || ((!tested.finished || tested.sideways < 0 || tested.upright < 0) && tested.starts < kMostStarts &&
                   tested.stops < kMostStops);
}

// Notes each test before it runs. hooks: run(What, kind), by_timer(),
// panel_runs(), keep(), restart(); the last one does not come back.
template <typename Hooks>
void test_rows(Tested& tested, bool kept, uint32_t firmware, uint32_t period_us, int kinds, int upright_kinds, Hooks& hooks) {
  uint8_t starts = kept ? tested.starts : 0;
  while (starts < kMostStarts) {
    tested = Tested();
    tested.firmware = firmware;
    tested.period_us = period_us;
    tested.starts = ++starts;
    // The ring alone, looked after by the channel's own messages or, where
    // they do not come, by a timer.
    bool looked_after = hooks.run(What::Ring, 0);
    if (!looked_after && hooks.by_timer()) {
      tested.by_timer = 1;
      looked_after = hooks.run(What::Ring, 0);
    }
    for (int kind = 0; kind < kinds && looked_after && tested.sideways < 0; ++kind) {
      if (hooks.run(What::Sideways, kind)) tested.sideways = kind;
    }
    for (int kind = 0; kind < kinds && tested.sideways >= 0 && tested.upright < 0; ++kind) {
      if ((upright_kinds >> kind & 1) && hooks.run(What::Upright, kind)) tested.upright = kind;
    }
    const bool passed = tested.sideways >= 0 && tested.upright >= 0;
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
  else tested.no_cards = 1;
  if (broken < What::Card) tested.sideways = tested.upright = -1;
  return true;
}

}  // namespace p4_slide_tests
