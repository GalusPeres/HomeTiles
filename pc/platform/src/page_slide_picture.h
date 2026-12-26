#pragma once
// The page that follows the finger (HomeTiles' display_slide.h), without a
// panel's DMA: the two pages lie in memory and every picture is put together
// from their rows. What goes where (the head that stays, the way, the turned
// and the flipped screen) and how the page moves are HomeTiles' own code, the
// same as on the panels: p4_dsi_slide_rows.h, slide_start.h and
// page_slide_motion.h. Only the pictures' memory is this port's.
#include <stdint.h>
#include <string.h>

#include <mutex>
#include <vector>

#include "src/devices/common/p4_dsi_slide_rows.h"
#include "src/devices/common/slide_start.h"
#include "src/ui/navigation/page_slide_motion.h"

class PageSlidePicture {
 public:
  // `shown`: the picture on the screen, `width` x `rows`; it takes every new
  // one. `pulled`: no page comes, the one that is there only gives way.
  bool begin(uint16_t* shown, int32_t width, int32_t rows, bool lies, bool flipped, PageWay way, int32_t head, int32_t strip,
             uint16_t background, uint16_t edge, bool pulled) {
    const size_t pixels = static_cast<size_t>(width) * rows;
    from_.assign(shown, shown + pixels);
    to_.assign(shown, shown + pixels);
    panel_ = p4_dsi_slide::Panel();
    panel_.width = width;
    panel_.rows = rows;
    panel_.lies = lies;
    panel_.flipped = flipped;
    if (!slide_start::paint(panel_, way, head, strip, background, edge, to_.data(), from_.data(),
                            [](const uint16_t*, const card_grow::Rect&) { return true; })) {
      return false;
    }
    // Copied by the processor, a piece starts at any pixel: the page moves by
    // single ones (Moving: the old page, k pixels further on).
    panel_.head = head;
    panel_.step = 1;
    for (int32_t k = 0; k < p4_dsi_slide::kStep; ++k) moving_.at[k] = reinterpret_cast<uintptr_t>(from_.data() + k);
    shown_ = shown;
    way_ = way;
    pulled_ = pulled;
    opened_ = forward_ = false;
    changed_ = true;
    place_ = -1;
    pictures_ = longest_us_ = last_us_ = 0;
    std::lock_guard<std::mutex> lock(motion_mutex_);
    length_ = p4_dsi_slide::way_length(panel_, way);
    motion_.begin(length_, strip);
    active_ = true;
    return true;
  }

  bool active() const { return active_; }
  // Where the UI draws meanwhile: into the page that comes, or into the one
  // that only gives way.
  uint16_t* canvas() { return pulled_ ? from_.data() : to_.data(); }
  void drawn() { changed_ = true; }

  // Any thread.
  void follow(int32_t distance, uint32_t us, bool alone) {
    std::lock_guard<std::mutex> lock(motion_mutex_);
    if (alone) motion_.go(distance, us);
    else motion_.follow(distance, us);
  }
  void open() {
    std::lock_guard<std::mutex> lock(motion_mutex_);
    motion_.open();
    opened_ = true;
  }
  void settle(bool forward, int32_t speed, uint32_t now_us) {
    std::lock_guard<std::mutex> lock(motion_mutex_);
    motion_.settle(forward, speed, now_us);
    forward_ = forward;
    settling_us_ = now_us;
  }
  // Nobody asks for pictures of a hidden page: it is there after a moment.
  bool settled(uint32_t now_us) {
    std::lock_guard<std::mutex> lock(motion_mutex_);
    return motion_.settled() || (motion_.settling() && now_us - settling_us_ > 600000U);
  }

  // The picture for now into `shown`. False: it is the one that is there.
  bool picture(uint32_t now_us) {
    int32_t place = 0;
    bool new_head = false;
    {
      std::lock_guard<std::mutex> lock(motion_mutex_);
      place = motion_.next(now_us);
      // As on the panels: the new page's head once that one stays, or is mostly in.
      new_head = opened_ && (forward_ || place * 2 > length_);
    }
    if (last_us_ && now_us - last_us_ > longest_us_) longest_us_ = now_us - last_us_;
    last_us_ = now_us;
    ++pictures_;
    if (place == place_ && new_head == new_head_ && !changed_) return false;
    place_ = place;
    new_head_ = new_head;
    changed_ = false;
    p4_dsi_slide::RowFrame frame;
    p4_dsi_slide::compose_rows(frame, panel_, way_, place, from_.data(), to_.data(), (new_head ? to_ : from_).data(), moving_);
    const uintptr_t row_bytes = static_cast<uintptr_t>(panel_.width) * p4_dsi_slide::kPixelBytes;
    int32_t row = 0;
    for (uint32_t b = 0; b < frame.count; ++b) {
      const p4_dsi_slide::Band& band = frame.bands[b];
      for (; row < band.end; ++row) {
        uint8_t* to = reinterpret_cast<uint8_t*>(shown_) + row * row_bytes;
        for (uint32_t i = 0; i < band.count; ++i) {
          memcpy(to, reinterpret_cast<const void*>(band.pieces[i].base + row * row_bytes), band.pieces[i].bytes);
          to += band.pieces[i].bytes;
        }
      }
    }
    return true;
  }

  // The page that stays, whole, into `shown`.
  void end(bool forward) {
    if (!active_) return;
    const std::vector<uint16_t>& stays = pulled_ || !forward ? from_ : to_;
    memcpy(shown_, stays.data(), stays.size() * sizeof(uint16_t));
    active_ = false;
  }

  void report(uint32_t& pictures, uint32_t& longest_us) const {
    pictures = pictures_;
    longest_us = longest_us_;
  }

 private:
  std::vector<uint16_t> from_, to_;
  uint16_t* shown_ = nullptr;
  p4_dsi_slide::Panel panel_;
  p4_dsi_slide::Moving moving_;
  PageWay way_ = PageWay::FromRight;
  bool active_ = false, pulled_ = false, changed_ = false, new_head_ = false;
  int32_t place_ = -1;
  uint32_t pictures_ = 0, longest_us_ = 0, last_us_ = 0;
  // The finger comes from the UI's task, the pictures from the screen's.
  std::mutex motion_mutex_;
  page_slide::Motion motion_;
  int32_t length_ = 0;
  bool opened_ = false, forward_ = false;
  uint32_t settling_us_ = 0;
};
