#pragma once

#include <stdint.h>

// Frames that keep step with the panel while a finger reads a graph. LVGL
// draws every 17 ms and then some, the panels show a picture every 14.6 ms
// (Guition V2) or 23.7 ms (Guition S3): the cursor stood still in every third
// or fourth picture and jumped in the next (V2 log 2026-12-23: a frame every
// 19 to 22 ms). A paced frame starts so that what it draws is written as the
// panel ends a picture: one new place in every picture, always equally old.
namespace frame_pace {

// Microseconds until the next frame should start. `phase_us`: since the panel
// ended a picture; `lead_us`: from a frame's start to its first write;
// `least_us`: not sooner than that, this frame is still being drawn.
inline uint32_t until_start_us(uint32_t phase_us, uint32_t period_us, uint32_t lead_us, uint32_t least_us) {
  if (period_us == 0) return 0;
  int64_t until = 2 * static_cast<int64_t>(period_us) - lead_us % period_us - phase_us % period_us;
  while (until >= static_cast<int64_t>(least_us) + period_us) until -= period_us;
  while (until < static_cast<int64_t>(least_us)) until += period_us;
  return static_cast<uint32_t>(until);
}

// The time from a frame's start to its first write, as measured: rises at
// once, falls slowly.
class Lead {
 public:
  static constexpr uint32_t kMostUs = 9000;
  void started(uint32_t now_us) {
    since_us_ = now_us;
    waits_ = true;
  }
  void wrote(uint32_t now_us) {
    if (!waits_) return;
    waits_ = false;
    uint32_t took = now_us - since_us_;
    if (took > kMostUs) took = kMostUs;
    us_ = took > us_ ? took : (us_ * 7 + took) / 8;
  }
  void stop() { waits_ = false; }
  uint32_t us() const { return us_; }

 private:
  uint32_t us_ = 4000;
  uint32_t since_us_ = 0;
  bool waits_ = false;
};

// The loop's task only.
inline Lead g_lead;
inline bool g_active = false;

}  // namespace frame_pace
