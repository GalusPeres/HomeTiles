#pragma once

#include <sdkconfig.h>

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <esp_lcd_mipi_dsi.h>
#include <esp_lcd_panel_ops.h>
#include <stddef.h>
#include <stdint.h>

#include "src/ui/navigation/page_way.h"

// Two pages on a DSI panel, moved without drawing or copying them: while a
// slide runs, the panel's DMA gets a list of its own for every picture that
// says from which framebuffer each piece of it comes.
//
// ESP-IDF's DPI driver starts the DMA again in the interrupt at each picture's
// end. Only that callback is exchanged, and only from begin() to end(); before
// and after it the driver runs as it always did. The place of the callback is
// not public, so init() compares every field it uses with what the driver must
// hold there and leaves the slide off when one differs.
//
// Two ways to put a picture together:
// - whole rows (p4_dsi_slide_frame.h): three pieces a picture. Everything
//   moves, the head too, and only sideways.
// - row by row (p4_dsi_slide_rows.h): two or three pieces for every row. The
//   head stays, and a page can come from below. Its list is a short ring in
//   internal memory that is filled behind the DMA: that one marks every piece
//   it has done, and PSRAM refuses such a write (b14: "MSPI PSRAM error").
//   The DMA has to fetch thousands of small pieces in time; a firmware's
//   first start lets it do that while the panel is dark, with the memory
//   busy, and measures whether it keeps up.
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

// After the panel runs, both framebuffers black. False: this panel cannot slide.
bool init(const Config& config);
bool ready(PageWay way);

struct Start {
  const uint16_t* from = nullptr;  // on the panel now
  const uint16_t* to = nullptr;    // comes in
  PageWay way = PageWay::FromRight;
  bool flipped = false;            // the screen turned by 180 degrees
  int32_t head = 0;                // the head's height; whole pixels of four
  int32_t strip = 0;               // how far it may come in before open()
};
// From the next picture on.
bool begin(const Start& start);
void open();
void follow(int32_t distance);
void settle(bool forward, int32_t speed);
void jump();
bool settled();
// The driver goes on with the framebuffer it knows.
void end();
bool active();

// Since begin(): pictures shown, the longest time between two, and how often
// the DMA came to a piece of the ring that was not filled yet.
struct Report {
  uint32_t pictures;
  uint32_t longest_us;
  uint32_t late;
  bool row_by_row;
};
Report report();

}  // namespace p4_dsi_page_slide

#endif  // CONFIG_IDF_TARGET_ESP32P4
