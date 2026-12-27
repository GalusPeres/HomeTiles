#pragma once

#include <sdkconfig.h>

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <esp_lcd_mipi_dsi.h>
#include <esp_lcd_panel_ops.h>
#include <stddef.h>
#include <stdint.h>

#include "src/devices/common/p4_dsi_slide_rows.h"
#include "src/devices/common/p4_work_slide.h"
#include "src/ui/navigation/card_grow.h"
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
//   moves, the head too, and only sideways; only on a panel that stands upright
//   inside, whose rows are the screen's columns.
// - row by row (p4_dsi_slide_rows.h): two to four pieces for every row. The
//   head stays, Home can lie under the page that is pushed away, and a card
//   opens and closes. Its list is a short ring in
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
// `lies`: the screen's rows are the panel's (p4_dsi_slide_rows.h).
bool ready(PageWay way, bool lies);

struct Start {
  const uint16_t* from = nullptr;  // on the panel now
  const uint16_t* to = nullptr;    // comes in
  PageWay way = PageWay::FromRight;
  bool lies = false;               // its rows are the screen's, not its columns
  bool flipped = false;            // the screen turned by 180 degrees
  int32_t head = 0;                // the head's height; whole pixels of four unless it lies
  int32_t strip = 0;               // how far it may come in before open()
  // A card instead of a page: `from` holds the screen without it, `to` the
  // one with the whole card. Its upper and lower edge stand on whole pixels of
  // four.
  bool is_card = false;
  card_grow::Card card;
  bool is_list = false;
};
// From the next picture on.
bool begin(const Start& start);
void open();
// Where the finger was at that time. `alone`: there, without a finger.
void follow(int32_t distance, uint32_t us, bool alone = false);
void settle(bool forward, int32_t speed);
void jump();
bool settled();
// The driver goes on with the framebuffer it knows.
void end();
bool active();
// Cards need the copier beside the UI too (p4_frame_copier.h).
bool cards_ready();
// Opens or closes a card, one panel picture for each of its sizes; settled()
// tells the end.
bool begin_card(const Start& start);
// A list that is scrolled (p4_list_ring.h). end() as with a page. Two ways:
// - a panel that takes its rows in pieces gets each picture put together
//   beforehand and shows it until there is another one: show_list().
// - one that takes a few large pieces gets it copied (lists_copied(),
//   p4_work_slide.h): `compose` says what the next one is, in the copier's task.
//   That begins with copy_list(), until then the panel shows the screen.
bool lists_ready(bool lies);
bool lists_copied();
struct ListSide {
  const uint16_t* memory = nullptr;
  int32_t rows = 0;
  bool goes_on = false;  // p4_work_pages::Shape
  p4_work_slide::Compose compose = nullptr;
};
bool begin_list(const uint16_t* screen, bool lies, const p4_dsi_slide::RowFrame& picture, const ListSide& side);
// From the next picture on.
void show_list(const p4_dsi_slide::RowFrame& picture);
// The panel reads that one.
bool list_taken();
// Once there is something to show. False: no memory for the pictures.
bool copy_list();
// From begin_list() until end(), or until the panel stopped.
bool list_held();
// Nothing is read any more of what a slide or a list had, after end().
bool idle();
// Once per loop pass: copies of a page that are complete, and those that are
// over.
void service();
// The page that came in is shown from copies of it, too, until the slide ends:
// nothing may be drawn into it.
bool still();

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
