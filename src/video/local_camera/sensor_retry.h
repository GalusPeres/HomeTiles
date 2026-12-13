#pragma once

#include <stdint.h>

// When the built-in camera's worker tries the sensor again after an error.
// Before this the Error state stayed until a restart or until the user
// switched the camera off and on: the camera left Home Assistant, snapshots
// and streams were refused, and nothing probed again (8-inch, 2026-12-13).
// "Not found" (no module, wrong chip id) stays final.
namespace local_camera_retry {

constexpr uint32_t kFirstDelayMs = 5000;
constexpr uint32_t kMaxDelayMs = 60000;

// Wait before the retry that follows `failed_retries` failed ones:
// 5 s, 10 s, 20 s, 40 s, then every 60 s.
constexpr uint32_t delayMs(uint32_t failed_retries) {
  uint32_t delay = kFirstDelayMs;
  for (uint32_t i = 0; i < failed_retries && delay < kMaxDelayMs; ++i) delay *= 2;
  return delay < kMaxDelayMs ? delay : kMaxDelayMs;
}

struct Tracker {
  bool waiting = false;
  uint32_t since_ms = 0;
  uint32_t failed_retries = 0;

  // Call with the current state on every worker pass. Returns the time left
  // until the next retry, 0 when it is due, UINT32_MAX when none is wanted.
  uint32_t remainingMs(bool enabled, bool error_state, uint32_t now_ms) {
    if (!enabled || !error_state) {
      waiting = false;
      failed_retries = 0;
      return UINT32_MAX;
    }
    if (!waiting) {
      waiting = true;
      since_ms = now_ms;
    }
    const uint32_t delay = delayMs(failed_retries);
    const uint32_t elapsed = now_ms - since_ms;
    return elapsed >= delay ? 0 : delay - elapsed;
  }

  // The retry ran: count it and start the next wait.
  void retried(bool recovered, uint32_t now_ms) {
    if (recovered) {
      waiting = false;
      failed_retries = 0;
      return;
    }
    if (failed_retries < UINT32_MAX) ++failed_retries;
    since_ms = now_ms;
  }
};

}  // namespace local_camera_retry
