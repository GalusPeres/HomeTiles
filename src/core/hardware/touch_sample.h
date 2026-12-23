#pragma once

#include <stdint.h>

// The finger as the touch chip saw it, with the time. getTouch() smooths its
// points for taps and sliders and reports some of them one reading later, 40 ms
// behind on the Guition V2; a page that follows the finger does its own
// smoothing (page_slide_motion.h) and needs them as they come. A driver notes
// every new point in the UI's coordinates; one that does not leaves the slide
// with getTouch()'s. The loop's task only.
namespace touch_sample {

struct Sample {
  int32_t x = 0;
  int32_t y = 0;
  uint32_t us = 0;
  // Goes with the finger from its first pixel on, no filter of the chip before
  // it. Only the Guition S3 asks (touch_rules.h).
  bool direct = false;
};

namespace detail {
inline Sample g_last;
inline bool g_new = false;
}  // namespace detail

inline void note(int32_t x, int32_t y, uint32_t us, bool direct = false) {
  detail::g_last = {x, y, us, direct};
  detail::g_new = true;
}

// The last one, and whether it is that new.
inline bool recent(Sample& sample, uint32_t now_us, uint32_t within_us) {
  sample = detail::g_last;
  return sample.us != 0 && now_us - sample.us <= within_us;
}

// Every point once.
inline bool take(Sample& sample) {
  if (!detail::g_new) return false;
  detail::g_new = false;
  sample = detail::g_last;
  return true;
}

}  // namespace touch_sample
