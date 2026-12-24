#pragma once

#include <sdkconfig.h>

#include "src/devices/device_select.h"

// The page that follows the finger (page_slide.h). Kept out of
// device_select.h, which lv_conf.h includes: a change here does not rebuild
// LVGL. Every board has it, in every build: whether its panel moves pages is
// found out when it is switched on (display_slide.h).
#if defined(CONFIG_IDF_TARGET_ESP32P4) || defined(CONFIG_IDF_TARGET_ESP32S31) || defined(DEVICE_ESP32_S3_RGB_480) || \
    defined(HOMETILES_LAB_PAGE_SLIDE)
#define DEVICE_PAGE_SLIDE
#endif
