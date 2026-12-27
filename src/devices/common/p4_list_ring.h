#pragma once

#include <sdkconfig.h>

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <stdint.h>

#include "src/devices/common/display_slide.h"

// A scrolled list on a P4 panel (display_slide.h, begin_list()): its memory, the
// way of LVGL's bands into it, and the pictures the slide engine shows of it
// (p4_list_rows.h, p4_dsi_page_slide.h). The same for every board: it comes in
// where a board begins a slide (p4_dsi_slide_engine::begin()).
//
// Where the list moves along the panel's rows (V2, Tab5, 8 and 10.1 inch in
// landscape) the DMA reads it at every fourth pixel only. Three copies of the
// memory, one to three pixels further on, make every pixel possible. They are
// made beside the UI by the 2D-DMA, the engine of the PPA and the JPEG decoder,
// in short turns; until one is there the list stands up to three pixels beside
// its place.
//
// A panel that takes only a few large pieces (ESP32-P4 v3.x) gets its pictures
// out of two work pages instead (p4_work_slide.h). The list keeps its place in
// them while the picture's beginning moves, so the screen beside it is copied
// and the rows that come in, not the list. Along the panel's rows a picture can
// begin at every fourth pixel there, too: the work pages take turns two pixels
// apart, and a list that rests is copied once more at its very place.
namespace p4_list_ring {

struct Place {
  const uint16_t* screen = nullptr;  // the framebuffer on show
  int32_t width = 0;                 // of the panel, as it reads its rows
  int32_t rows = 0;
  bool lies = false;
  bool flipped = false;
};

// Until the first show() the panel shows the screen. False: not here, or no
// memory for it.
bool begin(const Place& place, const display_slide::ListWindow& window);

// Once per loop pass: the memory is given back some time after the last list.
void service();

}  // namespace p4_list_ring

#endif  // CONFIG_IDF_TARGET_ESP32P4
