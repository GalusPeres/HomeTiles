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

  // `direct`: the points are the finger's own, with the chip's time (add).
  void begin(int32_t x, int32_t y, uint32_t us, bool direct) {
    const page_slide::Follow follow = direct ? page_slide::kAtTheFinger : page_slide::Follow{};
    x_.begin(follow);
    y_.begin(follow);
    x_.add(x, us);
    y_.add(y, us);
    shown_ = {x, y};
    seen_ = {x, y};
    seen_us_ = read_us_ = us;
    waits_ = false;
    // From the middle of the line's points to where the line is read, which
    // is 12 ms back.
    middle_us_ = static_cast<int32_t>(follow.window_us / 2) - 12000;
  }

  void add(int32_t x, int32_t y, uint32_t us) {
    x_.add(x, us);
    y_.add(y, us);
  }

  // A reading of a chip that looks for the finger at its own times (GSL3680,
  // 60 times a second) and is asked at others. A new place came between the
  // last two readings; with the time of the reading it was off by as much as
  // the finger goes in a picture, once ahead and once behind (V2 video b39).
  // The same place again is no new one.
  void read(int32_t x, int32_t y, uint32_t us) {
    const uint32_t since_us = us - read_us_;
    read_us_ = us;
    if (x != seen_.x || y != seen_.y) {
      count_waiting();
      seen_ = {x, y};
      seen_us_ = us - (since_us < kReportUs ? since_us : kReportUs) / 2;
      // The chip moves its last place before a lift, by 2 to 20 pixels. Under
      // a finger that rests one waits until the next place, or the time for
      // it, still finds the finger.
      if (moves(us)) add(x, y, seen_us_);
      else waits_ = true;
    } else if (us - seen_us_ > kReportUs + kLateUs) {
      // Time for a new one, and it is the same: the finger rests.
      count_waiting();
      seen_us_ = us - kLateUs;
      add(x, y, seen_us_);
    }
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
  static constexpr uint32_t kReportUs = 17000;
  static constexpr uint32_t kLateUs = 5000;

  void count_waiting() {
    if (!waits_) return;
    waits_ = false;
    add(seen_.x, seen_.y, seen_us_);
  }
  bool moves(uint32_t us) const {
    page_slide::Finger::Line x, y;
    return x_.at(us, x) && y_.at(us, y) && (x.speed >= kMoves || x.speed <= -kMoves || y.speed >= kMoves || y.speed <= -kMoves);
  }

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
  Place seen_;
  uint32_t seen_us_ = 0;
  uint32_t read_us_ = 0;
  int32_t middle_us_ = 0;
  bool waits_ = false;  // the place seen last does not count yet
};
