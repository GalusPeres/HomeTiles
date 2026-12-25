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
// look like this: only the earliest of several frames counts. Smaller slips
// stay below what the interrupt can resolve.
//
// All places are pixel clocks within one frame, blanking included.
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

  // The pixel clock stood still for so long (rgb_pause.h): no frame ended
  // meanwhile, and the next one ends that much later.
  void stood(uint32_t us) { last_us_ += us; }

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

}  // namespace rgb_scanout
