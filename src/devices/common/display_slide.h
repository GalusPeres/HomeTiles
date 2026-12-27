#pragma once

#include <stdint.h>

#include "src/ui/navigation/page_way.h"

// The page that follows the finger (page_slide.h) and the panel under it, the
// same for every board: the UI asks here, and whatever drives the panel has
// told how. A board has nothing of its own for it: the P4's shared display
// layer registers itself for all of its boards (p4_dsi_slide_engine.h). Until
// something did, or where a panel cannot, the pages turn at once.
// A driver offers it and is asked for it at the start: what it needs is
// allocated then, and a P4 goes through its trial once (p4_slide_tests.h). It
// moves the lists, too (list_glide.h); whether the pages go with the finger is
// a switch in Settings > Display.
// The loop's task only.
namespace display_slide {

struct Engine {
  // The panel is free and can move a page that way.
  bool (*ready)(PageWay way) = nullptr;
  // `head`: the height of the head that stays; `strip`: how far the page may
  // come in before it is drawn, cleared to `background`; `edge`: the rim of a
  // page that is pushed away. From here on the UI draws out of sight.
  bool (*begin)(PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge) = nullptr;
  // Where the finger was at that time. `alone`: there, without a finger.
  void (*follow)(int32_t distance, uint32_t us, bool alone) = nullptr;
  // The new page is drawn: it may come in all the way.
  void (*open)() = nullptr;
  // The finger let go: on to the new page or back.
  void (*settle)(bool forward, int32_t speed) = nullptr;
  bool (*settled)() = nullptr;
  void (*end)(bool forward) = nullptr;
  bool (*active)() = nullptr;
  void (*report)(uint32_t& pictures, uint32_t& longest_us, uint32_t& late) = nullptr;
  // Once per loop pass; may be null.
  void (*service)() = nullptr;
  // The page that came in is shown from copies of it, too: until the slide ends
  // nothing may be drawn into it. May be null.
  bool (*still)() = nullptr;
  // Lists, too: begin() asks list_window().
  bool lists = false;
};

// A list that is scrolled, on the same engine (list_glide.h): the panel shows
// the part of it that is wanted out of a memory of its own, so a step needs
// only the rows that come in. The window lies on the screen, its edges on
// whole pixels of four. `alone`: beside it nothing but its background shows, so
// it may as well reach from one side of the screen to the other.
struct ListWindow {
  int32_t x = 0, y = 0, w = 0, h = 0;
  bool alone = false;
};
struct ListRing {
  ListWindow window;  // as the driver took it
  // Rows of the list the memory holds, more than the window shows. Row n lies
  // where row n + rows did.
  int32_t rows = 0;
  // Pixels of the window into the memory: `x` from its left edge, `row` of the
  // list. Packed rows.
  bool (*write)(int32_t x, int32_t row, int32_t w, int32_t h, const uint16_t* pixels) = nullptr;
  // The same beside the CPU (display_flush_gate.h); null or false: write() it.
  bool (*write_beside)(int32_t x, int32_t row, int32_t w, int32_t h, const uint16_t* pixels) = nullptr;
  bool (*written)() = nullptr;
  void (*finish)() = nullptr;
  // From the next picture on the window begins with that row of the list. Until
  // the first one the screen is shown as it was. Once for every frame that
  // wrote something, also at the same place.
  void (*show)(int32_t top) = nullptr;
  // The panel reads that one, and nothing of the one before any more.
  bool (*taken)() = nullptr;
  // False: the panel stopped, the driver has it back. May be null.
  bool (*alive)() = nullptr;
  // For a driver that copies the screen beside the window, too: that part of it
  // was drawn. Before the show() of the same frame. May be null.
  void (*beside)(int32_t x, int32_t y, int32_t w, int32_t h) = nullptr;
  // How long before a picture begins the driver has to know its rows; null: at
  // its beginning.
  uint32_t (*early_us)() = nullptr;
};

namespace detail {
inline Engine g_engine;
inline bool g_only_pulled = false;
inline const ListWindow* g_window = nullptr;
inline ListRing g_ring;
inline void (*g_let_go)() = nullptr;
inline bool (*g_start)() = nullptr;
inline void (*g_hide)(bool on) = nullptr;
}

// For the drivers, once the panel runs. `start` gets everything ready and
// calls use() where the panel can. False: not at this moment, ask again.
inline void offer(bool (*start)()) { detail::g_start = start; }
inline void use(const Engine& engine) { detail::g_engine = engine; }
inline bool available() { return detail::g_engine.ready != nullptr; }
// Not known to be impossible: the setting is there.
inline bool offered() { return detail::g_start || available(); }
// At the start and once per loop pass, until the driver had time for it.
inline void want() {
  if (detail::g_start && detail::g_start()) detail::g_start = nullptr;
}
// A trial that cannot keep the picture on show, or a panel that did not keep up
// with one: `hide` turns the light off and on again.
inline void hide_trials(void (*hide)(bool on)) { detail::g_hide = hide; }
inline void trials(bool on) {
  if (detail::g_hide) detail::g_hide(on);
}

// A page, too, needs the panel: a list that only rests there lets go of it.
inline void let_go_with(void (*let_go)()) { detail::g_let_go = let_go; }
inline bool ready(PageWay way) {
  if (!available()) return false;
  if (detail::g_ring.rows && detail::g_let_go) detail::g_let_go();
  return detail::g_engine.ready(way);
}
// `only_pulled`: there is no page beyond this one, it only gives way a little
// (page_slide.h). The UI goes on in the page on show, so what changes there
// moves along; the other framebuffer holds nothing but the cleared strip.
inline bool begin(PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge, bool only_pulled = false) {
  detail::g_only_pulled = only_pulled;
  detail::g_ring = ListRing();
  return available() && detail::g_engine.begin(way, head, strip, background, edge);
}
// A list instead of a page. The UI goes on in the page on show here, too:
// whatever ends it, that one stays. False: not on this panel, or not now.
inline bool lists() { return available() && detail::g_engine.lists; }
inline bool begin_list(const ListWindow& window) {
  if (!lists() || !detail::g_engine.ready(PageWay::FromBelow)) return false;
  detail::g_only_pulled = true;
  detail::g_window = &window;
  detail::g_ring = ListRing();
  const bool begun = detail::g_engine.begin(PageWay::FromBelow, 0, 0, 0, 0);
  detail::g_window = nullptr;
  if (!begun) detail::g_ring = ListRing();
  return begun;
}
// For the drivers, in begin(): a list is wanted there; hold() is the answer.
inline const ListWindow* list_window() { return detail::g_window; }
inline void hold(const ListRing& ring) { detail::g_ring = ring; }
// Its memory, while it is on the panel.
inline const ListRing* list() { return detail::g_ring.rows ? &detail::g_ring : nullptr; }
inline void end_list() {
  detail::g_ring = ListRing();
  detail::g_engine.end(false);
}
// For the drivers: the UI never draws into the other framebuffer during such a
// slide (its rim showed there, user 2026-12-24), and however it ends, also when
// something else needs the framebuffers, the page on show stays.
inline bool only_pulled() { return detail::g_only_pulled; }
// Only between begin() and end().
inline void follow(int32_t distance, uint32_t us, bool alone = false) { detail::g_engine.follow(distance, us, alone); }
inline void open() { detail::g_engine.open(); }
inline void settle(bool forward, int32_t speed) { detail::g_engine.settle(forward, speed); }
inline bool settled() { return detail::g_engine.settled(); }
inline void end(bool forward) { detail::g_engine.end(forward); }
inline bool active() { return available() && detail::g_engine.active(); }
inline void report(uint32_t& pictures, uint32_t& longest_us, uint32_t& late) { detail::g_engine.report(pictures, longest_us, late); }
inline void service() {
  if (detail::g_engine.service) detail::g_engine.service();
}
inline bool still() { return detail::g_engine.still && detail::g_engine.still(); }

}  // namespace display_slide
