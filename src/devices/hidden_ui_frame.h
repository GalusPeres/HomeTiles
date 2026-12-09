#pragma once

#include "src/devices/device_select.h"

// Boards that draw one whole UI frame out of sight and show it at once
// (displayBeginAtomicFrame, shown at the frame's last flush): a popup changing
// its color or a new cover comes up in one piece instead of in draw bands.
// The S3 RGB panels and, of the P4 DSI boards, those that joined
// p4_dsi_camera_presenter beginHiddenUi(). Kept out of device_select.h, which
// lv_conf.h includes: a board joining here does not rebuild LVGL.
#if defined(DEVICE_ESP32_S3_RGB_480) || defined(DEVICE_GUITION_JC8012P4A1_V2)
#define DEVICE_HIDDEN_UI_FRAME
#endif
