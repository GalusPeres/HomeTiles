#pragma once

#include <stdint.h>

// Notices a panel that gets no picture any more. An ESP32-S3 sends an RGB
// panel its picture without a pause; when that stops, the screen is black and
// nothing on it answers, while everything else goes on, the Web Admin too
// (Guition S3 2026-12-27, after the stored crash dump was deleted). Every
// driver starts the stream anew after a flash write, but only once, and nobody
// looked whether it came back.
//
// Lost is a stream whose frames no longer end, or one the driver stopped
// watching and never saw start again (`unsure`). Pure, so a host test can run
// it; device.cpp asks once per loop pass and has the board start it anew.
class RgbStreamCheck {
 public:
  // A frame takes 24 ms, with the update check's slower clock 48.
  static constexpr uint32_t kStillMs = 500;
  // The loop may come back from something that held all interrupts off: the
  // second look is the one that counts.
  static constexpr uint32_t kSecondLookMs = 150;
  static constexpr uint32_t kRetryMs = 2000;
  static constexpr uint8_t kMostTries = 5;
  // Going again for so long: the next loss gets all its tries.
  static constexpr uint32_t kWellMs = 60000;

  // True: start it anew now.
  bool lost(uint32_t frames, bool unsure, uint32_t now_ms) {
    if (!known_ || frames != frames_) {
      known_ = true;
      frames_ = frames;
      moved_ms_ = now_ms;
      suspected_ = false;
      if (!unsure) {
        if (tries_ && now_ms - tried_ms_ >= kWellMs) tries_ = 0;
        return false;
      }
    } else if (!unsure) {
      if (now_ms - moved_ms_ < kStillMs) return false;
      if (!suspected_) {
        suspected_ = true;
        suspected_ms_ = now_ms;
        return false;
      }
      if (now_ms - suspected_ms_ < kSecondLookMs) return false;
    }
    if (tries_ >= kMostTries || (tries_ && now_ms - tried_ms_ < kRetryMs)) return false;
    ++tries_;
    tried_ms_ = now_ms;
    still_ms_ = now_ms - moved_ms_;
    suspected_ = false;
    return true;
  }

  // Of the last loss.
  uint8_t tries() const { return tries_; }
  uint32_t still_ms() const { return still_ms_; }

 private:
  bool known_ = false;
  bool suspected_ = false;
  uint8_t tries_ = 0;
  uint32_t frames_ = 0;
  uint32_t moved_ms_ = 0;
  uint32_t suspected_ms_ = 0;
  uint32_t tried_ms_ = 0;
  uint32_t still_ms_ = 0;
};
