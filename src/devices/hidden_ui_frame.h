#pragma once

#include "src/devices/device_select.h"

// Boards that draw one whole UI frame out of sight and show it at once
// (displayBeginAtomicFrame, shown at the frame's last flush): a popup changing
// its color or a new cover comes up in one piece instead of in draw bands.
// The S3 RGB panels, every P4 board with the shared camera presenter
// (DEVICE_P4_IDF_DSI, p4_dsi_camera_presenter beginHiddenUi()) and the
// Waveshare 4B with its own Arduino_GFX panel (DsiDisplay::beginHiddenFrame)
// and the Tab5, whose M5GFX panel has one framebuffer (an own buffer copied
// in after a refresh):
// the user wants the 2026-12-09 fixes on every board. Kept out of device_select.h,
// which lv_conf.h includes: a board joining here does not rebuild LVGL.
#if defined(DEVICE_ESP32_S3_RGB_480) || defined(DEVICE_P4_IDF_DSI) || \
    defined(DEVICE_WAVESHARE_4B) || defined(DEVICE_AVATTO_HA_XS01) || \
    defined(DEVICE_M5STACKS_TAB5)
#define DEVICE_HIDDEN_UI_FRAME
#endif

#if defined(DEVICE_HIDDEN_UI_FRAME)
#include <lvgl.h>

// The hidden frame starts from an old picture, so every pixel of the display
// is drawn again. Through the top layer, which always spans the display: the
// active screen is hidden under the screensaver, and LVGL drops the
// invalidation of a hidden object. A new cover on a screensaver tile then
// showed the old Home page with only the changed pieces over it (user
// 2026-12-09, V2 b754 photo).
inline void hidden_ui_frame_redraw_all() { lv_obj_invalidate(lv_layer_top()); }
#endif
