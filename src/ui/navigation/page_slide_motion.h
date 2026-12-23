#pragma once

#include <stdint.h>

// Where a page slide stands: how far the new page has come in, in pixels of
// the screen's width. The finger sets where it should be; next() is asked once
// for every picture the panel shows, from its interrupt, so the slide moves in
// every picture even while the loop draws a page. Whole numbers only.
namespace page_slide {

class Motion {
 public:
  // `limit`: how far it may come in before the new page is drawn (open()).
  void begin(int32_t width, int32_t limit) {
    width_ = width;
    limit_ = limit;
    target_ = 0;
    place_ = 0;
    settling_ = false;
    settled_ = false;
  }
  void open() { limit_ = width_; }

  void follow(int32_t distance) {
    if (settling_) return;
    target_ = distance < 0 ? 0 : distance > limit_ ? limit_ : distance;
  }

  // Lets go: on to the new page (forward) or back. `speed` is the finger's, in
  // pixels per second towards that end; a quick one ends sooner.
  void settle(bool forward, int32_t speed, uint32_t now_us) {
    from_ = place_;
    to_ = forward ? width_ : 0;
    const int32_t way = to_ > from_ ? to_ - from_ : from_ - to_;
    // The curve starts three times as fast as an even one: this long, it goes
    // on at the finger's own speed.
    uint32_t us = kLongestUs;
    if (speed > 0) {
      const uint64_t own = static_cast<uint64_t>(way) * 3000000U / static_cast<uint32_t>(speed);
      if (own < us) us = static_cast<uint32_t>(own);
    }
    // A short way takes less time than the whole width.
    const uint32_t by_way = kShortestUs + static_cast<uint32_t>(
        static_cast<uint64_t>(kLongestUs - kShortestUs) * static_cast<uint32_t>(way) / static_cast<uint32_t>(width_ > 0 ? width_ : 1));
    if (us > by_way) us = by_way;
    if (us < kShortestUs) us = kShortestUs;
    lasts_us_ = us;
    since_us_ = now_us;
    settled_ = false;
    settling_ = true;
  }

  // To the end of the way at once (another touch, a popup).
  void jump() {
    if (!settling_) return;
    lasts_us_ = 0;
  }

  // The place in the picture that starts now.
  __attribute__((always_inline)) inline int32_t next(uint32_t now_us) {
    if (settling_) {
      const uint32_t gone = now_us - since_us_;
      if (gone >= lasts_us_) {
        place_ = to_;
        settled_ = true;
        return place_;
      }
      // Slows down towards the end: what is left shrinks with its cube.
      const int64_t left = 1024 - static_cast<int64_t>(gone) * 1024 / lasts_us_;
      place_ = to_ - static_cast<int32_t>((static_cast<int64_t>(to_ - from_) * left * left * left) >> 30);
      return place_;
    }
    // Most of the way to the finger in every picture: its points come at
    // uneven times, which the picture would show as a tremble.
    const int32_t gap = target_ - place_;
    const int32_t step = gap * 5 / 8;
    place_ = step != 0 ? place_ + step : target_;
    return place_;
  }

  int32_t place() const { return place_; }
  bool settling() const { return settling_; }
  // The end is in the picture that is being shown.
  bool settled() const { return settled_; }

 private:
  static constexpr uint32_t kShortestUs = 90000;
  static constexpr uint32_t kLongestUs = 210000;

  int32_t width_ = 0;
  volatile int32_t limit_ = 0;
  volatile int32_t target_ = 0;
  volatile int32_t place_ = 0;
  int32_t from_ = 0;
  int32_t to_ = 0;
  uint32_t since_us_ = 0;
  volatile uint32_t lasts_us_ = 0;
  volatile bool settling_ = false;
  volatile bool settled_ = false;
};

// The finger's speed over its last points, in pixels per second.
class Speed {
 public:
  void clear() { count_ = 0; }
  void add(int32_t x, uint32_t now_ms) {
    if (count_ == kPoints) {
      for (uint32_t i = 1; i < kPoints; ++i) points_[i - 1] = points_[i];
      --count_;
    }
    points_[count_++] = {x, now_ms};
  }
  // Points older than kWindowMs say nothing about how it was let go; a finger
  // that rested before the lift has no speed.
  int32_t at(uint32_t now_ms) const {
    if (count_ < 2) return 0;
    const Point& last = points_[count_ - 1];
    if (now_ms - last.ms > kRestMs) return 0;
    for (uint32_t i = 0; i + 1 < count_; ++i) {
      if (now_ms - points_[i].ms > kWindowMs) continue;
      const int32_t ms = static_cast<int32_t>(last.ms - points_[i].ms);
      return ms > 0 ? (last.x - points_[i].x) * 1000 / ms : 0;
    }
    return 0;
  }

 private:
  static constexpr uint32_t kPoints = 8;
  static constexpr uint32_t kWindowMs = 90;
  static constexpr uint32_t kRestMs = 70;
  struct Point {
    int32_t x;
    uint32_t ms;
  };
  Point points_[kPoints] = {};
  uint32_t count_ = 0;
};

// Whether the page turns when the finger lets go. `moved`: from where it came
// down towards the new page; `speed`: towards it, in pixels per second. A
// quick finger needs two thirds of the distance: a tap that slipped is over
// before that.
constexpr bool turns(int32_t moved, int32_t speed, int32_t distance) {
  return (moved * 3 >= distance * 2 && speed > 300) || (moved >= distance && speed > -300);
}

}  // namespace page_slide
