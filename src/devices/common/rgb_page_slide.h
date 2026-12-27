#pragma once

#include <sdkconfig.h>

#include "src/devices/page_slide_select.h"

#if defined(DEVICE_PAGE_SLIDE) && (defined(CONFIG_IDF_TARGET_ESP32S3) || defined(CONFIG_IDF_TARGET_ESP32S31))

#include <stdint.h>

#include "src/devices/common/rgb_place.h"
#include "src/ui/navigation/card_grow.h"
#include "src/ui/navigation/page_way.h"

// Two pages on an RGB panel of the ESP32-S3 or S31, moved without copying them: the
// panel's DMA gets lists of its own (rgb_slide_lists.h) between the driver's.
// The panel reads its framebuffer straight from PSRAM as before, only from
// two of them.
//
// ESP-IDF does not tell where its lists are. The DMA does: from the
// descriptor it works on, begin() follows the stream to the driver's list and
// compares every piece with the framebuffer that is shown. Anything else than
// expected leaves the slide off.
namespace rgb_page_slide {

struct Config {
  const uint16_t* framebuffers[2] = {nullptr, nullptr};
  int32_t width = 0;
  int32_t height = 0;
  uint32_t period_us = 0;  // one picture, blanking included
};

// After the stream runs. Takes 23 KB of internal memory for 480 rows, on the
// S31 38 KB for 600.
bool init(const Config& config, uint8_t shown);
bool ready();

struct Start {
  uint8_t from = 0;        // the framebuffer that is shown; the other comes in
  PageWay way = PageWay::FromRight;
  bool flipped = false;    // the screen turned by 180 degrees
  int32_t head = 0;        // the head's height, it stays
  int32_t strip = 0;       // how far the page may come in before open()
  // A card instead of a page: opening, the other framebuffer holds the screen
  // with it, closing the one without it. settled() tells the end.
  bool is_card = false;
  card_grow::Card card;
};
// From the next picture on.
bool begin(const Start& start);
void open();
// Where the finger was at that time. `alone`: there, without a finger.
void follow(int32_t distance, uint32_t us, bool alone = false);
void settle(bool forward, int32_t speed);
bool settled();
// Settled, and the panel reads nothing of the page that left any more: its
// framebuffer may be written.
bool arrived();
// `forward`: after the driver was told to show the page that came in.
void end(bool forward);
// After end(false): the panel reads the driver's framebuffer again, the other
// one is free.
bool left();

// A list that is scrolled (rgb_list_ring.h) instead of a page, and end(false)
// after it. Until the first show_list() the panel shows the screen.
struct ListStart {
  uint8_t from = 0;        // the framebuffer that is shown
  bool flipped = false;
  const uint8_t* memory = nullptr;
  int32_t length = 0;      // rows of the list it holds
  int32_t x = 0, y = 0, w = 0, h = 0;  // the window on the screen
};
bool begin_list(const ListStart& start);
// With the next picture that is put together the window begins at that row.
void show_list(int32_t top);
// The panel reads that one, and nothing of the one before any more.
bool list_taken();
// A page, a card or a list is on the panel.
bool active();
// So long before a picture begins its list is made.
extern const uint32_t kPreparedUs;

// From the interrupt at the end of every picture. True: a task woke up.
bool frame_done();

// Since begin(): pictures sent, the longest time between two, and how many
// went out a second time because the next list was not ready.
struct Report {
  uint32_t pictures;
  uint32_t longest_us;
  uint32_t late;
};
Report report();
// What waited for the panel behind each of them (test builds on the S3).
const rgb_place::Trace& trace();

}  // namespace rgb_page_slide

#endif  // DEVICE_PAGE_SLIDE on an S3 or S31
