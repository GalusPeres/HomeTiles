#pragma once

#include <sdkconfig.h>

#include "src/devices/page_slide_select.h"

#if defined(DEVICE_PAGE_SLIDE) && defined(CONFIG_IDF_TARGET_ESP32S3)

#include <esp_lcd_panel_ops.h>
#include <stddef.h>
#include <stdint.h>

#include "src/devices/common/display_slide.h"
#include "src/devices/common/p4_dsi_slide_rows.h"
#include "src/ui/navigation/page_way.h"

// Two pages on an RGB panel whose picture goes through bounce buffers: the CPU
// copies some rows at a time from PSRAM into them, in ESP-IDF's interrupt.
// While a page follows the finger it copies the rows from two framebuffers
// instead of one; nothing is drawn or copied more than before.
//
// ESP-IDF asks for the rows itself (on_bounce_empty) when it has no
// framebuffers of its own. begin() tells it so, end() gives them back, both at
// the end of a picture; before and after it the driver runs as it always did.
// The place of that number is not public: init() finds it by everything the
// driver must hold around it and leaves the slide off when a thing differs.
namespace rgb_bounce_slide {

struct Config {
  esp_lcd_panel_handle_t panel = nullptr;
  uint16_t* framebuffers[2] = {nullptr, nullptr};
  int32_t width = 0;
  int32_t height = 0;
  size_t bounce_bytes = 0;   // one of the two bounce buffers
  size_t burst_bytes = 0;    // as configured: dma_burst_size
};

// After the stream runs.
bool init(const Config& config);
bool ready();

struct Start {
  uint8_t from = 0;        // the framebuffer that is shown; the other comes in
  PageWay way = PageWay::FromRight;
  bool lies = true;        // the panel's rows are the screen's, not its columns
  bool flipped = false;    // the screen turned by 180 degrees
  int32_t head = 0;        // the head's height, it stays
  int32_t strip = 0;       // how far the page may come in before open()
  uint16_t background = 0;
  uint16_t edge = 0;
};
bool begin(const Start& start);
// A list that is scrolled (rgb_bounce_list.h): `compose` puts the next picture
// together, in the task that is woken at the end of each; false: the same once
// more. The first one is at hand already. end() as with a page.
bool begin_list(const p4_dsi_slide::RowFrame& first, bool (*compose)(p4_dsi_slide::RowFrame& next));
// The panel gets rows of the last picture that was composed.
bool list_taken();
bool active();
void open();
void follow(int32_t distance, uint32_t us, bool alone);
void settle(bool forward, int32_t speed);
bool settled();
// The driver goes on with that framebuffer. Waits for the end of the picture.
void end(uint8_t shown);

// The driver's callbacks, registered with the panel: on_bounce_empty and
// on_frame_buf_complete. True: a task woke up.
bool fill(void* buffer, int first_pixel, int bytes);
bool frame_done();

// The connection to the UI: the board's own four, the rest is here.
display_slide::Engine engine(bool (*ready)(PageWay),
                             bool (*begin)(PageWay, int32_t head, int32_t strip, uint16_t background, uint16_t edge),
                             void (*end)(bool forward), bool (*active)());

}  // namespace rgb_bounce_slide

#endif  // DEVICE_PAGE_SLIDE && CONFIG_IDF_TARGET_ESP32S3
