#pragma once

// Where a camera frame's time goes on its way into the panel (b61). The
// stream's 2 s line names the rate it reached, not what held it: the line
// itself, the wait for the Bridge to read an acknowledgement, or the panel's
// own work. Fed with the times of every read of the camera task; no clock, no
// memory and no log of its own. Camera task only.

#include <stdint.h>

namespace camera_sync {

struct StreamMeter {
  uint32_t before_us = 0;   // no byte of the next frame there yet
  uint32_t inside_us = 0;   // a frame began, its next chunk had not
  uint32_t reading_us = 0;  // bytes came in
  uint32_t frames = 0;

  // One read: the wait for its first bytes, and all of it.
  void read(bool inside_frame, uint32_t first_us, uint32_t total_us) {
    (inside_frame ? inside_us : before_us) += first_us;
    if (total_us > first_us) reading_us += total_us - first_us;
  }
  // A wait for the next frame outside a read (a held frame's time).
  void waitedBefore(uint32_t us) { before_us += us; }
  void frame() { ++frames; }

  struct PerFrame {
    float before_ms;
    float inside_ms;
    float reading_ms;
    // The rest: decoding, copying, other tasks of the core; on the S3 the wait
    // for the picture before, which is decoded beside (picture_beside.h).
    float own_ms;
  };
  PerFrame perFrame(uint32_t elapsed_us) const {
    const float count = (frames ? static_cast<float>(frames) : 1.0f) * 1000.0f;
    const uint32_t read_us = before_us + inside_us + reading_us;
    const uint32_t own_us = elapsed_us > read_us ? elapsed_us - read_us : 0;
    return {static_cast<float>(before_us) / count, static_cast<float>(inside_us) / count,
            static_cast<float>(reading_us) / count, static_cast<float>(own_us) / count};
  }
  void clear() { *this = StreamMeter{}; }
};

}  // namespace camera_sync
