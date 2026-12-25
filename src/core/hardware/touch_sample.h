#pragma once

#include <stdint.h>

// The finger as the touch chip saw it, with the time. getTouch() smooths its
// points for taps and sliders and reports some of them one reading later, 40 ms
// behind on the Guition V2; a page that follows the finger does its own
// smoothing (page_slide_motion.h) and needs them as they come. A driver whose
// getTouch() reports something else than the chip's point notes every new one
// in the UI's coordinates; for all others DisplayManager::readTouch() notes
// what getTouch() said, so this is there on every board. The loop's task only.
namespace touch_sample {

struct Sample {
  int32_t x = 0;
  int32_t y = 0;
  uint32_t us = 0;
  // Goes with the finger from its first pixel on, no filter of the chip before
  // it. Only the Guition S3 asks (touch_rules.h).
  bool direct = false;
  // Only read again: the driver has the chip's last point until the next one
  // comes, and this one is no news of the finger (note_read()).
  bool again = false;
};

namespace detail {
inline Sample g_last;
inline bool g_new = false;
inline int32_t g_upright_w = 0;
inline uint32_t g_place_us = 0;
inline bool g_driver_notes = false;
// No chip here takes longer for its next point: a finger still in the same
// place after that rests there.
constexpr uint32_t kNextPointUs = 20000;

inline void put(int32_t x, int32_t y, uint32_t us, bool direct) {
  const int32_t w = g_upright_w;
  g_last = {w > 0 ? w - 1 - y : x, w > 0 ? x : y, us, direct};
  g_new = true;
}
}  // namespace detail

// The drivers know the landscape UI only. An upright layout on them is this
// wide and turns every point as DisplayManager::readTouch() does; 0: no turn.
inline void set_upright(int32_t width) { detail::g_upright_w = width; }

inline void note(int32_t x, int32_t y, uint32_t us, bool direct = false) {
  detail::g_driver_notes = true;
  detail::put(x, y, us, direct);
}

// What getTouch() said, where the driver noted nothing. On a board whose driver
// never does, it is read twice as often as the chip reports and every point came
// with two times; a loop held up for a moment then made a quick finger look as
// if it had stopped, and the page behind it stood still and jumped by up to 60
// pixels (Waveshare 4B, 2026-12-25).
inline void note_read(int32_t x, int32_t y, uint32_t us) {
  const Sample before = detail::g_last;
  detail::put(x, y, us, false);
  if (detail::g_driver_notes) return;
  Sample& last = detail::g_last;
  last.again = before.us != 0 && last.x == before.x && last.y == before.y && us - detail::g_place_us < detail::kNextPointUs;
  if (!last.again) detail::g_place_us = us;
}

inline uint32_t last_us() { return detail::g_last.us; }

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
