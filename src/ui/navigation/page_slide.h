#pragma once

#include <stdint.h>

#include "src/devices/page_slide_select.h"

// The page goes with the finger (user 2026-12-23: on a phone the whole picture
// moves along, here the new page was simply there; it has to feel fast above
// all). As soon as a finger goes sideways, the shown page starts to move and
// the next one is drawn out of sight; the panel shows both side by side
// without a copy. Let go, the page turns or goes back.
//
// Everything here runs in the loop's task; only the place in the picture is
// worked out in the panel's interrupt (page_slide_motion.h).
namespace page_slide {

#if defined(DEVICE_PAGE_SLIDE)

// Whether the finger's swipe may move the page now: `to_folder` is prepared
// and the panel is free.
bool possible(uint16_t to_folder);
// `step`: +1 the next page, -1 the one before. `down_x`: where the finger came
// down, `down_ms` ago; `x`: where it is. The caller switches the page right
// after.
bool begin(int step, int32_t down_x, uint32_t down_ms, int32_t x, uint16_t from_folder);
bool active();
// The panel shows a page going back while LVGL still holds the other one: a
// touch now would press what nobody sees.
bool holds_touch();

// Every reading of the touch chip (DisplayManager::touch_cb).
void touch(bool pressed, int32_t x);
// While a page is drawn nobody reads the touch chip: the flushes ask here.
void poll();
// Around the switch's refresh (tab_tiles_unified.cpp): the whole page is drawn,
// whatever the framebuffer held; then it is there.
void before_draw();
void drawn();
// Once per loop pass, outside LVGL: ends a slide that arrived.
void service();

#else

inline bool active() { return false; }
inline bool holds_touch() { return false; }
inline void touch(bool, int32_t) {}
inline void poll() {}
inline void before_draw() {}
inline void drawn() {}
inline void service() {}

#endif

}  // namespace page_slide
