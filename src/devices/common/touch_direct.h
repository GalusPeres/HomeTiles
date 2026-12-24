#pragma once

#include <stdint.h>

// Where the finger is, before the touch chip's own filter. The Guition S3's
// GT911 (a copy with an ARM core, version 250, settings fixed) reports a place that
// trails the finger as if on a string: 24 to 35 pixels on a slow drag, up to 52,
// and it stays 25 behind when the finger comes to rest (b32 and b33 logs,
// 2026-12-23; user: "immer schon", on every slider). What it measured is in its
// memory at the same time, always at the same place: the signal's weight over
// its grid of 14 x 12, and that weight times the column and times the row. At
// the first report of a touch, which the chip does not filter, both places are
// the same within 2 pixels.
//
// No documented registers, and other units may have another chip: used from the
// first touch on that starts at the same place in both, and no more when they
// disagree. The other 480x480 S3 boards name a GT911 as well (user 2026-12-24:
// "alle S3, also mit diesem Touch-Chip"), nobody has seen this on them: three
// touches far from each other have to agree there first. Only read, never
// written. No Arduino, no LVGL: test-s3-touch-direct.mjs.
class DirectTouch {
 public:
  // `proven`: a board on which it was seen to be right.
  explicit DirectTouch(bool proven) : proven_(proven) {}

  static constexpr uint16_t kRegister = 0x8A04;
  static constexpr uint32_t kBytes = 12;
  static constexpr int32_t kSize = 480;
  static constexpr int32_t kColumns = 14, kRows = 12;

  struct Place {
    int32_t x = 0;  // for the UI: calm at rest
    int32_t y = 0;
    int32_t now_x = 0;  // as measured
    int32_t now_y = 0;
  };
  // For the log of test builds.
  struct Touch {
    int32_t chip_x = 0, chip_y = 0, own_x = 0, own_y = 0;  // at the start
    int32_t weight = 0;
    int32_t behind_most = 0, behind_sum = 0;  // the chip's place after this one
    uint32_t reports = 0, skipped = 0;
    bool used = false;
  };

  // Whether report() needs the chip's own place this time. Reading both took
  // the panel 5 ms longer to draw a page (b35: 34 instead of 29 ms of copying,
  // the finger is read meanwhile); with a finger that is followed directly the
  // chip's place only watches over it.
  bool needs_chip(bool first, uint32_t points) const { return !proven_ || first || !used_ || apart_ || points > 1 || same_ >= 4 || touch_.reports % 8 == 7; }

  // A new report of the chip: a finger at `chip_x`, `chip_y` (the last known
  // place where it was not needed), `first` of a touch, `points` fingers.
  // `read(reg, to, bytes)` reads the chip. False: the chip's place it is.
  template <typename Read>
  bool report(Read&& read, bool first, uint32_t points, int32_t chip_x, int32_t chip_y, Place& place) {
    if (first) {
      touch_ = Touch{};
      used_ = apart_ = false;
    }
    if (points > 1) {
      // The weight may be the other finger's: on with the chip's steps.
      if (used_ && !apart_) {
        apart_ = true;
        apart_x_ = shown_x_ - chip_x;
        apart_y_ = shown_y_ - chip_y;
      }
    }
    if (apart_) return show(place, limit(chip_x + apart_x_), limit(chip_y + apart_y_));
    // Without an answer at the start it tries again with the next report.
    if (!first && !used_ && !trusted()) return false;
    int32_t weight = 0, x16 = 0, y16 = 0;
    const bool known = measure(read, first || !used_, weight, x16, y16);
    if (first || !used_) return start(first, known, weight, x16, y16, chip_x, chip_y, place);
    ++touch_.reports;
    // A finger's weight is never twice the same for long: one that stands still
    // while the chip's place goes on is none.
    if (known && weight == same_weight_ && x16 == same_x16_ && y16 == same_y16_) {
      if (++same_ >= 8 && most(away(chip_x - same_chip_x_), away(chip_y - same_chip_y_)) >= 12) {
        forget();
        apart_ = true;
        apart_x_ = shown_x_ - chip_x;
        apart_y_ = shown_y_ - chip_y;
        return show(place, shown_x_, shown_y_);
      }
    } else {
      same_ = 0;
      same_weight_ = weight;
      same_x16_ = x16;
      same_y16_ = y16;
      same_chip_x_ = chip_x;
      same_chip_y_ = chip_y;
    }
    // A finger that lifts leaves less and less weight, and its middle wanders.
    // One that only goes lighter counts again after a quarter of a second.
    most_weight_ -= most_weight_ / 32;
    if (known && weight > most_weight_) most_weight_ = weight;
    if (!known || weight * 5 < most_weight_ * 2) {
      ++touch_.skipped;
      return show(place, shown_x_, shown_y_);
    }
    // What the chip corrected at the start is gone after 48 pixels.
    const int32_t way = most(away(x16 - start_x16_), away(y16 - start_y16_));
    if (way > way16_) way16_ = way;
    const int32_t left16 = way16_ < kFade16 ? kFade16 - way16_ : 0;
    const int32_t to_x16 = x16 + off_x16_ * left16 / kFade16, to_y16 = y16 + off_y16_ * left16 / kFade16;
    // No finger goes that far in a report, unless it says so again.
    if (most(away(to_x16 - x16_), away(to_y16 - y16_)) > kJump16 && ++jumps_ < 3) {
      ++touch_.skipped;
      return show(place, shown_x_, shown_y_);
    }
    jumps_ = 0;
    follow(x16_, to_x16);
    follow(y16_, to_y16);
    settle(shown_x_, x16_);
    settle(shown_y_, y16_);
    const int32_t behind = most(away(chip_x - shown_x_), away(chip_y - shown_y_));
    touch_.behind_sum += behind;
    if (behind > touch_.behind_most) touch_.behind_most = behind;
    // The chip's place is never that far away for long.
    far_ = behind > kFar ? far_ + 1 : 0;
    if (!proven_ && far_ >= 5) {
      forget();
      apart_ = true;
      apart_x_ = shown_x_ - chip_x;
      apart_y_ = shown_y_ - chip_y;
      return show(place, shown_x_, shown_y_);
    }
    show(place, limit(shown_x_), limit(shown_y_));
    place.now_x = limit((to_x16 + 8) >> 4);
    place.now_y = limit((to_y16 + 8) >> 4);
    return true;
  }

