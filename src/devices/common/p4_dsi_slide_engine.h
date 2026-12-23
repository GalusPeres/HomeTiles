#pragma once

#include <sdkconfig.h>
#include <stdint.h>

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <esp_lcd_panel_ops.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

#include "src/devices/common/display_slide.h"
#include "src/ui/navigation/page_way.h"

namespace p4_dsi_camera_presenter {
class Presenter;
}

// The page slide for every P4 panel, whoever drives it.
// The boards with the shared display layer get it where they register their
// bands (p4_dsi_ui_ppa::registerBandCopy); a driver of its own hands over its
// panel and says how it draws out of sight.
namespace p4_dsi_slide_engine {

struct Surface {
  esp_lcd_panel_handle_t panel = nullptr;
  // The panel's own; the second may be any memory the driver draws into when
  // the panel has only one.
  uint16_t* framebuffers[2] = {nullptr, nullptr};
  int32_t width = 0;   // as the panel reads them
  int32_t height = 0;
  SemaphoreHandle_t refresh_done = nullptr;  // given at the end of a picture
  const char* name = "P4";
};

// How the screen lies in the framebuffer: in the panel's own rows or turned by
// a quarter, either of them also by 180 degrees.
struct Turn {
  bool lies = false;
  bool flipped = false;
};
// Clockwise quarter turns of the UI, as Arduino_GFX and the Bridge count them.
constexpr Turn turn_of(uint8_t quarter_turns) { return {(quarter_turns & 1U) == 0, (quarter_turns & 2U) != 0}; }

// Once, after the panel runs, both framebuffers black. False: no slide here.
bool init(const Surface& surface);
bool ready(PageWay way, Turn turn);
// Paints what shows of `incoming` before the page is drawn, and the rim of a
// page that is pushed away, and starts. Both pages are the driver's: it draws
// into `incoming` from now on and shows it when the slide ends there.
bool begin(const Surface& surface, Turn turn, PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge,
           uint16_t* incoming, uint16_t* shown);
// Before it, when the new page stays, the panel gets it: its framebuffer
// becomes the panel's, or is copied into the only one.
void end();

// The connection to the UI: a driver's own four, the rest is the same for all.
display_slide::Engine engine(bool (*ready)(PageWay),
                             bool (*begin)(PageWay, int32_t head, int32_t strip, uint16_t background, uint16_t edge),
                             void (*end)(bool forward), bool (*active)());

// The boards with the shared display layer; `turn` says how the UI lies now.
void start(p4_dsi_camera_presenter::Presenter& presenter, Turn (*turn)());

}  // namespace p4_dsi_slide_engine

#endif  // CONFIG_IDF_TARGET_ESP32P4
