#pragma once

#include <math.h>
#include <stdint.h>

#include <initializer_list>

#include "src/ui/navigation/card_grow.h"
#include "src/ui/navigation/page_way.h"

// One picture of a page slide in which the head stays where it is (user
// 2026-12-23: the bar must not go along, and Home comes from below). The panel
// stands upright inside under a landscape UI, so each of its rows is one
// column of the screen: the head's few pixels at one end, the page's at the
// other. Every row is put together from the pieces it needs, each read from
// the framebuffer that holds it; nothing is copied. A card that opens or
// closes (card_grow.h) is put together the same way: the screen under it, and
// the card from a picture that holds it smaller.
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

// A whole screen from one framebuffer.
__attribute__((always_inline)) inline RowFrame compose_whole(const Panel& panel, const void* page) {
  RowFrame frame;
  add_piece(add_band(frame, panel.rows), reinterpret_cast<uintptr_t>(page), panel.width);
  return frame;
}

// A part of the screen as the panel has it: x and w along its rows, y and h
// down them.
constexpr card_grow::Rect panel_rect(const Panel& panel, const card_grow::Rect& screen) {
  return {panel.flipped ? screen.y : panel.width - screen.y - screen.h, panel.flipped ? panel.rows - screen.x - screen.w : screen.x,
          screen.h, screen.w};
}

// A card of another size over the screen without it, at that place on the
// panel, whole steps along a row. Its picture is laid out like a framebuffer
// in which only that place holds something.
__attribute__((always_inline)) inline RowFrame compose_card(const Panel& panel, const card_grow::Rect& place, uintptr_t picture, const void* without) {
  const uintptr_t under = reinterpret_cast<uintptr_t>(without);
  RowFrame frame;
  if (place.y > 0) add_piece(add_band(frame, place.y), under, panel.width);
  Band& band = add_band(frame, place.y + place.h);
  add_piece(band, under, place.x);
  add_piece(band, picture + static_cast<uintptr_t>(place.x) * kPixelBytes, place.w);
  add_piece(band, under + static_cast<uintptr_t>(place.x + place.w) * kPixelBytes, panel.width - place.x - place.w);
  if (place.y + place.h < panel.rows) add_piece(add_band(frame, panel.rows), under, panel.width);
  return frame;
}

// The part of the whole card that becomes `size` pixels at that many
// sixteenths: the picture engine rounds down what it writes.
constexpr int32_t source_size(int32_t size, int32_t of16) { return (size * 16 + of16 - 1) / of16; }

__attribute__((always_inline)) inline uint16_t mixed(uint16_t under, uint16_t over, uint32_t part32) {
  const uint32_t a = (under | static_cast<uint32_t>(under) << 16) & 0x07E0F81FU;
  const uint32_t b = (over | static_cast<uint32_t>(over) << 16) & 0x07E0F81FU;
  const uint32_t mix = (a + ((b - a) * part32 >> 5)) & 0x07E0F81FU;
  return static_cast<uint16_t>(mix | mix >> 16);
}

// Outside its round corners a smaller card would show the screen around the
// large one. Both pictures are laid out like a framebuffer of `width` pixels.
inline void round_corners(uint16_t* card, const uint16_t* under, int32_t width, const card_grow::Rect& at, int32_t radius) {
  if (radius * 2 > at.w) radius = at.w / 2;
  if (radius * 2 > at.h) radius = at.h / 2;
  for (int32_t line = 0; line < radius; ++line) {
    const float down = static_cast<float>(radius - line) - 0.5f;
    const float cut = static_cast<float>(radius) - sqrtf(static_cast<float>(radius * radius) - down * down);
    const int32_t whole = static_cast<int32_t>(cut);
    const uint32_t part32 = 32U - static_cast<uint32_t>((cut - static_cast<float>(whole)) * 32.0f);
    for (const int32_t row : {at.y + line, at.y + at.h - 1 - line}) {
      uint16_t* const to = card + static_cast<intptr_t>(row) * width + at.x;
      const uint16_t* const from = under + static_cast<intptr_t>(row) * width + at.x;
      for (int32_t i = 0; i < whole; ++i) {
        to[i] = from[i];
        to[at.w - 1 - i] = from[at.w - 1 - i];
      }
      to[whole] = mixed(from[whole], to[whole], part32);
      to[at.w - 1 - whole] = mixed(from[at.w - 1 - whole], to[at.w - 1 - whole], part32);
    }
  }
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
