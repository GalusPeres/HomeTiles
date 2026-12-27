#pragma once

#include <sdkconfig.h>

#include "src/devices/page_slide_select.h"

#if defined(DEVICE_PAGE_SLIDE) && defined(CONFIG_IDF_TARGET_ESP32S3)

#include <stdint.h>

#include "src/devices/common/display_slide.h"

// A scrolled list on an RGB panel behind bounce buffers (display_slide.h,
// begin_list()): its memory, the way of LVGL's bands into it, and which rows
// the CPU copies into the bounce buffers (rgb_bounce_slide.h). It copies a row
// from two places instead of one, no pixel more than before, and from any
// pixel: the list stands at its very place also where it moves along the
// panel's rows.
namespace rgb_bounce_list {

struct Place {
  const uint16_t* screen = nullptr;  // the framebuffer on show
  int32_t width = 0;                 // of the panel, as it reads its rows
  int32_t rows = 0;
  bool lies = true;
  bool flipped = false;
};

// Until the first show() the panel shows the screen. False: no memory for it.
bool begin(const Place& place, const display_slide::ListWindow& window);

// Once per loop pass: the memory is given back some time after the last list.
void service();

}  // namespace rgb_bounce_list

#endif  // DEVICE_PAGE_SLIDE && CONFIG_IDF_TARGET_ESP32S3
