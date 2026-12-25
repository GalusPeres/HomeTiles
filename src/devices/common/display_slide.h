#pragma once

#include <stdint.h>

#include "src/ui/navigation/page_way.h"

// The page that follows the finger (page_slide.h) and the panel under it, the
// same for every board: the UI asks here, and whatever drives the panel has
// told how. A board has nothing of its own for it: the P4's shared display
// layer registers itself for all of its boards (p4_dsi_slide_engine.h). Until
// something did, or where a panel cannot, the pages turn at once.
// It is off from the start and switched on in Settings > Display. Until then
// a driver only offers it: nothing is allocated, and no panel goes through the
// trial a P4 needs once (p4_slide_tests.h).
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
};

namespace detail {
inline Engine g_engine;
inline bool g_only_pulled = false;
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
// The setting, at the start and once per loop pass.
inline void want(bool on) {
  if (!on || !detail::g_start) return;
  if (detail::g_start()) detail::g_start = nullptr;
}
// A trial that cannot keep the picture on show, or a panel that did not keep up
// with one: `hide` turns the light off and on again.
inline void hide_trials(void (*hide)(bool on)) { detail::g_hide = hide; }
inline void trials(bool on) {
  if (detail::g_hide) detail::g_hide(on);
}

inline bool ready(PageWay way) { return available() && detail::g_engine.ready(way); }
// `only_pulled`: there is no page beyond this one, it only gives way a little
// (page_slide.h). The UI goes on in the page on show, so what changes there
// moves along; the other framebuffer holds nothing but the cleared strip.
inline bool begin(PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge, bool only_pulled = false) {
  detail::g_only_pulled = only_pulled;
  return available() && detail::g_engine.begin(way, head, strip, background, edge);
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
