#pragma once

#include <stdint.h>

#include "src/devices/page_slide_select.h"
#include "src/ui/navigation/page_pull.h"
#include "src/ui/navigation/page_way.h"

// The page goes with the finger (user 2026-12-23: on a phone the whole picture
// moves along, here the new page was simply there; it has to feel fast above
// all). As soon as a finger goes sideways, the shown page starts to move and
// the next one is drawn out of sight; the panel shows both side by side
// without a copy. Let go, the page turns or goes back.
//
// The head stays where it is and changes to the new page's once that one turns
// (user 2026-12-23), and the swipe up from the lower edge brings Home from
// below. A panel that cannot do both keeps the plain ways (possible()).
//
// Everything here runs in the loop's task; only the place in the picture is
// worked out in the panel's interrupt (page_slide_motion.h).
namespace page_slide {

#if defined(DEVICE_PAGE_SLIDE)

// Whether the finger's swipe may move the page now: `to_folder` is prepared
// and the panel is free.
bool possible(PageWay way, uint16_t to_folder);
// `down`: where the finger came down, `down_ms` ago; `now`: where it is;
// `pull`: how it got there. The caller switches the page right after.
// `head_goes`: one of the two is no page but a place with a head of its own (a
// folder, Settings), so the head goes along.
// `decided`: what goes away is a screen of its own (Settings). The caller only
// puts it out of sight; as soon as the finger let go this tells whether the
// new page stays (true) or the screen is back (false; the whole screen is
// drawn anew right after).
struct Point {
  int32_t x;
  int32_t y;
};
bool begin(PageWay way, Point down, uint32_t down_ms, Point now, const Pull& pull, uint16_t from_folder, bool head_goes,
           void (*decided)(bool) = nullptr);
// At the end of the pages: the page gives way to the finger like a rubber band
// and springs back when it lets go (user 2026-12-24: "als koennte man es auch
// swipen, aber es geht nicht weiter und geht wieder zurueck", like the lists).
bool give_way(PageWay way, Point down, uint32_t down_ms, Point now, const Pull& pull);
bool active();
// The panel shows a page going back while LVGL still holds the other one: a
// touch now would press what nobody sees.
bool holds_touch();

// Every reading of the touch chip (DisplayManager::touch_cb).
void touch(bool pressed, int32_t x, int32_t y);
// While a page is drawn nobody reads the touch chip: the flushes ask here.
void poll();
// Around the switch's refresh (tab_tiles_unified.cpp): the whole page is drawn,
// whatever the framebuffer held; then it is there.
void before_draw();
void drawn();
// With the settings read and the panel still dark: where pages go with the
// finger, the panel is made ready for it.
void prepare();
// Once per loop pass, outside LVGL: ends a slide that arrived.
void service();

#else

inline bool active() { return false; }
inline bool holds_touch() { return false; }
inline void touch(bool, int32_t, int32_t) {}
inline void poll() {}
inline void before_draw() {}
inline void drawn() {}
inline void prepare() {}
inline void service() {}

#endif

}  // namespace page_slide
