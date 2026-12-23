#pragma once

#include <stdint.h>

// Notices a picture that slipped on an RGB panel. The S3 sends the picture
// from PSRAM without a pause. When the memory is busy for too long, the
// panel's FIFO runs dry, the panel goes on without data, and from then on
// every pixel arrives late: the picture stays shifted until the stream starts
// again. ESP-IDF's cure, a restart in every vertical blanking, is off on
// these boards because it is wired to framebuffer 0.
//
// A stream in step ends each frame's transfer just before the panel's last
// pixel, at the same place of every frame. After a slip larger than the FIFOs
// (about 100 pixels) the last pixels wait for the next frame, so the end
// comes later by the whole vertical blanking. Interrupts that run late do not
// look like this: only the earliest of several frames counts. Watch sees
// these; its places are pixel clocks within one frame, blanking included.
// Smaller slips move the end by just as many pixels: Place sees those.
namespace rgb_scanout {

class Watch {
 public:
  // The stream started again, in step with the panel.
  void restart(uint32_t frame_clocks, uint32_t blank_clocks, uint32_t clocks_per_us) {
    running_ = false;
    frame_ = static_cast<int32_t>(frame_clocks);
    limit_ = static_cast<int32_t>(blank_clocks / 2U);
    clocks_per_us_ = clocks_per_us;
    seen_ = false;
    based_ = false;
    doubted_ = false;
    place_ = 0;
    earliest_ = INT32_MAX;
    count_ = 0;
    slipped_ = 0;
    spread_ = 0;
    running_ = frame_clocks > 0 && blank_clocks > 0 && clocks_per_us > 0;
  }

  void stop() {
    running_ = false;
    slipped_ = 0;
  }

  // From the interrupt at the end of a frame's transfer.
  __attribute__((always_inline)) inline void frame(uint32_t now_us) {
    if (!running_) return;
    const uint32_t since_us = now_us - last_us_;
    last_us_ = now_us;
    if (!seen_) {
      seen_ = true;
      return;
    }
    // Whole frames drop out, also those whose interrupt was lost.
    place_ += static_cast<int32_t>((since_us * clocks_per_us_) % static_cast<uint32_t>(frame_));
    while (place_ >= frame_ / 2) place_ -= frame_;
    if (place_ < earliest_) earliest_ = place_;
    if (++count_ < kFrames) return;
    const int32_t late = earliest_;
    earliest_ = INT32_MAX;
    count_ = 0;
    if (!based_) {
      based_ = true;
      place_ -= late;
      return;
    }
    if (late >= limit_ || late <= -limit_) {
      // Twice in a row: a blocked core can hold up every interrupt for a while.
      if (doubted_) slipped_ = late > 0 ? late : late + frame_;  // more than half a frame
      doubted_ = true;
      return;
    }
    doubted_ = false;
    if (late > spread_) spread_ = late;
    // Follows a pixel clock that is not exactly the nominal one.
    place_ -= late / 4;
  }

  // How many pixel clocks the end of a frame moved; 0 for a stream in step.
  int32_t slipped() const { return slipped_; }

  // The largest move of a stream in step since the last call.
  int32_t take_spread() {
    const int32_t spread = spread_;
    spread_ = 0;
    return spread;
  }

 private:
  static constexpr uint32_t kFrames = 8;

  volatile bool running_ = false;
  bool seen_ = false;
  bool based_ = false;
  bool doubted_ = false;
  int32_t frame_ = 0;
  int32_t limit_ = 0;
  uint32_t clocks_per_us_ = 0;
  uint32_t last_us_ = 0;
  int32_t place_ = 0;  // of the last frame's end, from where a stream in step ends it
  int32_t earliest_ = INT32_MAX;
  uint32_t count_ = 0;
  volatile int32_t slipped_ = 0;
  volatile int32_t spread_ = 0;
};

// Where the picture stands, to a pixel (Guition S3 2026-12-23: one or two
// pixels too far right, seen by the user and not by Watch). The pixel clock
// and the CPU's cycle counter come from the same crystal, a pixel is 20 cycles
// at 12 MHz: the end of a frame's transfer has one exact place in every
// period. The interrupt only ever comes later, so the earliest of many frames
// is that place. A slip moves it for good, over restarts of the stream too:
// the panel's own timing never stops. The framebuffers may differ a little in
// how the memory hands over their last pixels, so each has its own place.
// Clocks that do not match after all would look like a slip that goes on and
// on: the first windows find that out, and then nothing is corrected. The raw
// places are kept in any case, for the log.
class Place {
 public:
  // The panel's timing changed: everything anew.
  void restart(uint32_t frame_cycles, uint32_t cycles_per_pixel) {
    running_ = false;
    frame_ = static_cast<int32_t>(frame_cycles);
    pixel_ = static_cast<int32_t>(cycles_per_pixel);
    seen_ = false;
    place_ = 0;
    moved_ = 0;
    raw_count_ = 0;
    known_as_right();
    seen_ = false;
    running_ = frame_cycles > 0 && cycles_per_pixel > 0;
  }

