#pragma once

#include <stdint.h>

#include "src/ui/navigation/page_slide_motion.h"

// Where a finger that drags a control is at the time a picture is drawn. The
// touch chips' points come at uneven times and tremble; a control that went to
// the newest one moved in jerks. This is the line through the last points
// (page_slide::Finger), as for a page and the graph's cursor. Whole pixels
// with one pixel of hysteresis, so a value under a resting finger stays.
class DragPoint {
 public:
  struct Place {
    int32_t x = 0;
    int32_t y = 0;
  };

  // `held`: the chip moves its last point before a lift (GSL3680, 2 to 20
  // pixels): a point counts once the next reading still sees the finger.
  void begin(int32_t x, int32_t y, uint32_t us, bool direct, bool held) {
    const page_slide::Follow follow = direct ? page_slide::kAtTheFinger : page_slide::Follow{};
    x_.begin(follow);
    y_.begin(follow);
    x_.add(x, us);
    y_.add(y, us);
    shown_ = {x, y};
    held_ = held;
    waits_ = false;
    // From the middle of the line's points to where the line is read, which
    // is 12 ms back.
    middle_us_ = static_cast<int32_t>(follow.window_us / 2) - 12000;
  }

  // A reading that still sees the finger, before its point is added.
  void still_down() {
    if (!waits_) return;
    waits_ = false;
    x_.add(waiting_.x, waiting_us_);
    y_.add(waiting_.y, waiting_us_);
  }

  void add(int32_t x, int32_t y, uint32_t us) {
    if (held_) {
      waiting_ = {x, y};
      waiting_us_ = us;
      waits_ = true;
      return;
    }
    x_.add(x, us);
    y_.add(y, us);
  }

  // The place at `us`, a moment ahead of `now_us`.
  Place at(uint32_t us, uint32_t now_us) {
    const int32_t ahead_us = static_cast<int32_t>(us - now_us) + middle_us_;
    shown_.x = settle(x_, us, ahead_us, shown_.x);
    shown_.y = settle(y_, us, ahead_us, shown_.y);
    return shown_;
  }

 private:
  // Up to this speed a finger may as well rest and tremble.
  static constexpr int32_t kRests = 20;
  static constexpr int32_t kMoves = 100;

  static int32_t settle(const page_slide::Finger& finger, uint32_t us, int32_t ahead_us, int32_t shown) {
    page_slide::Finger::Line line;
    if (!finger.at(us, line)) return shown;
    // Drawn on into the next frame, a trembling finger's line swings by some
    // pixels: a slow one stays nearer to the middle of its last points.
    const int32_t speed = line.speed < 0 ? -line.speed : line.speed;
    if (speed < kMoves && ahead_us > 0) {
      const int32_t part = speed <= kRests ? 0 : (speed - kRests) * 256 / (kMoves - kRests);
      line.place16 -= static_cast<int32_t>(static_cast<int64_t>(line.speed) * 16 * ahead_us / 1000000 * (256 - part) / 256);
    }
    const int32_t off16 = line.place16 - shown * 16;
    return off16 >= 16 || off16 <= -16 ? (line.place16 + 8) >> 4 : shown;
  }

  page_slide::Finger x_;
  page_slide::Finger y_;
  Place shown_;
  Place waiting_;
  uint32_t waiting_us_ = 0;
  int32_t middle_us_ = 0;
  bool held_ = false;
  bool waits_ = false;
};
