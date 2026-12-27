#pragma once

#include <lvgl.h>

// LVGL says which area it is about to mark for drawing and takes back a
// smaller one (LV_EVENT_INVALIDATE_AREA). The event does not go through the
// display's list of callbacks (lvgl_fast_paths.cpp), so the one that wants to
// know has a place of its own: a list the panel moves needs only the rows that
// come in (list_glide.h).
namespace area_hook {

inline void (*g_narrow)(lv_area_t* area) = nullptr;

inline void marking(void* area) {
  if (g_narrow) g_narrow(static_cast<lv_area_t*>(area));
}

}  // namespace area_hook
