#pragma once

#include <stdint.h>

// The finger comes before the browser.
//
// The loop that draws and reads the touch also puts the Web Admin's answers
// together, a folder takes 0.25 to 0.35 s. While the panel is touched, and for
// the moment a page or a popup needs to come to rest, the next request waits;
// a browser does not notice. A finger that stays down does not lock the Web
// Admin out: now and then one request goes through.
class WebTouchFirst {
 public:
  static constexpr uint32_t kRestMs = 300;
  static constexpr uint32_t kLongestWaitMs = 1500;

  bool waits(uint32_t now_ms, uint32_t touched_ms) {
    if (now_ms - touched_ms >= kRestMs) {
      waiting_ = false;
      return false;
    }
    if (!waiting_) {
      waiting_ = true;
      since_ms_ = now_ms;
    }
    if (now_ms - since_ms_ < kLongestWaitMs) return true;
    waiting_ = false;
    return false;
  }

 private:
  bool waiting_ = false;
  uint32_t since_ms_ = 0;
};
