#pragma once

#include <stdint.h>

// How a card opens and closes (user 2026-12-23: a popup grows out of its
// middle, the head's cards out of their corner, "wirklich nur ganz, ganz
// kurz"): two or three pictures in which the whole card is smaller, its text
// too. b20 left out the card's middle instead, and its text came apart. Pure,
// for both panels' DMA lists and the host tests.
namespace card_grow {

enum class From : uint8_t { Middle, TopLeft, TopRight };

struct Rect {
  int32_t x = 0;
  int32_t y = 0;
  int32_t w = 0;
  int32_t h = 0;
};

// A card that opens or closes, in the UI's coordinates.
struct Card {
  Rect rect;
  Rect outer;          // with its shadow
  From from = From::Middle;
  int32_t radius = 0;  // of its corners
  bool opening = true;
};

__attribute__((always_inline)) constexpr int32_t clamp(int32_t value, int32_t low, int32_t high) { return value < low ? low : value > high ? high : value; }

// The sizes between nothing and the whole card, in sixteenths: the P4's
// picture engine scales by no other steps. One panel picture each, opening
// from the first to the last, closing backwards.
constexpr uint32_t kMostSizes = 3;
struct Sizes {
  uint32_t count = 0;
  uint8_t of16[kMostSizes] = {0, 0, 0};
};
constexpr Sizes kThreeSizes = {3, {12, 14, 15}};
constexpr Sizes kTwoSizes = {2, {13, 15, 0}};
// Two for a slow panel (the S3 shows 42 pictures a second) and for the whole
// screen, which takes long to scale and moves far as it is.
constexpr const Sizes& sizes_for(uint32_t period_us, int32_t pixels) {
  return period_us > 20000U || pixels > 700000 ? kTwoSizes : kThreeSizes;
}

// Where the card lies at that size. `step`: its upper and lower edge stand on
// so many pixels. `one_way`: a panel that puts whole rows together (the S3)
// makes the card flatter and leaves its width.
constexpr Rect shrunk(const Rect& card, From from, int32_t of16, int32_t step, bool one_way) {
  Rect out = card;
  out.h = card.h * of16 / 16 / step * step;
  if (!one_way) out.w = card.w * of16 / 16;
  if (from == From::Middle) {
    out.x = card.x + (card.w - out.w) / 2;
    out.y = card.y + (card.h - out.h) / 2 / step * step;
  } else if (from == From::TopRight) {
    out.x = card.x + card.w - out.w;
  }
  return out;
}

// Which picture comes next. A size that is not made yet is waited for.
class Run {
 public:
  static constexpr int32_t kWithout = -1;  // the screen without the card
  static constexpr int32_t kWhole = 100;   // the one with it

  void begin(bool opening, uint32_t sizes) {
    opening_ = opening;
    sizes_ = static_cast<int32_t>(sizes);
    at_ = 0;
  }
  // Straight to the end.
  void jump() { at_ = sizes_; }
  // `ready`: a bit for every size.
  __attribute__((always_inline)) inline int32_t next(uint32_t ready) {
    if (at_ < sizes_) {
      if (ready >> size(at_ + 1) & 1U) ++at_;
    } else if (at_ == sizes_) {
      ++at_;
    }
    return at_ > sizes_ ? (opening_ ? kWhole : kWithout) : at_ > 0 ? size(at_) : opening_ ? kWithout : kWhole;
  }
  bool done() const { return at_ > sizes_; }

 private:
  __attribute__((always_inline)) inline int32_t size(int32_t at) const { return opening_ ? at - 1 : sizes_ - at; }

  volatile int32_t at_ = 0;
  int32_t sizes_ = 0;
  bool opening_ = true;
};

}  // namespace card_grow