  // The stream just started in step: from here on it is where it belongs.
  void known_as_right() {
    const bool ran = running_;
    running_ = false;
    moved_ = 0;
    drifts_ = false;
    for (Base& base : bases_) base = Base();
    begin_window();
    skip_ = kSkip;
    running_ = ran;
  }

  void stop() { running_ = false; }
  bool running() const { return running_; }
  bool drifts() const { return drifts_; }

  // From the interrupt at the end of a frame's transfer. `steady`: the driver
  // sends framebuffer `index` by itself, no slide and no flash write.
  __attribute__((always_inline)) inline void frame(uint32_t cycles, uint32_t index, bool steady) {
    if (!running_) return;
    const uint32_t since = cycles - last_;
    last_ = cycles;
    if (!seen_) {
      seen_ = true;
      return;
    }
    // Whole frames drop out, also those whose interrupt was lost.
    place_ += static_cast<int32_t>(since % static_cast<uint32_t>(frame_));
    while (place_ >= frame_ / 2) place_ -= frame_;
    if (!steady || index != index_) {
      index_ = index;
      skip_ = kSkip;
      begin_window();
      return;
    }
    if (skip_) {
      --skip_;
      return;
    }
    if (place_ < earliest_) earliest_ = place_;
    if (++count_ < kFrames) return;
    const int32_t place = earliest_;
    begin_window();
    raw_[raw_count_ % kRaw] = {place, static_cast<uint8_t>(index_ & 1U)};
    raw_count_ = raw_count_ + 1U;
    if (drifts_) return;
    Base& base = bases_[index_ & 1U];
    if (base.windows < kFirst) {
      int32_t& early = base.windows < kFirst / 2 ? base.at : base.later;
      if (place < early) early = place;
      if (++base.windows < kFirst) return;
      if (base.later - base.at >= pixel_) {
        drifts_ = true;
        return;
      }
      // The later ones: a difference too small to be found is followed.
      base.at = base.later;
      return;
    }
    const int32_t off = place - base.at;
    // Never earlier than in step: every interrupt of the first ones was late.
    // Less than a slip (slipped()): follows a clock that is not exact.
    if (off <= -pixel_ / 2) base.at = place;
    else if (off * 10 < pixel_ * 7) base.at += off / 2;
    moved_ = off;
    windows_ = windows_ + 1U;
  }

  // So many pixels too far right, seen three times in a row; 0: in its place.
  // Called again and again, from the loop.
  int32_t slipped() {
    const uint32_t windows = windows_;
    if (windows == asked_) return 0;
    asked_ = windows;
    // From seven tenths of a pixel on.
    const int32_t moved = moved_, rounded = pixel_ ? (moved + pixel_ / 2) / pixel_ : 0;
    const int32_t pixels = moved * 10 < pixel_ * 7 ? 0 : rounded;
    again_ = pixels > 0 && pixels == before_ ? again_ + 1 : 0;
    before_ = pixels;
    return again_ >= 2 ? pixels : 0;
  }
  // The raw places, in cycles from the first frame on: how many there were
  // since restart(), and one of the last kRaw.
  struct Raw {
    int32_t place = 0;
    uint8_t index = 0;
  };
  static constexpr uint32_t kRaw = 24;
  uint32_t raw_count() const { return raw_count_; }
  Raw raw(uint32_t number) const { return raw_[number % kRaw]; }
  // Tenths of a pixel, for the log.
  int32_t tenths() const { return pixel_ ? moved_ * 10 / pixel_ : 0; }

 private:
  static constexpr uint32_t kFrames = 32;
  static constexpr uint32_t kSkip = 4;
  static constexpr uint32_t kFirst = 8;
  struct Base {
    uint32_t windows = 0;
    int32_t at = INT32_MAX;
    int32_t later = INT32_MAX;
  };

  __attribute__((always_inline)) inline void begin_window() {
    earliest_ = INT32_MAX;
    count_ = 0;
  }

  volatile bool running_ = false;
  volatile bool drifts_ = false;
  bool seen_ = false;
  int32_t frame_ = 0;
  int32_t pixel_ = 0;
  uint32_t last_ = 0;
  uint32_t index_ = 0;
  uint32_t skip_ = 0;
  int32_t place_ = 0;
  int32_t earliest_ = INT32_MAX;
  uint32_t count_ = 0;
  Base bases_[2];
  Raw raw_[kRaw];
  volatile uint32_t raw_count_ = 0;
  volatile int32_t moved_ = 0;
  volatile uint32_t windows_ = 0;
  uint32_t asked_ = 0;
  int32_t before_ = 0;
  uint32_t again_ = 0;
};

}  // namespace rgb_scanout