  const Touch& touch() const { return touch_; }
  // It has agreed with the chip often enough to be used.
  bool trusted() const {
    return proven_ ? trust_ >= kTrusted : trust_ >= kTrustedUnproven && most_x_ - least_x_ >= kWide && most_y_ - least_y_ >= kWide;
  }
  bool used() const { return used_; }

 private:
  static constexpr int32_t kTrusted = 1, kMostTrust = 6;
  // On other boards: how many touches, how far apart in both directions, and
  // how far the chip's place may stay behind afterwards.
  static constexpr int32_t kTrustedUnproven = 3, kWide = 120, kFar = 140;
  // How far both may be from each other at the start: the same place, or a
  // finger that already went on when it came down (b34: 10 to 16 pixels in one
  // of four touches, the panel was still drawing), or a flick.
  static constexpr int32_t kSame16 = 10 * 16, kFlick16 = 80 * 16;
  static constexpr int32_t kFade16 = 48 * 16, kJump16 = 160 * 16;

  static int32_t away(int32_t d) { return d < 0 ? -d : d; }
  static int32_t most(int32_t a, int32_t b) { return a > b ? a : b; }
  static int32_t limit(int32_t v) { return v < 0 ? 0 : v > kSize - 1 ? kSize - 1 : v; }

  // The place in 1/16 pixels: `sum` / `weight` is a knot's number, its middle
  // half a knot further. Beyond the outer knots' inner edge half of the finger
  // is off the grid: the middle comes no nearer than about 20 pixels to the
  // rim.
  static int32_t along(int32_t sum, int32_t weight, int32_t knots) {
    const int32_t knot16 = kSize * 16 / knots, size16 = kSize * 16;
    int32_t at = static_cast<int32_t>(static_cast<int64_t>(sum) * knot16 / weight) + knot16 / 2;
    if (at < knot16) at = knot16 - (knot16 - at) * 11 / 5;
    if (at > size16 - knot16) at = size16 - knot16 + (at - size16 + knot16) * 11 / 5;
    return at;
  }

  // Where the finger is expected, one reading is enough. Anywhere else half of
  // it may be from the chip's next picture: twice the same then.
  template <typename Read>
  bool measure(Read& read, bool alone, int32_t& weight, int32_t& x16, int32_t& y16) {
    uint8_t last[kBytes] = {}, now[kBytes] = {};
    if (!read(kRegister, last, kBytes)) return false;
    if (!alone && place_of(last, weight, x16, y16)) {
      const int32_t off = most(away(x16 - seen_x16_ - step_x16_), away(y16 - seen_y16_ - step_y16_));
      if (off <= 2 * 16 + most(away(step_x16_), away(step_y16_)) / 4) return see(alone, x16, y16);
    }
    for (int tries = 0; tries < 3; ++tries) {
      if (!read(kRegister, now, kBytes)) return false;
      bool same = true;
      for (uint32_t i = 0; i < kBytes; ++i) {
        same = same && now[i] == last[i];
        last[i] = now[i];
      }
      if (!same) continue;
      return place_of(now, weight, x16, y16) && see(alone, x16, y16);
    }
    return false;
  }
  static bool place_of(const uint8_t* from, int32_t& weight, int32_t& x16, int32_t& y16) {
    weight = word(from);
    const int32_t columns = word(from + 4), rows = word(from + 8);
    if (weight < 40 || weight > 20000 || columns < 0 || rows < 0 || columns > weight * (kColumns - 1) || rows > weight * (kRows - 1)) return false;
    x16 = along(columns, weight, kColumns);
    y16 = along(rows, weight, kRows);
    return true;
  }
  bool see(bool alone, int32_t x16, int32_t y16) {
    step_x16_ = alone ? 0 : x16 - seen_x16_;
    step_y16_ = alone ? 0 : y16 - seen_y16_;
    seen_x16_ = x16;
    seen_y16_ = y16;
    return true;
  }
  static int32_t word(const uint8_t* p) {
    return static_cast<int32_t>(static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 | static_cast<uint32_t>(p[3]) << 24);
  }

