#pragma once

#include "src/devices/device_select.h"

// Boards whose page follows the finger sideways (page_slide.h). Kept out of
// device_select.h, which lv_conf.h includes: a board joining here does not
// rebuild LVGL. The panel has to stand upright inside under a landscape UI,
// with two framebuffers of its own (p4_dsi_page_slide.h).
#if defined(DEVICE_GUITION_JC8012P4A1_V2) || defined(HOMETILES_LAB_PAGE_SLIDE)
#define DEVICE_PAGE_SLIDE
#endif
