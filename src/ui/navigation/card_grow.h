#pragma once

#include <math.h>
#include <stdint.h>

// How a card opens and closes (user 2026-12-23: a popup grows out of its
// middle, the head's cards out of their corner, "wirklich nur ganz, ganz
// kurz"): the whole card already lies in its place and is uncovered, one or
// two pictures with a part of it. Nothing in it moves, so the head's time and
// Home's line stay as they are, and nothing has to be made before the first
// picture. Tried before: its middle left out (b20, the text came apart), and
// the card scaled (b21, 32 ms for each picture of a popup on the P4). Pure,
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

// The parts between nothing and the whole card, in sixteenths of its width and
// height. One panel picture each, opening from the first to the last, closing
// backwards.
constexpr uint32_t kMostSizes = 2;
struct Sizes {
  uint32_t count = 0;
  uint8_t of16[kMostSizes] = {0, 0};
};
constexpr Sizes kTwoSizes = {2, {10, 14}};
constexpr Sizes kOneSize = {1, {12, 0}};
// The S3 shows only 42 pictures a second.
constexpr const Sizes& sizes_for(uint32_t period_us) { return period_us > 20000U ? kOneSize : kTwoSizes; }

// The part of the card that is uncovered at that size. Its edges stand on
// whole steps from the card's own.
constexpr Rect window(const Rect& card, From from, int32_t of16, int32_t step_x, int32_t step_y) {
  Rect out = card;
  if (of16 >= 16) return out;
  // Out of the middle both sides alike.
  const int32_t sides = from == From::Middle ? 2 : 1;
  const int32_t gone_x = card.w * (16 - of16) / 16 / sides / step_x * step_x;
  const int32_t gone_y = card.h * (16 - of16) / 16 / sides / step_y * step_y;
  out.w = card.w - gone_x * sides;
  out.h = card.h - gone_y * sides;
  if (from != From::TopLeft) out.x = card.x + gone_x;
  if (from == From::Middle) out.y = card.y + gone_y;
  return out;
}

// How far the window's round corners cut into its rows, in whole steps, from
// its first row on. Never more than the circle does: where the window's corner
// is the card's own, the card's picture has it already.
struct Rounding {
  static constexpr int32_t kMost = 40;
  int32_t radius = 0;
  uint8_t inset[kMost] = {};
};
inline Rounding rounding_of(int32_t radius, const Rect& window, int32_t step) {
  Rounding out;
  out.radius = clamp(radius, 0, Rounding::kMost);
  if (out.radius * 2 > window.w) out.radius = window.w / 2;
  if (out.radius * 2 > window.h) out.radius = window.h / 2;
  for (int32_t line = 0; line < out.radius; ++line) {
    const float down = static_cast<float>(out.radius - line) - 0.5f;
    const float cut = static_cast<float>(out.radius) - sqrtf(static_cast<float>(out.radius * out.radius) - down * down);
    out.inset[line] = static_cast<uint8_t>(static_cast<int32_t>(cut) / step * step);
  }
  return out;
}

// Which picture comes next.
class Run {
 public:
  static constexpr int32_t kWithout = -1;  // the screen without the card
  static constexpr int32_t kWhole = 100;   // the one with it

  void begin(bool opening, uint32_t sizes) {
    opening_ = opening;
    sizes_ = static_cast<int32_t>(sizes);
    at_ = 0;
  }
  __attribute__((always_inline)) inline int32_t next() {
    if (at_ <= sizes_) ++at_;
    return at_ > sizes_ ? (opening_ ? kWhole : kWithout) : opening_ ? at_ - 1 : sizes_ - at_;
  }
  bool done() const { return at_ > sizes_; }

 private:
  volatile int32_t at_ = 0;
  int32_t sizes_ = 0;
  bool opening_ = true;
};

}  // namespace card_grow
