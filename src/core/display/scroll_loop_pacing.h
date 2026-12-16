#pragma once

#include <stdint.h>

// While something is scrolled, the loop's services (Web Admin, network,
// timers, queues) run every kPeriodMs instead of after every frame. On the
// V2 they took 5.4-6.5 ms between two 26 ms scroll frames of the Settings
// page (b10 ScrollPerf out_us, 2026-12-16): 31 frames a second where the
// drawing alone allows 38.
namespace scroll_loop_pacing {

constexpr uint32_t kPeriodMs = 20;

// True: the loop goes straight to its next frame. `last_service_ms` is the
// caller's memory of the last pass that ran the services.
inline bool defer(bool scrolling, uint32_t now_ms, uint32_t& last_service_ms) {
  if (!scrolling || now_ms - last_service_ms >= kPeriodMs) {
    last_service_ms = now_ms;
    return false;
  }
  return true;
}

}  // namespace scroll_loop_pacing
