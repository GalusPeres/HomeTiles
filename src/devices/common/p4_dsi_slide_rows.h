#pragma once

#include <stdint.h>

#include "src/ui/navigation/card_grow.h"
#include "src/ui/navigation/page_way.h"

// One picture of a page slide in which the head stays where it is (user
// 2026-12-23: the bar must not go along, and Home comes from below). The panel
// stands upright inside under a landscape UI, so each of its rows is one
// column of the screen: the head's few pixels at one end, the page's at the
// other. Every row is put together from the pieces it needs, each read from
// the framebuffer that holds it; nothing is copied. A card that opens or
// closes (card_grow.h) is put together the same way.
namespace p4_dsi_slide {

struct Panel {
  int32_t width = 0;       // pixels in a row: the screen's height
  int32_t rows = 0;        // the screen's width
  int32_t head = 0;        // the head's height, 0: no head, everything moves
  bool flipped = false;    // the screen turned by 180 degrees
  int32_t step = 4;        // pieces start and end on so many pixels
};

// A piece of every row of its band; row j's starts at base + j rows.
struct RowPiece {
  uintptr_t base = 0;
  uint32_t bytes = 0;
};
// Rows that are put together alike, up to `end`.
struct Band {
  int32_t end = 0;
  uint32_t count = 0;
  RowPiece pieces[4];
};
struct RowFrame {
  Band bands[4];
  uint32_t count = 0;
};

constexpr int32_t kPixelBytes = 2;
// The DMA reads 64 bit at a time: pieces start and end on four pixels. Read
// 16 bit at a time they could start anywhere, but the panel ran dry (V2 b19).
constexpr int32_t kStep = 4;

// The page that moves up or down, for a move of any number of pixels: at[k]
// holds it k pixels further on, so what starts between two words starts on one
// there. 0: not copied yet, the page then moves in the steps there are.
struct Moving {
  uintptr_t at[kStep] = {0, 0, 0, 0};
};

// How far a page goes until it is there.
__attribute__((always_inline)) constexpr int32_t way_length(const Panel& panel, PageWay way) {
  return way_is_upright(way) ? panel.width - panel.head : panel.rows;
}

// All of this is inlined, also into the interrupt at a picture's end.
__attribute__((always_inline)) inline void add_piece(Band& band, uintptr_t base, int32_t pixels) {
  if (pixels <= 0) return;
  RowPiece& piece = band.pieces[band.count++];
  piece.base = base;
  piece.bytes = static_cast<uint32_t>(pixels) * kPixelBytes;
}
__attribute__((always_inline)) inline Band& add_band(RowFrame& frame, int32_t end) {
  Band& band = frame.bands[frame.count++];
  band.end = end;
  band.count = 0;
  return band;
}
__attribute__((always_inline)) constexpr int32_t floor_to(int32_t value, int32_t step) { return (value >= 0 ? value : value - step + 1) / step * step; }

// `moved` of way_length() pixels: the new page `to` has come in so far over
// the old one `from`; `head` holds the head that is shown. From the side the
// pages lie beside each other. From below or above the new one lies still and
// the old one is pushed off it.
__attribute__((always_inline)) inline RowFrame compose_rows(const Panel& panel, PageWay way, int32_t moved, const void* from, const void* to,
                             const void* head, const Moving& moving) {
  const int32_t length = way_length(panel, way);
  int32_t d = moved < 0 ? 0 : moved > length ? length : moved;
  const intptr_t row = static_cast<intptr_t>(panel.width) * kPixelBytes;
  const uintptr_t old_page = reinterpret_cast<uintptr_t>(from);
  const uintptr_t new_page = reinterpret_cast<uintptr_t>(to);
  // The page's pixels in a row, behind the head's when the screen is flipped.
  const int32_t body = panel.width - panel.head;
  const int32_t page = panel.flipped ? panel.head : 0;
  const uintptr_t head_at = reinterpret_cast<uintptr_t>(head) + static_cast<uintptr_t>(panel.flipped ? 0 : body) * kPixelBytes;

  RowFrame frame;
  if (!way_is_upright(way)) {
    const uintptr_t x = static_cast<uintptr_t>(page) * kPixelBytes;
    // Flipped, the panel's first row is the screen's right edge.
    const bool after = (way == PageWay::FromRight) != panel.flipped;
    const int32_t split = after ? panel.rows - d : d;
    for (int part = 0; part < 2; ++part) {
      if (part == 0 ? split <= 0 : split >= panel.rows) continue;
      const bool old_part = after == (part == 0);
      // Unsigned: a base before the framebuffer comes back with its rows.
      const uintptr_t shift = static_cast<uintptr_t>(after ? (part == 0 ? d : d - panel.rows) : (part == 0 ? panel.rows - d : -d)) *
                              static_cast<uintptr_t>(row);
      Band& band = add_band(frame, part == 0 ? split : panel.rows);
      if (panel.head > 0 && panel.flipped) add_piece(band, head_at, panel.head);
      add_piece(band, (old_part ? old_page : new_page) + x + shift, body);
      if (panel.head > 0 && !panel.flipped) add_piece(band, head_at, panel.head);
    }
    return frame;
  }

  // Upright: pixel p of a row shows the old page's p + shift. Its first and
  // last pixel are rounded outwards; what that takes in are up to three empty
  // rows beyond the page's edge.
  int32_t a = 0, b = 0, shift = 0;
  uintptr_t old_at = 0;
  if (panel.step > kStep) d = d / panel.step * panel.step;
  for (;; --d) {
    const bool up = (way == PageWay::FromBelow) == panel.flipped;  // towards the row's start
    shift = up ? d : -d;
    a = floor_to(page + (up ? 0 : d), panel.step);
    b = -floor_to(-(page + body - (up ? d : 0)), panel.step);
    const int32_t source = a + shift;
    const int32_t k = source - floor_to(source, kStep);
    const uintptr_t base = k == 0 ? old_page : moving.at[k];
    if (!base) continue;  // at the latest four pixels before
    old_at = base + static_cast<uintptr_t>(source - k) * kPixelBytes;
    break;
  }
  const auto fresh = [&](int32_t pixel) __attribute__((always_inline)) {
    return new_page + static_cast<uintptr_t>(pixel) * kPixelBytes;
  };
  Band& band = add_band(frame, panel.rows);
  if (panel.head > 0 && panel.flipped) add_piece(band, head_at, panel.head);
  add_piece(band, fresh(page), a - page);
  if (d < length) add_piece(band, old_at, b - a);
  else add_piece(band, fresh(a), b - a);
  add_piece(band, fresh(b), page + body - b);
  if (panel.head > 0 && !panel.flipped) add_piece(band, head_at, panel.head);
  return frame;
}

// A card on the screen as card_grow.h has it: `with` holds the screen with the
// whole card, `without` the one under it. The card's rows stand on whole steps
// (Panel::step).
__attribute__((always_inline)) inline RowFrame compose_card(const Panel& panel, const card_grow::Rect& card, const card_grow::Shape& shape,
                             const void* with, const void* without) {
  const intptr_t row = static_cast<intptr_t>(panel.width) * kPixelBytes;
  const uintptr_t shown = reinterpret_cast<uintptr_t>(with);
  const uintptr_t under = reinterpret_cast<uintptr_t>(without);
  RowFrame frame;
  // The screen's columns from left to right, flipped from right to left.
  const int32_t x[5] = {0, shape.x.at, shape.x.at + shape.x.first, shape.x.at + shape.x.size(), panel.rows};
  const int32_t y[5] = {0, shape.y.at, shape.y.at + shape.y.first, shape.y.at + shape.y.size(), panel.width};
  // What a part of the card is moved by, from where the whole one has it.
  const int32_t move_x[2] = {shape.x.at - card.x, shape.x.at + shape.x.size() - card.x - card.w};
  const int32_t move_y[2] = {shape.y.at - card.y, shape.y.at + shape.y.size() - card.y - card.h};
  for (int i = 0; i < 4; ++i) {
    const int part = panel.flipped ? 3 - i : i;
    if (x[part + 1] <= x[part]) continue;
    Band& band = add_band(frame, panel.flipped ? panel.rows - x[part] : x[part + 1]);
    if (part == 0 || part == 3) {
      add_piece(band, under, panel.width);
      continue;
    }
    // The panel's row that holds this column of the whole card.
    const intptr_t from_row = panel.flipped ? move_x[part - 1] : -move_x[part - 1];
    for (int j = 0; j < 4; ++j) {
      // Along a row the screen goes from its bottom to its top, flipped from
      // top to bottom.
      const int piece = panel.flipped ? j : 3 - j;
      const int32_t size = y[piece + 1] - y[piece];
      const int32_t first = panel.flipped ? y[piece] : panel.width - y[piece + 1];
      if (piece == 0 || piece == 3) {
        add_piece(band, under + static_cast<uintptr_t>(first) * kPixelBytes, size);
      } else {
        const int32_t move = panel.flipped ? -move_y[piece - 1] : move_y[piece - 1];
        add_piece(band, shown + static_cast<uintptr_t>(from_row * row) + static_cast<uintptr_t>(first + move) * kPixelBytes, size);
      }
    }
  }
  return frame;
}

// The pieces of a picture on their way into a ring of `kPlaces` that the DMA
// goes round. It takes a piece's mark away when it has sent it, tells at the
// end of each half and stops after the picture's last piece.
template <uint32_t kPlaces>
struct RingFeed {
  static constexpr uint32_t kHalf = kPlaces / 2;
  RowFrame frame;
  int32_t rows = 0;
  uint32_t row_bytes = 0;
  int32_t row = 0;       // the next piece
  uint32_t band = 0;
  uint32_t column = 0;
  uint32_t offset = 0;
  uint32_t half = 0;     // the half that is filled next

