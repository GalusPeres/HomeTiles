#pragma once

#include <sdkconfig.h>

#include "src/devices/device_select.h"

// The page that follows the finger (page_slide.h). Kept out of
// device_select.h, which lv_conf.h includes: a change here does not rebuild
// LVGL. Every P4 and every S3 RGB board has it: whether its panel moves pages
// is found out when it starts (display_slide.h).
#if defined(CONFIG_IDF_TARGET_ESP32P4) || defined(DEVICE_ESP32_S3_RGB_480) || defined(HOMETILES_LAB_PAGE_SLIDE)
#define DEVICE_PAGE_SLIDE
#endif

// Switched on: on the boards where somebody saw it work, and in every test
// build, where the others get their turn.
#if defined(DEVICE_GUITION_JC8012P4A1_V2) || defined(DEVICE_GUITION_ESP32_4848S040) || \
    defined(HOMETILES_TEST_BETA) || defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_CAMERA_BETA)
#define DEVICE_PAGE_SLIDE_ON
#endif
