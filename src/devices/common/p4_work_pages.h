#pragma once

#include <stdint.h>

#include "src/devices/common/p4_dsi_slide_rows.h"

// The pictures of a slide for a panel whose bridge takes only a few large
// pieces: the ESP32-P4 v3.x stops asking after some six short ones (Waveshare
// 5-inch, 2026-12-26), so a row cannot come from two pages there. Its pictures
// lie ready in memory instead, in two work pages by turns: while one is shown,
// the 2D-DMA changes the other. Copying all of it takes as long as a picture
// lasts, so only what is not in its place yet is copied. For that a picture may
// begin anywhere in its work page: a page that moves then keeps its place in
// memory and the picture's beginning moves (Layout), and what is left to copy
// is what came in, or the head that stays.
//
// Pure, for the host test (test-p4-work-pages.mjs): no memory, no DMA.
namespace p4_work_pages {

// Where the picture's first pixel lies in the work page.
struct Layout {
  int32_t rows = 0;    // so many rows down, the rows go round
  int32_t pixels = 0;  // or so many pixels along the rows, whole words
};

// A rectangle in the work page, and the page and the place there it is from.
struct Part {
  uint8_t page = 0;  // 0 the old one, 1 the new one
  int32_t x = 0, y = 0, w = 0, h = 0;
  int32_t from_x = 0, from_y = 0;
};

// What the panel's DMA reads, in bytes from the work page's beginning.
struct Piece {
  uint32_t at = 0;
  uint32_t bytes = 0;
};

constexpr int32_t kPixelBytes = p4_dsi_slide::kPixelBytes;
constexpr int32_t kBurst = 2048;
constexpr uint32_t kMostParts = 224;
constexpr uint32_t kMostCopies = 160;
// What one more copy costs beside its pixels, in pixels.
constexpr int32_t kCopyCost = 1800;
// What moves in memory from picture to picture has to be copied in each of the
// next ones, too: without them the head stayed where it was and the whole page
// was copied again and again.
constexpr int64_t kPicturesAhead = 4;
// The panel's DMA reads whole words: along the rows a picture can only begin at
// every fourth pixel of its work page.
constexpr int32_t kWord = 4;

// How far a page that moves along the rows is in the next picture, when it goes
// into this work page (0 or 1) and the last picture had it at `last`. A page
// that has moved on by a whole number of words is in its place there already;
// by anything else all of it is copied again, 22 ms on the V2 for a picture
// that lasts 14.6 (2026-12-26). So one work page has it at 0, 4, 8, ... and the
// other one at 2, 6, 10, ...: two pixels at a time, never beyond `wanted`. The
// end of the way is always reached.
constexpr int32_t place_in(uint32_t work_page, int32_t wanted, int32_t last, int32_t length) {
  const int32_t first = work_page ? kWord / 2 : 0;
  int32_t place = last;
  if (wanted > last) {
    place = wanted - ((wanted - first) % kWord + kWord) % kWord;
    if (place < last) place = last;
  } else if (wanted < last) {
    place = wanted + ((first - wanted) % kWord + kWord) % kWord;
    if (place > last) place = last;
  }
  return place == last && (wanted == 0 || wanted == length) ? wanted : place;
}

struct Parts {
  Part list[kMostParts];
  uint32_t count = 0;
  bool full = false;
  void add(const Part& part) {
    if (part.w <= 0 || part.h <= 0) return;
    if (count == kMostParts) full = true;
    else list[count++] = part;
  }
};

struct Plan {
  Layout layout;
  Part copies[kMostCopies];
  uint32_t count = 0;
  int32_t cost = 0;     // of the copies, in pixels
  int64_t score = 0;    // and with those of the next pictures
  Piece pieces[2];
  uint32_t piece_count = 0;
};

// A work page has a row in front of the picture and, for one whose rows go
// round, some of its first ones once more behind its last.
struct Shape {
  int32_t width = 0;
  int32_t rows = 0;
  int32_t tail() const { return (kBurst - 1 + width * kPixelBytes) / (width * kPixelBytes); }
  int32_t all_rows() const { return 1 + rows + (tail() > 1 ? tail() : 1); }
  uint32_t bytes() const { return static_cast<uint32_t>(all_rows() * width * kPixelBytes); }
};

namespace detail {

// It lies as in its page, only some rows further down and up to a word before
// its place there (place_in), always on the same side: it stays when the page
// has moved on.
inline bool stays(const Part& part) {
  const int32_t before = part.from_x - part.x;
  return before >= 0 && before < kWord && part.y >= part.from_y && part.y - part.from_y <= 2;
}

inline bool same_place(const Part& a, const Part& b) {
  return a.page == b.page && a.x - a.from_x == b.x - b.from_x && a.y - a.from_y == b.y - b.from_y;
}

// `part` without what `have` covers.
inline void without(const Part& part, const Part& have, Parts& out) {
  const int32_t x0 = have.x > part.x ? have.x : part.x, x1 = have.x + have.w < part.x + part.w ? have.x + have.w : part.x + part.w;
  const int32_t y0 = have.y > part.y ? have.y : part.y, y1 = have.y + have.h < part.y + part.h ? have.y + have.h : part.y + part.h;
  if (x0 >= x1 || y0 >= y1) {
    out.add(part);
    return;
  }
  const auto cut = [&](int32_t x, int32_t y, int32_t w, int32_t h) {
    out.add({part.page, x, y, w, h, part.from_x + x - part.x, part.from_y + y - part.y});
  };
  cut(part.x, part.y, part.w, y0 - part.y);
  cut(part.x, y1, part.w, part.y + part.h - y1);
  cut(part.x, y0, x0 - part.x, y1 - y0);
  cut(x1, y0, part.x + part.w - x1, y1 - y0);
}

// A part of the picture, where it lies in a work page of this layout.
inline void place(const Shape& shape, const Layout& layout, const Part& part, Parts& out) {
  const auto cut = [&](int32_t x, int32_t w, int32_t y, int32_t h, int32_t to_x, int32_t to_y) {
    out.add({part.page, to_x, to_y, w, h, part.from_x + x, part.from_y + y});
  };
  if (layout.pixels) {
    // Along the rows: what passes a row's end goes on in the next one, what
    // lies before its beginning in the one above.
    const int32_t first = part.x + layout.pixels, end = first + part.w, width = shape.width;
    if (first < 0) cut(0, (end < 0 ? end : 0) - first, 0, part.h, first + width, part.y);
    if (end > 0 && first < width) {
      const int32_t a = first > 0 ? first : 0, b = end < width ? end : width;
      cut(a - first, b - a, 0, part.h, a, part.y + 1);
    }
    if (end > width) {
      const int32_t a = first > width ? first : width;
      cut(a - first, end - a, 0, part.h, a - width, part.y + 2);
    }
    return;
  }
  const auto rows = [&](int32_t y, int32_t h, int32_t to_y) {
    if (h <= 0) return;
    cut(0, part.w, y, h, part.x, to_y + 1);
    // The first rows once more, behind the last one.
    if (layout.rows && to_y < shape.tail()) {
      cut(0, part.w, y, to_y + h > shape.tail() ? shape.tail() - to_y : h, part.x, to_y + 1 + shape.rows);
    }
  };
  const int32_t first = part.y + layout.rows, end = first + part.h;
  if (end <= shape.rows) rows(0, part.h, first);
  else if (first >= shape.rows) rows(0, part.h, first - shape.rows);
  else {
    rows(0, shape.rows - first, first);
    rows(shape.rows - first, end - shape.rows, 0);
  }
}

}  // namespace detail

// The picture's parts out of the bands a slide or a card is made of. False: one
// of them is from neither page.
inline bool parts_of(const p4_dsi_slide::RowFrame& frame, const Shape& shape, const void* old_page, const void* new_page, Parts& out) {
  const int32_t row = shape.width * kPixelBytes;
  const int64_t size = static_cast<int64_t>(row) * shape.rows;
  out.count = 0;
  out.full = false;
  int32_t first = 0;
  for (uint32_t b = 0; b < frame.count && first < shape.rows; ++b) {
    const p4_dsi_slide::Band& band = frame.bands[b];
    const int32_t end = band.end < shape.rows ? band.end : shape.rows;
    int32_t x = 0;
    for (uint32_t i = 0; i < band.count && end > first; ++i) {
      const p4_dsi_slide::RowPiece& piece = band.pieces[i];
      const int32_t w = static_cast<int32_t>(piece.bytes) / kPixelBytes;
      // Unsigned, as the pieces are: a base may lie before its page.
      const uintptr_t at = piece.base + static_cast<uintptr_t>(first) * static_cast<uintptr_t>(row);
      Part part;
      part.x = x;
      part.y = first;
      part.w = w;
      part.h = end - first;
      const int64_t in_old = static_cast<int64_t>(at) - static_cast<int64_t>(reinterpret_cast<uintptr_t>(old_page));
      const int64_t in_new = static_cast<int64_t>(at) - static_cast<int64_t>(reinterpret_cast<uintptr_t>(new_page));
      const bool is_old = in_old >= 0 && in_old < size;
      if (!is_old && (in_new < 0 || in_new >= size)) return false;
      const int32_t offset = static_cast<int32_t>((is_old ? in_old : in_new) / kPixelBytes);
      part.page = is_old ? 0 : 1;
      part.from_x = offset % shape.width;
      part.from_y = offset / shape.width;
      if (part.from_x + w > shape.width || part.from_y + part.h > shape.rows) return false;
      out.add(part);
      x += w;
    }
    if (end > first && x != shape.width) return false;
    first = end;
  }
  return first == shape.rows && !out.full;
}

// What one work page holds, and what the next picture needs in it.
class WorkPage {
 public:
  void begin() { have_.count = 0; }
  // Something new was drawn into that page: what is here of it is an old one.
  void changed(uint8_t page) {
    uint32_t kept = 0;
    for (uint32_t i = 0; i < have_.count; ++i) {
      if (have_.list[i].page != page) have_.list[kept++] = have_.list[i];
    }
    have_.count = kept;
  }

