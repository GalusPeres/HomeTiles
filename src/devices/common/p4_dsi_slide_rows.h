#pragma once

#include <stdint.h>

#include "src/ui/navigation/page_way.h"

// One picture of a page slide in which the head stays where it is (user
// 2026-12-23: the bar must not go along, and Home comes from below). The panel
// stands upright inside under a landscape UI, so each of its rows is one
// column of the screen: the head's few pixels at one end, the page's at the
// other. Every row is put together from the pieces it needs, each read from
// the framebuffer that holds it; nothing is copied.
namespace p4_dsi_slide {

struct Panel {
  int32_t width = 0;       // pixels in a row: the screen's height
  int32_t rows = 0;        // the screen's width
  int32_t head = 0;        // the head's height, 0: no head, everything moves
  bool flipped = false;    // the screen turned by 180 degrees
  int32_t step = 4;        // pieces end on so many pixels (upright ways move by it)
  bool fine = false;       // pieces may start on any pixel: upright ways move by one
};

// The same piece of every row. Rows from `split` on read from `base[1]`; row j
// starts at base + j rows.
struct Column {
  uintptr_t base[2] = {0, 0};
  uint32_t bytes = 0;
};

struct RowFrame {
  Column columns[3];
  uint32_t count = 0;
  int32_t split = 0;
};

constexpr int32_t kPixelBytes = 2;
// The DMA reads 64 bit at a time: pieces start and end on four pixels. The
// panel takes 64 bit at a time, so their length stays that; reading 16 bit at
// a time a piece may start anywhere (user 2026-12-23: up and down went in
// steps).
constexpr int32_t kStep = 4;

// How far a page goes until it is there.
constexpr int32_t way_length(const Panel& panel, PageWay way) {
  return way_is_upright(way) ? panel.width - panel.head : panel.rows;
}

// `moved` of way_length() pixels: the new page `to` has come in so far over
// the old one `from`; `head` holds the head that is shown.
// Inlined, also into the interrupt at a picture's end.
__attribute__((always_inline)) inline RowFrame compose_rows(const Panel& panel, PageWay way, int32_t moved, const void* from, const void* to,
                             const void* head) {
  const int32_t length = way_length(panel, way);
  int32_t d = moved < 0 ? 0 : moved > length ? length : moved;
  const intptr_t row = static_cast<intptr_t>(panel.width) * kPixelBytes;
  const uintptr_t old_page = reinterpret_cast<uintptr_t>(from);
  const uintptr_t new_page = reinterpret_cast<uintptr_t>(to);
  // The page's pixels in a row, behind the head's when the screen is flipped.
  const int32_t body = panel.width - panel.head;
  const int32_t body_x = panel.flipped ? panel.head : 0;
  const uintptr_t head_at = reinterpret_cast<uintptr_t>(head) + static_cast<uintptr_t>(panel.flipped ? 0 : body) * kPixelBytes;

  RowFrame frame;
  frame.split = panel.rows;
  const auto add = [&](uintptr_t base, uintptr_t after_split, int32_t pixels) __attribute__((always_inline)) {
    if (pixels <= 0) return;
    Column& column = frame.columns[frame.count++];
    column.base[0] = base;
    column.base[1] = after_split;
    column.bytes = static_cast<uint32_t>(pixels) * kPixelBytes;
  };
  if (panel.head > 0 && panel.flipped) add(head_at, head_at, panel.head);

  if (!way_is_upright(way)) {
    const uintptr_t x = static_cast<uintptr_t>(body_x) * kPixelBytes;
    // The screen's left edge is the first row, flipped the last one.
    const bool after = (way == PageWay::FromRight) != panel.flipped;
    if (after) {
      frame.split = panel.rows - d;
      add(old_page + x + d * row, new_page + x + (d - panel.rows) * row, body);
    } else {
      frame.split = d;
      add(new_page + x + (panel.rows - d) * row, old_page + x - d * row, body);
    }
  } else {
    // Every pixel: the border between the pages stays on whole steps, and the
    // page on the head's side goes on for up to three pixels, which are the
    // empty ones between the head and the tiles.
    const bool fine = panel.fine && panel.head >= panel.step;
    if (!fine) d = d / panel.step * panel.step;
    const auto border = [&](int32_t pixel) __attribute__((always_inline)) {
      return (panel.flipped ? pixel : pixel + panel.step - 1) / panel.step * panel.step;
    };
    // The screen's top is the row's end, flipped its start.
    const bool first = (way == PageWay::FromBelow) != panel.flipped;
    const auto at = [&](uintptr_t page, int32_t pixel) __attribute__((always_inline)) {
      return page + static_cast<uintptr_t>(body_x + pixel) * kPixelBytes;
    };
    if (first) {
      const int32_t b = border(d);
      add(at(new_page, body - d), at(new_page, body - d), b);
      add(at(old_page, b - d), at(old_page, b - d), body - b);
    } else {
      const int32_t b = border(body - d);
      add(at(old_page, d), at(old_page, d), b);
      add(at(new_page, b + d - body), at(new_page, b + d - body), body - b);
    }
  }
  if (panel.head > 0 && !panel.flipped) add(head_at, head_at, panel.head);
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
  uint32_t column = 0;
  uint32_t offset = 0;
  uint32_t half = 0;     // the half that is filled next

  // put(place, address, bytes, tell, last): the mark goes in last.
  template <typename Put>
  __attribute__((always_inline)) inline void fill(uint32_t place, uint32_t end, Put put) {
    while (place < end && row < rows) {
      const Column& piece = frame.columns[column];
      const uintptr_t from = piece.base[row >= frame.split] + offset;
      if (++column == frame.count) {
        column = 0;
        ++row;
        offset += row_bytes;
      }
      put(place, from, piece.bytes, (place + 1) % kHalf == 0, row == rows);
      ++place;
    }
  }

  // The DMA rests; the picture starts at the ring's first place.
  template <typename Put>
  __attribute__((always_inline)) inline void start(Put put) {
    row = 0;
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