  // The chip's first report is not filtered.
  bool start(bool first, bool known, int32_t weight, int32_t x16, int32_t y16, int32_t chip_x, int32_t chip_y, Place& place) {
    touch_.chip_x = chip_x;
    touch_.chip_y = chip_y;
    touch_.weight = weight;
    touch_.own_x = known ? (x16 + 8) >> 4 : -1;
    touch_.own_y = known ? (y16 + 8) >> 4 : -1;
    constexpr int32_t kRim = 60;
    const bool inside = chip_x >= kRim && chip_y >= kRim && chip_x < kSize - kRim && chip_y < kSize - kRim;
    const int32_t apart = known ? most(away(x16 - chip_x * 16), away(y16 - chip_y * 16)) : kSize * 16;
    if (first && known) {
      // Also at the rim (b35: the swipes up there went by the chip's place
      // until the first touch further in).
      if (!proven_) {
        agree(apart, inside, chip_x, chip_y);
      } else if (apart <= kSame16) {
        if (trust_ < kMostTrust) ++trust_;
      } else if (inside && apart > kFlick16 && trust_ > 0) {
        --trust_;
      }
    }
    used_ = touch_.used = trusted() && apart <= kFlick16;
    if (!used_) return false;
    // At the rim both may differ a little; there, and where the UI had the
    // chip's place already, it starts at that one.
    const bool from_chip = !first || (!inside && apart <= 30 * 16);
    start_x16_ = x16;
    start_y16_ = y16;
    off_x16_ = from_chip ? chip_x * 16 - x16 : 0;
    off_y16_ = from_chip ? chip_y * 16 - y16 : 0;
    x16_ = x16 + off_x16_;
    y16_ = y16 + off_y16_;
    way16_ = 0;
    jumps_ = same_ = far_ = 0;
    most_weight_ = weight;
    shown_x_ = limit((x16_ + 8) >> 4);
    shown_y_ = limit((y16_ + 8) >> 4);
    return show(place, shown_x_, shown_y_);
  }

  void forget() {
    trust_ = 0;
    least_x_ = least_y_ = kSize;
    most_x_ = most_y_ = 0;
  }
  // Memory that means something else agrees by chance once in several hundred
  // touches; one that is off anywhere starts the count again.
  void agree(int32_t apart, bool inside, int32_t x, int32_t y) {
    if (apart > (trusted() ? kFlick16 : kSame16)) {
      if (inside) forget();
      return;
    }
    if (trust_ < kMostTrust) ++trust_;
    if (x < least_x_) least_x_ = x;
    if (y < least_y_) least_y_ = y;
    if (x > most_x_) most_x_ = x;
    if (y > most_y_) most_y_ = y;
  }

  bool show(Place& place, int32_t x, int32_t y) {
    place.x = place.now_x = x;
    place.y = place.now_y = y;
    return true;
  }
  // It trembles by a third of a pixel at rest: slowly within a pixel, most of
  // the way at once beyond, so a slow drag is about a pixel behind.
  static void follow(int32_t& at16, int32_t to16) {
    const int32_t gap = to16 - at16;
    const int32_t beyond = gap > 16 ? gap - 16 : gap < -16 ? gap + 16 : 0;
    at16 += beyond * 5 / 8 + (gap - beyond) / 5;
  }
  // Whole pixels that do not flip while the finger rests between two.
  static void settle(int32_t& shown, int32_t at16) {
    if (away(at16 - shown * 16) >= 12) shown = (at16 + 8) >> 4;
  }

  const bool proven_;
  Touch touch_;
  int32_t trust_ = 0;
  int32_t least_x_ = kSize, least_y_ = kSize, most_x_ = 0, most_y_ = 0, far_ = 0;
  bool used_ = false, apart_ = false;
  int32_t start_x16_ = 0, start_y16_ = 0, off_x16_ = 0, off_y16_ = 0, way16_ = 0;
  int32_t x16_ = 0, y16_ = 0, shown_x_ = 0, shown_y_ = 0;
  int32_t apart_x_ = 0, apart_y_ = 0;
  int32_t seen_x16_ = 0, seen_y16_ = 0, step_x16_ = 0, step_y16_ = 0;
  int32_t most_weight_ = 0, jumps_ = 0;
  int32_t same_ = 0, same_weight_ = 0, same_x16_ = 0, same_y16_ = 0, same_chip_x_ = 0, same_chip_y_ = 0;
};