  // The cheapest way to have this picture here, or `only` that one. False: too
  // many parts.
  bool plan(const Shape& shape, const Parts& picture, Plan& best, Parts& spare, Parts& rest, const Layout* only = nullptr) const {
    best.cost = -1;
    const auto consider = [&](Layout layout) {
      if (layout.rows < 0) layout.rows += shape.rows;
      if (layout.rows >= shape.rows) layout.rows -= shape.rows;
      layout.pixels = (layout.pixels - (layout.pixels % kWord + kWord) % kWord);
      if (layout.pixels <= -shape.width || layout.pixels >= shape.width) return;
      if (best.cost >= 0 && best.layout.rows == layout.rows && best.layout.pixels == layout.pixels) return;
      try_layout(shape, picture, layout, best, spare, rest);
    };
    if (only) {
      consider(*only);
      if (best.cost < 0) return false;
      pieces(shape, best);
      return true;
    }
    consider(Layout());
    consider(layout_);
    // The largest part of either page keeps the place it has in its page.
    for (uint8_t page = 0; page < 2; ++page) {
      const Part* large = nullptr;
      for (uint32_t i = 0; i < picture.count; ++i) {
        const Part& part = picture.list[i];
        if (part.page == page && (!large || part.w * part.h > large->w * large->h)) large = &part;
      }
      if (!large) continue;
      if (large->from_x == large->x) consider({large->from_y - large->y, 0});
      else if (large->from_y == large->y) consider({0, large->from_x - large->x});
    }
    if (best.cost < 0) return false;
    pieces(shape, best);
    return true;
  }

