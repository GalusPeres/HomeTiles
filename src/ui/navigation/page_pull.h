#pragma once

#include <stdint.h>

namespace page_slide {

// When a finger begins to pull a page along (user 2026-12-23 on b27: a slow
// swipe was not taken, and the finger had to go some way before it was). Goes
// by the touch chip's own points: getTouch() hands them to taps 40 ms later on
// the Guition V2. The one before has to be on its way already, a chip moves
// its last point before a lift by up to 20 pixels. Whole numbers only, no
// LVGL: test-page-pull.mjs.
class Pull {
 public:
  // Where the finger goes.
  enum class Way : uint8_t { None, Left, Right, Up, Down };

  // It came down there. `tap`: so far a quick tap may roll; `slow`: from here
  // on a finger that is down longer than a tap pulls.
  void begin(int32_t x, int32_t y, uint32_t us, int32_t tap, int32_t slow) {
    x_ = x;
    y_ = y;
    down_us_ = us;
    tap_ = tap;
    slow_ = slow;
    way_ = Way::None;
    dx_ = dy_ = 0;
    kept_ = 0;
    keep(us);
  }

  // A new point of the chip.
  void add(int32_t x, int32_t y, uint32_t us) {
    const int32_t before_dx = dx_, before_dy = dy_;
    dx_ = x - x_;
    dy_ = y - y_;
    keep(us);
    const int32_t wide = dx_ < 0 ? -dx_ : dx_, high = dy_ < 0 ? -dy_ : dy_;
    const int32_t least = us - down_us_ < kTapUs ? tap_ : slow_;
    way_ = Way::None;
    // Clearly sideways or clearly up and down, and the point before at least
    // half as far that way.
    if (wide >= least && wide * 2 > high * 3) {
      if ((dx_ < 0 ? -before_dx : before_dx) * 2 >= least) way_ = dx_ < 0 ? Way::Left : Way::Right;
    } else if (high >= least && high * 2 > wide * 3) {
      if ((dy_ < 0 ? -before_dy : before_dy) * 2 >= least) way_ = dy_ < 0 ? Way::Up : Way::Down;
    }
  }

  Way way() const { return way_; }

  // The last places the finger went to: the page starts with them, at the
  // finger and at its speed.
  struct Place {
    uint32_t us = 0;
    int16_t dx = 0;  // from where it came down
    int16_t dy = 0;
  };
  static constexpr uint32_t kPlaces = 12;
  uint32_t places() const { return kept_ < kPlaces ? kept_ : kPlaces; }
  Place place(uint32_t i) const { return places_[(kept_ - places() + i) % kPlaces]; }
  uint32_t down_us() const { return down_us_; }

 private:
  // Taps on the panels lasted 44 to 155 ms (V2 and S3 logs, b24 to b27).
  static constexpr uint32_t kTapUs = 120000;

  void keep(uint32_t us) {
    if (kept_) {
      const Place& last = places_[(kept_ - 1) % kPlaces];
      if (last.dx == dx_ && last.dy == dy_) return;
    }
    places_[kept_ % kPlaces] = {us, static_cast<int16_t>(dx_), static_cast<int16_t>(dy_)};
    ++kept_;
  }

  int32_t x_ = 0;
  int32_t y_ = 0;
  uint32_t down_us_ = 0;
  int32_t tap_ = 0;
  int32_t slow_ = 0;
  Way way_ = Way::None;
  int32_t dx_ = 0;
  int32_t dy_ = 0;
  uint32_t kept_ = 0;
  Place places_[kPlaces] = {};
};

}  // namespace page_slide
