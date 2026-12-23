#pragma once

#include <stdint.h>

namespace page_slide {

// When a finger begins to pull a page along (user 2026-12-23 on b27: a slow
// swipe was not taken, and the finger had to go some way before it was). Goes
// by the touch chip's own points: getTouch() hands them to taps 40 ms later on
// the Guition V2. Two of them in a row have to lie on the same side, a chip
// moves its last point before a lift by up to 20 pixels. Whole numbers only,
// no LVGL: test-page-pull.mjs.
class Pull {
 public:
  // Where the finger goes.
  enum class Way : uint8_t { None, Left, Right, Up, Down };

  // It came down there. `tap`: so far a quick tap may roll; `slow`: from here
  // on a finger that is down longer than a tap pulls.
  void begin(int32_t x, int32_t y, int32_t tap, int32_t slow) {
    x_ = x;
    y_ = y;
    tap_ = tap;
    slow_ = slow;
    way_ = Way::None;
    points_ = 0;
    kept_ = 0;
  }

  // A new point of the chip, so long after it came down.
  void add(int32_t x, int32_t y, uint32_t held_ms) {
    const int32_t dx = x - x_, dy = y - y_;
    const int32_t wide = dx < 0 ? -dx : dx, high = dy < 0 ? -dy : dy;
    const int32_t least = held_ms < kTapMs ? tap_ : slow_;
    // Clearly sideways or clearly up and down.
    Way way = Way::None;
    if (wide >= least && wide * 2 > high * 3) way = dx < 0 ? Way::Left : Way::Right;
    else if (high >= least && high * 2 > wide * 3) way = dy < 0 ? Way::Up : Way::Down;
    points_ = way == Way::None ? 0 : way == way_ ? (points_ < 2 ? points_ + 1 : 2) : 1;
    way_ = way;
    keep(dx, dy, held_ms);
  }

  Way way() const { return points_ >= 2 ? way_ : Way::None; }

  // The last places the finger went to, for the log: when, and how far from
  // where it came down.
  struct Place {
    uint16_t ms = 0;
    int16_t dx = 0;
    int16_t dy = 0;
  };
  static constexpr uint32_t kPlaces = 12;
  uint32_t places() const { return kept_ < kPlaces ? kept_ : kPlaces; }
  Place place(uint32_t i) const { return places_[(kept_ - places() + i) % kPlaces]; }

 private:
  // Taps on the panels lasted 44 to 155 ms (V2 and S3 logs, b24 to b27).
  static constexpr uint32_t kTapMs = 120;

  void keep(int32_t dx, int32_t dy, uint32_t held_ms) {
    if (kept_) {
      const Place& last = places_[(kept_ - 1) % kPlaces];
      if (last.dx == dx && last.dy == dy) return;
    }
    places_[kept_ % kPlaces] = {static_cast<uint16_t>(held_ms), static_cast<int16_t>(dx), static_cast<int16_t>(dy)};
    ++kept_;
  }

  int32_t x_ = 0;
  int32_t y_ = 0;
  int32_t tap_ = 0;
  int32_t slow_ = 0;
  Way way_ = Way::None;
  uint8_t points_ = 0;
  uint32_t kept_ = 0;
  Place places_[kPlaces] = {};
};

}  // namespace page_slide
