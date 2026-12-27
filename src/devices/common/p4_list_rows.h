#pragma once

#include <stdint.h>

#include "src/devices/common/list_ring.h"
#include "src/devices/common/p4_dsi_slide_rows.h"

// One picture of a scrolled list on a P4 panel, put together like a page slide
// (p4_dsi_slide_rows.h): the window's pixels come out of the list's own memory
// (list_ring.h), everything beside it out of the screen. Two or three pieces in
// a row, as many as a page that goes up or down needs: what lies right of the
// window in one row and left of it in the next is one piece.
//
// On a panel that lies as the screen does a list moves by whole rows. On one
// that stands upright inside it moves along the panel's rows, where the DMA can
// start on every fourth pixel only: a list that stands between two of those is
// read from a copy that lies one to three pixels further on (ListPhases). Pure.
namespace p4_dsi_slide {

struct ListShape {
  Panel panel;
  int32_t first_row = 0;  // the panel's rows that show a part of the window
  int32_t rows = 0;
  int32_t from = 0;       // and its pixels in them, whole steps
  int32_t pixels = 0;
  int32_t length = 0;     // rows of the list the memory holds
  int32_t window() const { return panel.lies ? rows : pixels; }
};

// Along the panel's rows the memory leaves four pixels at either end: in front
// the copies need them, and behind it the first four stand once more for a
// piece that begins between two steps and goes on at the start.
constexpr int32_t kRim = kStep;
constexpr int32_t length_along(int32_t width) { return width / kStep * kStep - 2 * kRim; }

// Row `row` of the list, as a pixel of such a memory's rows.
constexpr int32_t pixel_of(const ListShape& shape, int32_t row) {
  const int32_t at = list_ring::place(row, shape.length);
  return shape.panel.flipped ? kRim + at : kRim + shape.length - 1 - at;
}
// The first of the window's pixels in a row, with row `top` at its upper edge.
constexpr int32_t first_pixel(const ListShape& shape, int32_t top) {
  return shape.panel.flipped ? pixel_of(shape, top) : pixel_of(shape, top + shape.pixels - 1);
}
constexpr int32_t phase_of(const ListShape& shape, int32_t top) {
  return shape.panel.lies ? 0 : first_pixel(shape, top) & (kStep - 1);
}

// Where rows of the list go: the memory is a small panel of its own that lies as
// the panel does, its screen's rows are the list's. fn(row of that screen,
// first of the list's rows, how many).
template <typename Fn>
inline void place_rows(const ListShape& shape, int32_t row, int32_t count, Fn fn) {
  list_ring::stretches(row, count, shape.length, [&](int32_t at, int32_t done, int32_t here) {
    if (shape.panel.lies) {
      fn(at, done, here);
      return;
    }
    fn(kRim + at, done, here);
    // The first pixels once more behind the last ones.
    const int32_t from = shape.panel.flipped ? 0 : shape.length - kRim;
    const int32_t a = at > from ? at : from;
    const int32_t b = at + here < from + kRim ? at + here : from + kRim;
    if (a < b) fn(shape.panel.flipped ? kRim + a + shape.length : kRim + a - shape.length, done + a - at, b - a);
  });
}
// The pixels of the panel's rows that such rows of the memory's screen are.
constexpr int32_t pixels_from(const ListShape& shape, int32_t row, int32_t count) {
  return shape.panel.flipped ? row : shape.length + 2 * kRim - row - count;
}

// `at[k]`: the memory that holds the list k pixels further on. False: that one
// is not there.
inline bool compose_list(RowFrame& frame, const ListShape& shape, const void* screen, const uintptr_t at[kStep], int32_t top) {
  const Panel& panel = shape.panel;
  const uintptr_t row_bytes = static_cast<uintptr_t>(panel.width) * kPixelBytes;
  const uintptr_t beside = reinterpret_cast<uintptr_t>(screen);
  const int32_t first = shape.first_row, end = shape.first_row + shape.rows;
  const int32_t left = shape.from, right = panel.width - shape.from - shape.pixels;
  const int32_t phase = phase_of(shape, top);
  if (!at[phase]) return false;
  frame.count = 0;
  if (first > 0) add_piece(add_band(frame, first), beside, panel.width);

  // Rows that are put together alike; `list` adds the window's pieces.
  const auto rows = [&](int32_t from, int32_t to, auto list) {
    const auto some = [&](int32_t until, bool opens, bool closes) {
      Band& band = add_band(frame, until);
      if (opens) add_piece(band, beside, left);
      list(band);
      add_piece(band, beside + static_cast<uintptr_t>(shape.from + shape.pixels) * kPixelBytes, closes ? right : right + left);
    };
    if (from == first && left > 0) {
      some(from + 1, true, from + 1 == end);
      ++from;
    }
    const bool closes = to == end && left > 0;
    if (from < to - (closes ? 1 : 0)) some(to - (closes ? 1 : 0), false, to == end && !closes);
    if (closes && from < to) some(to, false, true);
  };

  if (panel.lies) {
    // Whole rows: up to where the memory ends, and on from its start.
    const int32_t start = panel.flipped ? shape.length - 1 - list_ring::place(top + shape.rows - 1, shape.length) : list_ring::place(top, shape.length);
    const int32_t split = first + (shape.rows < shape.length - start ? shape.rows : shape.length - start);
    const auto piece = [&](int32_t row, int32_t source) {
      return [&, row, source](Band& band) {
        add_piece(band, at[0] + static_cast<uintptr_t>(shape.from) * kPixelBytes + static_cast<uintptr_t>(source - row) * row_bytes, shape.pixels);
      };
    };
    rows(first, split, piece(first, start));
    if (split < end) rows(split, end, piece(split, 0));
  } else {
    const int32_t source = first_pixel(shape, top);
    const int32_t whole = -floor_to(-(kRim + shape.length - source), kStep);
    const int32_t before = whole < shape.pixels ? whole : shape.pixels;
    const uintptr_t memory = at[phase] - static_cast<uintptr_t>(first) * row_bytes;
    rows(first, end, [&](Band& band) {
      add_piece(band, memory + static_cast<uintptr_t>(source - phase) * kPixelBytes, before);
      add_piece(band, memory + static_cast<uintptr_t>(kRim) * kPixelBytes, shape.pixels - before);
    });
  }
  if (end < panel.rows) add_piece(add_band(frame, panel.rows), beside, panel.width);
  return true;
}

// The same for whoever copies the pieces instead of sending them: a panel that
// takes a few large ones (p4_work_pages.h) and one behind bounce buffers
// (rgb_bounce_slide.h). A piece may begin at any pixel there, so the one
// memory is enough and the list stands exactly at `top`; none goes on in the next row.
inline void compose_list_exactly(RowFrame& frame, const ListShape& shape, const void* screen, const void* memory, int32_t top) {
  const Panel& panel = shape.panel;
  const uintptr_t row_bytes = static_cast<uintptr_t>(panel.width) * kPixelBytes;
  const uintptr_t beside = reinterpret_cast<uintptr_t>(screen);
  const uintptr_t list = reinterpret_cast<uintptr_t>(memory);
  const int32_t first = shape.first_row, end = shape.first_row + shape.rows;
  frame.count = 0;
  if (first > 0) add_piece(add_band(frame, first), beside, panel.width);
  const auto rows = [&](int32_t until, auto window) {
    Band& band = add_band(frame, until);
    add_piece(band, beside, shape.from);
    window(band);
    add_piece(band, beside + static_cast<uintptr_t>(shape.from + shape.pixels) * kPixelBytes, panel.width - shape.from - shape.pixels);
  };
  if (panel.lies) {
    const int32_t start = panel.flipped ? shape.length - 1 - list_ring::place(top + shape.rows - 1, shape.length) : list_ring::place(top, shape.length);
    const int32_t split = first + (shape.rows < shape.length - start ? shape.rows : shape.length - start);
    const auto from_row = [&](int32_t row, int32_t source) {
      return [&, row, source](Band& band) {
        add_piece(band, list + static_cast<uintptr_t>(shape.from) * kPixelBytes + static_cast<uintptr_t>(source - row) * row_bytes, shape.pixels);
      };
    };
    rows(split, from_row(first, start));
    if (split < end) rows(end, from_row(split, 0));
  } else {
    const int32_t source = first_pixel(shape, top);
    const int32_t left = kRim + shape.length - source;
    const int32_t before = left < shape.pixels ? left : shape.pixels;
    const uintptr_t base = list - static_cast<uintptr_t>(first) * row_bytes;
    rows(end, [&](Band& band) {
      add_piece(band, base + static_cast<uintptr_t>(source) * kPixelBytes, before);
      add_piece(band, base + static_cast<uintptr_t>(kRim) * kPixelBytes, shape.pixels - before);
    });
  }
  if (end < panel.rows) add_piece(add_band(frame, panel.rows), beside, panel.width);
}

// Which parts of the three copies are as the memory is. Four pixels at a time
// over all of its rows: what comes in lies over the window's whole width.
class ListPhases {
 public:
  struct Stretch {
    int32_t phase = 0;
    int32_t from = 0;    // pixels of a row
    int32_t pixels = 0;
  };

