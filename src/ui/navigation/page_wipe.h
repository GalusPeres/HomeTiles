#pragma once

#include <lvgl.h>

#include "src/devices/page_slide_select.h"

// A turned page comes in from its side as a curtain, for a panel that is too
// slow to move whole pages (user 2026-12-23: the new page was simply there).
// Nothing moves: the new page is drawn over the old one strip by strip, from
// the side the finger pulled it from. Every pixel is drawn once, as without
// it; the strips only take turns with the panel's pictures.
namespace page_wipe {

#if defined(DEVICE_PAGE_WIPE)
// The page switch asked for now is a turn: +1 the next page, -1 the one before.
void turn(int step);
// In place of the refresh after a switch. False: no turn, draw as ever.
bool draw(lv_display_t* display);
// The finger went up while the strips were drawn: LVGL has to hear of it
// once, or it takes the next touch for the one before (DisplayManager::touch_cb).
bool take_release();
#else
inline void turn(int) {}
inline bool take_release() { return false; }
inline bool draw(lv_display_t*) { return false; }
#endif

}  // namespace page_wipe