  // The copies are made: this is what lies here now.
  void done(const Shape& shape, const Parts& picture, const Layout& layout) {
    layout_ = layout;
    have_.count = 0;
    have_.full = false;
    for (uint32_t i = 0; i < picture.count; ++i) detail::place(shape, layout, picture.list[i], have_);
    if (have_.full) have_.count = 0;
  }

 private:
  void try_layout(const Shape& shape, const Parts& picture, const Layout& layout, Plan& best, Parts& placed, Parts& rest) const {
    placed.count = 0;
    placed.full = false;
    for (uint32_t i = 0; i < picture.count; ++i) detail::place(shape, layout, picture.list[i], placed);
    if (placed.full) return;
    int32_t cost = 0;
    uint32_t copies = 0;
    int64_t score = 0;
    for (uint32_t i = 0; i < placed.count; ++i) {
      if (!detail::stays(placed.list[i])) score += kPicturesAhead * (placed.list[i].w * placed.list[i].h);
    }
    // First what it would cost, then its copies where it is the cheapest.
    for (int pass = 0; pass < 2; ++pass) {
      if (pass) {
        best.layout = layout;
        best.cost = cost;
        best.score = score;
        best.count = 0;
      }
      for (uint32_t i = 0; i < placed.count; ++i) {
        rest.count = 0;
        rest.full = false;
        rest.add(placed.list[i]);
        for (uint32_t h = 0; h < have_.count && rest.count; ++h) {
          if (!detail::same_place(have_.list[h], placed.list[i])) continue;
          // What is left of each goes to the end of the list, the rest moves up.
          const uint32_t before = rest.count;
          for (uint32_t r = 0; r < before; ++r) detail::without(Part(rest.list[r]), have_.list[h], rest);
          for (uint32_t r = before; r < rest.count; ++r) rest.list[r - before] = rest.list[r];
          rest.count -= before;
        }
        if (rest.full) return;
        for (uint32_t r = 0; r < rest.count; ++r) {
          if (pass) best.copies[best.count++] = rest.list[r];
          else {
            cost += rest.list[r].w * rest.list[r].h + kCopyCost;
            ++copies;
          }
        }
      }
      if (!pass) {
        score += cost;
        if (copies > kMostCopies || (best.cost >= 0 && best.score <= score)) return;
      }
    }
  }

  static void pieces(const Shape& shape, Plan& plan) {
    const uint32_t row = static_cast<uint32_t>(shape.width * kPixelBytes);
    const uint32_t frame = row * static_cast<uint32_t>(shape.rows);
    plan.piece_count = 1;
    if (plan.layout.pixels) {
      plan.pieces[0] = {static_cast<uint32_t>(static_cast<int32_t>(row) + plan.layout.pixels * kPixelBytes), frame};
      return;
    }
    const uint32_t skipped = row * static_cast<uint32_t>(plan.layout.rows);
    plan.pieces[0] = {row + skipped, frame - skipped};
    if (!skipped) return;
    // The first piece ends with a whole request of the bridge, in the rows that
    // lie there once more; the second goes on from that place.
    const uint32_t first = (frame - skipped + kBurst - 1) / kBurst * kBurst;
    if (first >= frame) {
      plan.pieces[0].bytes = frame;
      return;
    }
    plan.pieces[0].bytes = first;
    plan.pieces[1] = {row + first - (frame - skipped), frame - first};
    plan.piece_count = 2;
  }

  Parts have_;
  Layout layout_;
};

}  // namespace p4_work_pages