  // Nothing of them is there yet. `copies`: how many there is memory for, the
  // one two pixels further on first.
  void begin(int32_t length, int32_t copies) {
    blocks_ = (length + kRim) / kStep;
    copies_ = blocks_ > kMostBlocks ? 0 : copies;
    busy_ = Stretch();
    for (auto& phase : stale_) {
      for (uint32_t& word : phase) word = 0xFFFFFFFFU;
    }
  }

  // The memory's pixels from there on have changed.
  void changed(int32_t from, int32_t pixels) {
    for (int32_t block = block_of(from); block <= block_of(from + pixels - 1); ++block) {
      for (auto& phase : stale_) phase[block >> 5] |= 1U << (block & 31);
    }
  }

  // A window that begins there can be shown from the copy `phase` pixels on.
  bool holds(const ListShape& shape, int32_t top) const {
    const int32_t phase = phase_of(shape, top);
    if (phase == 0) return true;
    if (!has(phase)) return false;
    bool whole = true;
    window(shape, top, [&](int32_t from, int32_t to) { whole = whole && fresh(phase, from, to); });
    return whole;
  }

  // The next part to copy for a window that stands there, at most `most` pixels
  // of a row. Until copied() it is neither there nor to be done.
  bool next(const ListShape& shape, int32_t top, int32_t most, Stretch& stretch) {
    if (busy_.phase) return false;
    static constexpr int32_t kOrder[] = {2, 1, 3};
    const int32_t wanted = phase_of(shape, top);
    for (int32_t i = -1; i < 3; ++i) {
      const int32_t phase = i < 0 ? wanted : kOrder[i];
      if (!phase || !has(phase) || (i >= 0 && phase == wanted)) continue;
      stretch.phase = 0;
      window(shape, top, [&](int32_t from, int32_t to) {
        if (stretch.phase) return;
        for (int32_t block = from; block <= to; ++block) {
          if (!stale(phase, block)) {
            if (stretch.phase) return;
            continue;
          }
          if (!stretch.phase) {
            stretch.phase = phase;
            stretch.from = kRim + block * kStep;
            stretch.pixels = 0;
          }
          if (stretch.pixels + kStep > most) return;
          stretch.pixels += kStep;
        }
      });
      if (!stretch.phase) continue;
      for (int32_t block = block_of(stretch.from); block <= block_of(stretch.from + stretch.pixels - 1); ++block) {
        stale_[phase - 1][block >> 5] &= ~(1U << (block & 31));
      }
      busy_ = stretch;
      return true;
    }
    return false;
  }
  void copied(bool well) {
    if (!well && busy_.phase) {
      for (int32_t block = block_of(busy_.from); block <= block_of(busy_.from + busy_.pixels - 1); ++block) {
        stale_[busy_.phase - 1][block >> 5] |= 1U << (block & 31);
      }
    }
    busy_ = Stretch();
  }

