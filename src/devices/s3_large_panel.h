#pragma once

#include "src/devices/device_select.h"

// The ESP32-S3 boards with more pixels than 480x480 (1024x600: Waveshare 5B and
// 7B, 800x480: Waveshare 7-inch and Panda Touch). They have the same 8 MB of PSRAM
// but larger framebuffers and popups, so closed popups give their pictures back
// (PR #206; the 480x480 boards keep them, user 2026-12-30). Kept out of
// device_select.h, which lv_conf.h includes: a board joining here does not rebuild
// LVGL.
#if defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7_FAMILY) || defined(DEVICE_BTT_PANDA_TOUCH)
#define DEVICE_S3_LARGE_PANEL
#endif
