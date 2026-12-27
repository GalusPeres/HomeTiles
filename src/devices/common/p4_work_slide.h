#pragma once

#include <sdkconfig.h>

#if defined(CONFIG_IDF_TARGET_ESP32P4)

#include <stdint.h>

#include "src/devices/common/p4_dsi_slide_rows.h"
#include "src/devices/common/p4_work_pages.h"

// The two work pages (p4_work_pages.h) and who fills them: a task of its own
// that has the next picture ready while the panel shows the one before, with
// the 2D-DMA. The panel's interrupt only takes what is ready.
namespace p4_work_slide {

// The next picture, in the task: its bands, read from `old_page` and
// `new_page`. False: the same as the last one.
struct Next {
  p4_dsi_slide::RowFrame* frame = nullptr;
  bool again = false;                        // in: the last one did not come about, also if it is the same
  uint32_t work_page = 0;                    // in: where it goes (p4_work_pages::place_in)
  bool redrawn = false;                      // the new page was drawn since
  const p4_work_pages::Layout* at = nullptr;  // a trial: there, and copied whole
  // Rectangles of either page that were drawn since, nothing else of it.
  struct Changed {
    uint8_t page = 1;
    int32_t x = 0, y = 0, w = 0, h = 0;
  };
  static constexpr uint32_t kMostChanged = 16;
  Changed changed[kMostChanged];
  uint32_t changed_count = 0;
  bool all = false;  // more than that: everything is copied again
};
using Compose = bool (*)(Next& next);

// Copier and task, once. False: not on this panel.
bool init(int32_t width, int32_t rows, uint32_t period_us, const char* name);
bool usable();

// A slide begins; the one before has to have ended. The work pages come with it.
// False: no memory for them now. The others: of a list instead of the new page
// (p4_work_pages::Shape).
bool begin(const uint8_t* old_page, const uint8_t* new_page, Compose compose, int32_t new_rows = 0, bool goes_on = false);
void end();
// The panel shows nothing of them any more: their memory goes.
void drop();
// There is memory for them.
bool room();
// A picture is being copied, also after end().
bool busy();
// So long before a picture begins its copies do.
uint32_t early_us();
// Every picture there is to be has been shown.
bool idle();

// In the panel's interrupt, as a picture begins: what to show from now on.
struct Shown {
  uint32_t from[2] = {0, 0};
  uint32_t bytes[2] = {0, 0};
  uint32_t count = 0;
};
// False: the one before once more. `woken`: a task waits for the CPU.
bool next_picture(uint32_t now_us, Shown& shown, bool& woken);

struct Report {
  uint32_t made = 0;        // pictures
  uint32_t average_us = 0;  // for the copies of one
  uint32_t longest_us = 0;
  uint32_t repeated = 0;    // pictures shown again because the next was not ready
};
Report report();

}  // namespace p4_work_slide

#endif  // CONFIG_IDF_TARGET_ESP32P4
