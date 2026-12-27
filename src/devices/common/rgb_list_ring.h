#pragma once

#include <sdkconfig.h>

#include "src/devices/page_slide_select.h"

#if defined(DEVICE_PAGE_SLIDE) && (defined(CONFIG_IDF_TARGET_ESP32S3) || defined(CONFIG_IDF_TARGET_ESP32S31))

#include <stdint.h>

#include "src/devices/common/display_slide.h"

// A scrolled list on an RGB panel of the ESP32-S3 or S31 whose DMA reads the
// framebuffer itself (display_slide.h, begin_list()): its memory and the way of
// LVGL's bands into it. The panel's lists read it from there
// (rgb_page_slide.h, begin_list()): it moves by whole rows, one at a time.
namespace rgb_list_ring {

struct Place {
  uint8_t from = 0;      // the framebuffer that is shown
  int32_t width = 0;
  int32_t height = 0;
  bool flipped = false;  // the screen turned by 180 degrees
};

// Until the first show() the panel shows the screen. False: not here, or no
// memory for it.
bool begin(const Place& place, const display_slide::ListWindow& window);

// Once per loop pass: the memory is given back some time after the last list.
void service();

}  // namespace rgb_list_ring

#endif  // DEVICE_PAGE_SLIDE on an S3 or S31
