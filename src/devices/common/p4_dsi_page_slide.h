#pragma once

#include <sdkconfig.h>

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <esp_lcd_mipi_dsi.h>
#include <esp_lcd_panel_ops.h>
#include <stddef.h>
#include <stdint.h>

// Two pages side by side on a DSI panel, moved without drawing or copying
// them: while a slide runs, the panel's DMA gets a list of its own for every
// picture (p4_dsi_slide_frame.h) that starts as many rows into the shown
// framebuffer as the finger moved and goes on with the other one.
//
// ESP-IDF's DPI driver starts the DMA again in the interrupt at each picture's
// end. Only that callback is exchanged, and only from begin() to end(); before
// and after it the driver runs as it always did. The place of the callback is
// not public, so init() compares every field it uses with what the driver must
// hold there and leaves the slide off when one differs.
namespace p4_dsi_page_slide {

struct Config {
  esp_lcd_panel_handle_t panel = nullptr;
  uint16_t* framebuffers[2] = {nullptr, nullptr};
  size_t frame_bytes = 0;
  uint32_t row_bytes = 0;
  // The board's own refresh-done callback, called as the driver would.
  bool (*refresh_done)(esp_lcd_panel_handle_t, esp_lcd_dpi_panel_event_data_t*, void*) = nullptr;
  const char* device_name = "P4";
};

// After the panel runs. False: this panel cannot slide.
bool init(const Config& config);
bool ready();

// From the next picture on: `shown` is on the panel, `other` comes in.
// `after`: its rows follow the shown ones (else they come before).
// `strip`: how far it may come in before open() says the page is drawn.
bool begin(const uint16_t* shown, const uint16_t* other, bool after, int32_t width, int32_t strip);
void open();
void follow(int32_t distance);
void settle(bool forward, int32_t speed);
void jump();
bool settled();
// The driver goes on with the framebuffer it knows.
void end();
bool active();

// Pictures shown and the longest time between two since begin().
struct Report {
  uint32_t pictures;
  uint32_t longest_us;
};
Report report();

}  // namespace p4_dsi_page_slide

#endif  // CONFIG_IDF_TARGET_ESP32P4
