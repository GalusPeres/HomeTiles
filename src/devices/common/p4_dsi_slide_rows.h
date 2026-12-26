#pragma once

#include <stdint.h>

#include "src/ui/navigation/card_grow.h"
#include "src/ui/navigation/page_way.h"

// One picture of a page slide in which the head stays where it is (user
// 2026-12-23: the bar must not go along, and Home comes from below). A panel
// that stands upright inside under a landscape UI has one column of the screen
// in each of its rows: the head's few pixels at one end, the page's at the
// other. A panel that lies as the screen does has the screen's own rows, the
// head's first. Every row is put together from the pieces it needs, each read from
// the framebuffer that holds it; nothing is copied. A card that opens or
// closes (card_grow.h) is put together the same way: a part of the screen that
// has it, the rest from the one without it.
namespace p4_dsi_slide {

struct Panel {
  int32_t width = 0;       // pixels in a row: the screen's height, or its width
  int32_t rows = 0;        // the screen's width, or its height
  bool lies = false;       // the panel's rows are the screen's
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
// A card's round corners need many.
struct RowFrame {
  static constexpr uint32_t kMostBands = 24;
  Band bands[kMostBands];
  uint32_t count = 0;
};

constexpr int32_t kPixelBytes = 2;
// The DMA reads 64 bit at a time: pieces start and end on four pixels. Read
// 16 bit at a time they could start anywhere, but the panel ran dry (V2 b19).
constexpr int32_t kStep = 4;

// A page that moves along the panel's rows, for a move of any number of pixels:
// at[k] holds it k pixels further on, so what starts between two words starts
// on one there. 0: not copied yet, the page then moves in the steps there are.
struct Moving {
  uintptr_t at[kStep] = {0, 0, 0, 0};
};

// How far a page goes until it is there.
__attribute__((always_inline)) constexpr int32_t way_length(const Panel& panel, PageWay way) {
  if (panel.lies) return way_is_upright(way) ? panel.rows - panel.head : panel.width;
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

// A page that is pushed along the rows, over the new one that lies still: from
// pixel `page` on, `body` pixels of a row. Pixel p shows the old page's
// p + shift. Its first and last pixel are rounded outwards; what that takes in
// are up to three empty pixels beyond the page's edge.
__attribute__((always_inline)) inline void add_pushed(Band& band, const Panel& panel, int32_t page, int32_t body, bool to_start, int32_t d,
                             int32_t length, uintptr_t old_page, uintptr_t new_page, const Moving& moving) {
  // What a piece may start on: a word, or where the CPU copies less.
  const int32_t word = panel.step < kStep ? panel.step : kStep;
  int32_t a = 0, b = 0;
  uintptr_t old_at = 0;
  if (panel.step > kStep) d = d / panel.step * panel.step;
  for (;; --d) {
    a = floor_to(page + (to_start ? 0 : d), panel.step);
    b = -floor_to(-(page + body - (to_start ? d : 0)), panel.step);
    const int32_t source = a + (to_start ? d : -d);
    const int32_t k = source - floor_to(source, word);
    const uintptr_t base = k == 0 ? old_page : moving.at[k];
    if (!base) continue;  // at the latest four pixels before
    old_at = base + static_cast<uintptr_t>(source - k) * kPixelBytes;
    break;
  }
  const auto fresh = [&](int32_t pixel) __attribute__((always_inline)) {
    return new_page + static_cast<uintptr_t>(pixel) * kPixelBytes;
  };
  add_piece(band, fresh(page), a - page);
  if (d < length) add_piece(band, old_at, b - a);
  else add_piece(band, fresh(a), b - a);
  add_piece(band, fresh(b), page + body - b);
}

// The same on a panel whose rows are the screen's. Up and down a page moves by
// whole rows. To the side both pages do along the rows, in the pieces' step;
// where that is a word, by single pixels once the copies of both are there.
__attribute__((always_inline)) inline void compose_lying(RowFrame& frame, const Panel& panel, PageWay way, int32_t moved, const void* from,
                             const void* to, const void* head, const Moving& moving, const Moving& coming) {
  const int32_t length = way_length(panel, way);
  int32_t d = moved < 0 ? 0 : moved > length ? length : moved;
  const uintptr_t row = static_cast<uintptr_t>(panel.width) * kPixelBytes;
  const uintptr_t old_page = reinterpret_cast<uintptr_t>(from);
  const uintptr_t new_page = reinterpret_cast<uintptr_t>(to);
  // The page's rows; the head's lie in front of them, behind them when the
  // screen is flipped.
  const int32_t first = panel.flipped ? 0 : panel.head;
  const int32_t end = panel.flipped ? panel.rows - panel.head : panel.rows;
  frame.count = 0;
  if (panel.head > 0 && !panel.flipped) add_piece(add_band(frame, first), reinterpret_cast<uintptr_t>(head), panel.width);
  if (way_is_upright(way)) {
    // The new page lies still, the old one is pushed off it, towards the
    // panel's first row or away from it.
    const bool up = (way == PageWay::FromBelow) != panel.flipped;
    const int32_t split = up ? end - d : first + d;
    const uintptr_t old_at = up ? old_page + static_cast<uintptr_t>(d) * row : old_page - static_cast<uintptr_t>(d) * row;
    if (split > first) add_piece(add_band(frame, split), up ? old_at : new_page, panel.width);
    if (split < end) add_piece(add_band(frame, end), up ? new_page : old_at, panel.width);
  } else if (way_uncovers(way)) {
    add_pushed(add_band(frame, end), panel, 0, panel.width, way_goes_left(way) != panel.flipped, d, length, old_page, new_page, moving);
  } else {
    // The new page after the old one in a row, or before it.
    const bool after = way_goes_left(way) != panel.flipped;
    int32_t k = 0;
    if (d < length && panel.step != kStep) d = d / panel.step * panel.step;
    for (; d < length && panel.step == kStep; --d) {
      // Both pages start so far between two words; at the latest three pixels
      // before neither does.
      k = (after ? d : -d) & (kStep - 1);
      if (!k || (moving.at[k] && coming.at[k])) break;
    }
    const int32_t split = after ? panel.width - d : d;
    // The second page begins on a word: what that takes in are up to three
    // pixels in front of its first one, the empty rim at the end of the row
    // above.
    const int32_t seam = k ? split & ~(kStep - 1) : split;
    const uintptr_t shift = static_cast<uintptr_t>((after ? d : panel.width - d) - k) * kPixelBytes;
    const uintptr_t old_at = k ? moving.at[k] : old_page;
    const uintptr_t new_at = k ? coming.at[k] : new_page;
    Band& band = add_band(frame, end);
    add_piece(band, (after ? old_at : new_at) + shift, seam);
    add_piece(band, (after ? new_at : old_at) - static_cast<uintptr_t>(k ? kStep : 0) * kPixelBytes, panel.width - seam);
  }
  if (panel.head > 0 && panel.flipped) add_piece(add_band(frame, panel.rows), reinterpret_cast<uintptr_t>(head), panel.width);
}

// The same pieces, each in its own place of a picture that two framebuffers
// hold alike: the DMA has the work of a slide and the screen stands still.
// That is how a panel is tried out (p4_slide_tests.h).
__attribute__((always_inline)) inline void stand_still(RowFrame& frame, const void* one, const void* other) {
  for (uint32_t b = 0; b < frame.count; ++b) {
    Band& band = frame.bands[b];
    uint32_t at = 0;
    for (uint32_t i = 0; i < band.count; ++i) {
      band.pieces[i].base = reinterpret_cast<uintptr_t>(i & 1 ? other : one) + at;
      at += band.pieces[i].bytes;
    }
  }
}

// `moved` of way_length() pixels: the new page `to` has come in so far over
// the old one `from`; `head` holds the head that is shown. From the side the
// pages lie beside each other. From below or above, and where the old one goes
// off to the side, the new one lies still and the old one is pushed off it.
// `moving` and `coming`: the copies of the old and of the new page.
// `frame` lies where it is used: the interrupt's stack is too small for one.
__attribute__((always_inline)) inline void compose_rows(RowFrame& frame, const Panel& panel, PageWay way, int32_t moved, const void* from,
                             const void* to, const void* head, const Moving& moving,
                             const Moving& coming = Moving()) {
  if (panel.lies) {
    compose_lying(frame, panel, way, moved, from, to, head, moving, coming);
    return;
  }
  const int32_t length = way_length(panel, way);
  int32_t d = moved < 0 ? 0 : moved > length ? length : moved;
  const intptr_t row = static_cast<intptr_t>(panel.width) * kPixelBytes;
  const uintptr_t old_page = reinterpret_cast<uintptr_t>(from);
  const uintptr_t new_page = reinterpret_cast<uintptr_t>(to);
  // The page's pixels in a row, behind the head's when the screen is flipped.
  const int32_t body = panel.width - panel.head;
  const int32_t page = panel.flipped ? panel.head : 0;
  const uintptr_t head_at = reinterpret_cast<uintptr_t>(head) + static_cast<uintptr_t>(panel.flipped ? 0 : body) * kPixelBytes;

  frame.count = 0;
  if (!way_is_upright(way)) {
    const uintptr_t x = static_cast<uintptr_t>(page) * kPixelBytes;
    // Flipped, the panel's first row is the screen's right edge.
    const bool after = way_goes_left(way) != panel.flipped;
    const int32_t split = after ? panel.rows - d : d;
    for (int part = 0; part < 2; ++part) {
      if (part == 0 ? split <= 0 : split >= panel.rows) continue;
      const bool old_part = after == (part == 0);
      // Unsigned: a base before the framebuffer comes back with its rows.
      const int32_t rows = way_uncovers(way) && !old_part ? 0 : after ? (part == 0 ? d : d - panel.rows) : (part == 0 ? panel.rows - d : -d);
      const uintptr_t shift = static_cast<uintptr_t>(rows) * static_cast<uintptr_t>(row);
      Band& band = add_band(frame, part == 0 ? split : panel.rows);
      if (panel.head > 0 && panel.flipped) add_piece(band, head_at, panel.head);
      add_piece(band, (old_part ? old_page : new_page) + x + shift, body);
      if (panel.head > 0 && !panel.flipped) add_piece(band, head_at, panel.head);
    }
    return;
  }

  Band& band = add_band(frame, panel.rows);
  if (panel.head > 0 && panel.flipped) add_piece(band, head_at, panel.head);
  add_pushed(band, panel, page, body, (way == PageWay::FromBelow) == panel.flipped, d, length, old_page, new_page, moving);
  if (panel.head > 0 && !panel.flipped) add_piece(band, head_at, panel.head);
}

// A whole screen from one framebuffer.
__attribute__((always_inline)) inline void compose_whole(RowFrame& frame, const Panel& panel, const void* page) {
  frame.count = 0;
  add_piece(add_band(frame, panel.rows), reinterpret_cast<uintptr_t>(page), panel.width);
}

// A part of the screen as the panel has it: x and w along its rows, y and h
// down them.
constexpr card_grow::Rect panel_rect(const Panel& panel, const card_grow::Rect& screen) {
  if (panel.lies) {
    return {panel.flipped ? panel.width - screen.x - screen.w : screen.x, panel.flipped ? panel.rows - screen.y - screen.h : screen.y,
            screen.w, screen.h};
  }
  return {panel.flipped ? screen.y : panel.width - screen.y - screen.h, panel.flipped ? panel.rows - screen.x - screen.w : screen.x,
          screen.h, screen.w};
}

// The part of the screen with a card that is uncovered, over the one without
// it: at that place on the panel, whole steps along a row, with round corners.
__attribute__((always_inline)) inline void compose_window(RowFrame& frame, const Panel& panel, const card_grow::Rect& at,
                             const card_grow::Rounding& rounding, const void* with, const void* without) {
  const uintptr_t over = reinterpret_cast<uintptr_t>(with);
  const uintptr_t under = reinterpret_cast<uintptr_t>(without);
  frame.count = 0;
  const auto rows = [&](int32_t end, int32_t inset) __attribute__((always_inline)) {
    const int32_t a = at.x + inset, b = at.x + at.w - inset;
    Band& band = add_band(frame, end);
    add_piece(band, under, a);
    add_piece(band, over + static_cast<uintptr_t>(a) * kPixelBytes, b - a);
    add_piece(band, under + static_cast<uintptr_t>(b) * kPixelBytes, panel.width - b);
  };
  if (at.y > 0) add_piece(add_band(frame, at.y), under, panel.width);
  // Rows that are cut alike go together.
  const int32_t radius = rounding.radius;
  for (int32_t line = 0; line < radius;) {
    const int32_t inset = rounding.inset[line];
    while (line < radius && rounding.inset[line] == inset) ++line;
    if (line < radius || inset) rows(at.y + line, inset);
  }
  if (at.h > 2 * radius || !radius || !rounding.inset[radius - 1]) rows(at.y + at.h - radius, 0);
  for (int32_t line = radius; line > 0;) {
    const int32_t inset = rounding.inset[line - 1];
    while (line > 0 && rounding.inset[line - 1] == inset) --line;
    rows(at.y + at.h - line, inset);
  }
  if (at.y + at.h < panel.rows) add_piece(add_band(frame, panel.rows), under, panel.width);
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
  // Where the panel's bridge counts the pieces, a picture has a whole number of
  // so many: a few of them then go as two.
  uint32_t group = 1;
  uint32_t split = 0;    // halves still to come of such pieces, odd: the second is next
  uint32_t ahead = 0;    // bytes of the first

  // put(place, address, bytes, tell, last): the mark goes in last.
  template <typename Put>
  __attribute__((always_inline)) inline void fill(uint32_t place, uint32_t end, Put put) {
    while (place < end && row < rows) {
      const Band& now = frame.bands[band];
      const RowPiece& piece = now.pieces[column];
      uintptr_t from = piece.base + offset;
      uint32_t bytes = piece.bytes;
      if (split) {
        constexpr uint32_t kWord = kStep * kPixelBytes;
        if (split & 1U) {
          from += ahead;
          bytes -= ahead;
          --split;
        } else if (bytes >= 2 * kWord) {
          ahead = bytes / 2 / kWord * kWord;
          put(place, from, ahead, (place + 1) % kHalf == 0, false);
          --split;
          ++place;
          continue;
        }
      }
      if (++column == now.count) {
        column = 0;
        ++row;
        offset += row_bytes;
        if (row >= now.end) ++band;
      }
      put(place, from, bytes, (place + 1) % kHalf == 0, row == rows);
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
    split = 0;
    if (group > 1) {
      uint32_t pieces = 0;
      for (int32_t first = 0, at = 0; first < rows && at < static_cast<int32_t>(frame.count); ++at) {
        const int32_t end = frame.bands[at].end < rows ? frame.bands[at].end : rows;
        pieces += static_cast<uint32_t>(end - first) * frame.bands[at].count;
        first = end;
      }
      split = 2 * ((group - pieces % group) % group);
    }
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
