#pragma once

#include <stdint.h>

// How a card opens and closes (user 2026-12-23: a popup grows out of its
// middle, the head's cards out of their corner, "wirklich nur ganz, ganz
// kurz"). The panel puts every picture together from the screen with the card
// and the screen without it, nothing is scaled: the card's edges with their
// round corners are the real ones, and what does not fit yet is left out
// inside. Pure, for both panels' DMA lists and the host tests.
namespace card_grow {

enum class From : uint8_t { Middle, TopLeft, TopRight };

struct Rect {
  int32_t x = 0;
  int32_t y = 0;
  int32_t w = 0;
  int32_t h = 0;
};

// The card on the screen now: `first` pixels from its left or top edge on,
// followed by `last` pixels up to its right or bottom edge.
struct Span {
  int32_t at = 0;
  int32_t first = 0;
  int32_t last = 0;
  constexpr int32_t size() const { return first + last; }
};
struct Shape {
  Span x;
  Span y;
};

// A whole card is kOpen, one that just appears 0.
constexpr int32_t kOpen = 1024;
// So much of the moving edge stays in one piece: the round corner.
constexpr int32_t kEdge = 40;

__attribute__((always_inline)) constexpr int32_t clamp(int32_t value, int32_t low, int32_t high) { return value < low ? low : value > high ? high : value; }

// `start`: the size it appears with, in 1/1024. `step`: every cut stands on
// so many pixels. `side`: -1 it stays at the left or top, 1 at the right or
// bottom, 0 it grows out of the middle. `edge` 0: the moving edge is cut off.
__attribute__((always_inline)) constexpr Span span(int32_t at, int32_t size, int32_t open, int32_t start, int32_t step, int32_t side, int32_t edge) {
  const int32_t part = start + (kOpen - start) * clamp(open, 0, kOpen) / kOpen;
  Span out;
  if (part >= kOpen) {
    out.at = at;
    out.first = size;
    return out;
  }
  const int32_t grid = side == 0 ? 2 * step : step;
  const int32_t now = size * part / kOpen / grid * grid;
  if (side == 0) {
    out.first = now / 2;
    out.last = now - out.first;
    out.at = at + (size - now) / 2 / step * step;
    return out;
  }
  const int32_t moving = edge / step * step < now ? edge / step * step : now;
  out.first = side < 0 ? now - moving : moving;
  out.last = now - out.first;
  out.at = side < 0 ? at : at + size - now;
  return out;
}

// `one_way`: a panel that puts whole rows together (the S3) grows the popup
// up and down only and cuts the head's cards off at the side.
__attribute__((always_inline)) constexpr Shape shape(const Rect& card, From from, int32_t open, int32_t step_x, int32_t step_y, bool one_way) {
  Shape out;
  if (from == From::Middle) {
    constexpr int32_t kStart = kOpen * 8 / 10;
    out.x = span(card.x, card.w, one_way ? kOpen : open, kStart, step_x, 0, 0);
    out.y = span(card.y, card.h, open, kStart, step_y, 0, 0);
    return out;
  }
  const int32_t side = from == From::TopLeft ? -1 : 1;
  out.x = span(card.x, card.w, open, one_way ? kOpen * 7 / 10 : kOpen * 55 / 100, step_x, side, one_way ? 0 : kEdge);
  out.y = span(card.y, card.h, open, kOpen * 45 / 100, step_y, -1, kEdge);
  return out;
}

// Slows down towards the end, like the pages.
constexpr int32_t kOpenUs = 90000;
constexpr int32_t kCloseUs = 70000;

}  // namespace card_grow