  // put(place, address, bytes, tell, last): the mark goes in last.
  template <typename Put>
  __attribute__((always_inline)) inline void fill(uint32_t place, uint32_t end, Put put) {
    while (place < end && row < rows) {
      const Band& now = frame.bands[band];
      const RowPiece& piece = now.pieces[column];
      const uintptr_t from = piece.base + offset;
      if (++column == now.count) {
        column = 0;
        ++row;
        offset += row_bytes;
        if (row >= now.end) ++band;
      }
      put(place, from, piece.bytes, (place + 1) % kHalf == 0, row == rows);
      ++place;
    }
  }

  // The DMA rests; the picture starts at the ring's first place.
  template <typename Put>
  __attribute__((always_inline)) inline void start(Put put) {
    row = 0;
    band = 0;
    column = 0;
    offset = 0;
    half = 0;
    fill(0, kPlaces, put);
  }

  // A half whose last piece has no mark any more is free. That holds also
  // when two of the DMA's messages became one.
  template <typename Marked, typename Put>
  __attribute__((always_inline)) inline void refill(Marked marked, Put put) {
    for (int i = 0; i < 2 && row < rows; ++i) {
      const uint32_t first = half * kHalf;
      if (marked(first + kHalf - 1)) return;
      fill(first, first + kHalf, put);
      half ^= 1U;
    }
  }
};

}  // namespace p4_dsi_slide