 private:
  static constexpr int32_t kMostBlocks = 352;
  static constexpr int32_t block_of(int32_t pixel) { return (pixel - kRim) / kStep; }
  bool has(int32_t phase) const { return phase == 2 ? copies_ > 0 : phase == 1 ? copies_ > 1 : copies_ > 2; }
  bool stale(int32_t phase, int32_t block) const { return (stale_[phase - 1][block >> 5] >> (block & 31)) & 1U; }
  bool fresh(int32_t phase, int32_t from, int32_t to) const {
    if (busy_.phase == phase && block_of(busy_.from) <= to && block_of(busy_.from + busy_.pixels - 1) >= from) return false;
    for (int32_t block = from; block <= to; ++block) {
      if (stale(phase, block)) return false;
    }
    return true;
  }
  // The blocks such a window reads, in one or two stretches.
  template <typename Fn>
  void window(const ListShape& shape, int32_t top, Fn fn) const {
    const int32_t source = first_pixel(shape, top);
    const int32_t past = source + shape.pixels - (kRim + shape.length);
    fn(block_of(source), past > 0 ? blocks_ - 1 : block_of(source + shape.pixels - 1));
    if (past > 0) fn(0, block_of(kRim + past - 1));
  }

  uint32_t stale_[3][kMostBlocks / 32] = {};
  int32_t blocks_ = 0;
  int32_t copies_ = 0;
  Stretch busy_;
};

// The list's rows in the memory: what a window showed and nothing has written
// over since.
struct DrawnRows {
  int32_t from = 0, end = 0;
  void show(int32_t top, int32_t window, int32_t length) {
    if (top > end || top + window < from) {
      from = top;
      end = top + window;
      return;
    }
    if (top + window > end) {
      end = top + window;
      if (from < end - length) from = end - length;
    }
    if (top < from) {
      from = top;
      if (end > from + length) end = from + length;
    }
  }
};

// Where a list stands that is wanted at `top`: there, or as near to it as the
// copies allow.
inline int32_t nearest_top(const ListShape& shape, const ListPhases& phases, int32_t top, const DrawnRows& drawn) {
  static constexpr int32_t kNear[] = {0, -1, 1, -2, 2, -3, 3};
  for (const int32_t off : kNear) {
    const int32_t at = top + off;
    if (off && (at < drawn.from || at + shape.window() > drawn.end)) continue;
    if (shape.panel.lies || phases.holds(shape, at)) return at;
  }
  return INT32_MIN;
}

}  // namespace p4_dsi_slide
