#pragma once

#include <sdkconfig.h>
#include <stddef.h>
#include <stdint.h>

#include "src/devices/common/list_ring.h"
#include "src/ui/navigation/card_grow.h"
#include "src/ui/navigation/page_way.h"

// A page slide on an RGB panel without a copied pixel. The chip's DMA sends the
// picture from PSRAM in an endless loop: a list of pieces whose last one
// points at the first again. While a page slides it gets lists of its own, in
// which every row is put together from the page that leaves and the page that
// comes in; the head stays where it is. A new list is written while the other
// one is being sent, then the last piece of that one points at it. Comes a new
// list too late, the same picture is sent once more: the stream never waits.
//
// One rule keeps the picture in its place: each list is exactly one picture
// long, and a list that is being sent never changes. Pure, so the host test
// can send pictures through it at any moment.
namespace rgb_slide {

struct Panel {
  int32_t width = 0;
  int32_t rows = 0;
  int32_t head = 0;       // the head's height, 0: no head, everything moves
  bool flipped = false;   // the screen turned by 180 degrees
};

// The S31's AXI GDMA wants its descriptors on eight bytes and moves 64 bit at a
// time: pieces start and end on four pixels there, as on the P4
// (p4_dsi_slide_rows.h). The S3's GDMA takes whole words.
#if defined(CONFIG_IDF_TARGET_ESP32S31)
constexpr size_t kItemAlign = 8;
constexpr int32_t kStep = 4;
#else
constexpr size_t kItemAlign = 4;
constexpr int32_t kStep = 2;
#endif

// The GDMA's descriptor (dma_descriptor_align4_t, dma_descriptor_align8_t).
struct alignas(kItemAlign > alignof(void*) ? kItemAlign : alignof(void*)) Item {
  volatile uint32_t control;
  const uint8_t* volatile buffer;
  Item* volatile next;
};
constexpr uint32_t kEnd = 1U << 30;     // the picture ends with this piece
constexpr uint32_t kOwner = 1U << 31;   // the DMA's
constexpr uint32_t control(uint32_t bytes, bool end) { return bytes | bytes << 12 | (end ? kEnd : 0) | kOwner; }
constexpr uint32_t bytes_of(const Item& item) { return item.control >> 12 & 0xFFFU; }

constexpr int32_t kPixelBytes = 2;
constexpr uint32_t kLongestPiece = 4032;    // the descriptor's 12 bits, in whole PSRAM bursts

constexpr int32_t way_length(const Panel& panel, PageWay way) {
  return way_is_upright(way) ? panel.rows - panel.head : panel.width;
}
// Two pieces in every row at most.
constexpr uint32_t most_items(int32_t rows) { return static_cast<uint32_t>(rows) * 2U; }

// A scrolled list (list_ring.h): the window's pixels come out of the list's own
// memory, as wide as the panel and with the panel's way round.
struct List {
  const uint8_t* memory = nullptr;
  int32_t length = 0;               // rows it holds
  int32_t x = 0, y = 0, w = 0, h = 0;  // the window on the screen, x and w in kStep
  int32_t top = 0;                  // the list's row at its upper edge
};

struct Picture {
  PageWay way = PageWay::FromRight;
  int32_t moved = 0;                // of way_length() pixels
  const uint8_t* from = nullptr;    // the page that leaves
  const uint8_t* to = nullptr;      // the page that comes in
  const uint8_t* head = nullptr;    // the framebuffer whose head is shown
  // A card that opens or closes instead of a page: `from` holds the screen
  // without it, `to` the one with the card; the part at that place is shown.
  bool is_card = false;
  card_grow::Rect at;
  card_grow::Rounding rounding;
  card_grow::From grow = card_grow::From::Middle;
  // A list instead of a page: `from` holds the screen.
  bool is_list = false;
  List list;
};

// A row of a card's picture. Beside the card both screens are the same, so the
// part of the one with it reaches to the screen's side where the card is
// fixed: two pieces are enough, three where a middle card's corners are round.
template <typename Add>
void card_row(const Panel& panel, const Picture& picture, int32_t row, uint32_t row_bytes, Add add) {
  const card_grow::Rect& at = picture.at;
  const uint32_t offset = static_cast<uint32_t>(row) * row_bytes;
  const int32_t line = (panel.flipped ? panel.rows - 1 - row : row) - at.y;
  if (line < 0 || line >= at.h) {
    add(picture.from + offset, row_bytes);
    return;
  }
  const int32_t from_end = line < at.h - 1 - line ? line : at.h - 1 - line;
  const int32_t inset = from_end < picture.rounding.radius ? picture.rounding.inset[from_end] : 0;
  // The screen's columns; flipped they lie the other way round.
  int32_t x1 = at.x <= 0 || picture.grow == card_grow::From::TopLeft ? 0 : at.x;
  int32_t x2 = at.x + at.w >= panel.width || picture.grow == card_grow::From::TopRight ? panel.width : at.x + at.w;
  if (picture.grow != card_grow::From::TopLeft) x1 += inset;
  if (picture.grow != card_grow::From::TopRight) x2 -= inset;
  if (panel.flipped) {
    const int32_t first = panel.width - x2;
    x2 = panel.width - x1;
    x1 = first;
  }
  const uint32_t first = static_cast<uint32_t>(x1 / kStep * kStep * kPixelBytes);
  const uint32_t end = static_cast<uint32_t>((x2 + kStep - 1) / kStep * kStep * kPixelBytes);
  add(picture.from + offset, first);
  add(picture.to + offset + first, end - first);
  add(picture.from + offset + end, row_bytes - end);
}

// A row of a list's picture: beside the window the screen, in it the list.
template <typename Add>
void list_row(const Panel& panel, const Picture& picture, int32_t row, uint32_t row_bytes, Add add) {
  const List& list = picture.list;
  const uint32_t offset = static_cast<uint32_t>(row) * row_bytes;
  const int32_t line = (panel.flipped ? panel.rows - 1 - row : row) - list.y;
  if (line < 0 || line >= list.h) {
    add(picture.from + offset, row_bytes);
    return;
  }
  const int32_t at = list_ring::place(list.top + line, list.length);
  const uint32_t source = static_cast<uint32_t>(panel.flipped ? list.length - 1 - at : at) * row_bytes;
  const uint32_t first = static_cast<uint32_t>((panel.flipped ? panel.width - list.x - list.w : list.x) * kPixelBytes);
  const uint32_t bytes = static_cast<uint32_t>(list.w * kPixelBytes);
  add(picture.from + offset, first);
  add(list.memory + source + first, bytes);
  add(picture.from + offset + first + bytes, row_bytes - first - bytes);
}

// The picture's pieces in the order the panel wants them; neighbours in memory
// become one piece.
template <typename Emit>
void pieces(const Panel& panel, const Picture& picture, Emit emit) {
  const uint32_t row_bytes = static_cast<uint32_t>(panel.width * kPixelBytes);
  const uint8_t* run = nullptr;
  uint32_t run_bytes = 0;
  const auto add = [&](const uint8_t* at, uint32_t bytes) {
    if (!bytes) return;
    if (run && run + run_bytes == at && run_bytes + bytes <= kLongestPiece) {
      run_bytes += bytes;
      return;
    }
    if (run) emit(run, run_bytes);
    run = at;
    run_bytes = bytes;
  };
  if (picture.is_card) {
    for (int32_t row = 0; row < panel.rows; ++row) card_row(panel, picture, row, row_bytes, add);
    if (run) emit(run, run_bytes);
    return;
  }
  if (picture.is_list) {
    for (int32_t row = 0; row < panel.rows; ++row) list_row(panel, picture, row, row_bytes, add);
    if (run) emit(run, run_bytes);
    return;
  }
  const int32_t length = way_length(panel, picture.way);
  int32_t d = picture.moved < 0 ? 0 : picture.moved > length ? length : picture.moved;
  if (!way_is_upright(picture.way)) d = d / kStep * kStep;  // whole rows go by one
  // Turned by 180 degrees the screen's last row comes first, and each row
  // backwards: every way becomes its opposite, the head stands at the end.
  const int32_t body = panel.rows - panel.head;
  const int32_t body_first = panel.flipped ? 0 : panel.head;
  const bool new_after = (way_goes_left(picture.way) || picture.way == PageWay::FromBelow) != panel.flipped;
  const uint32_t moved_bytes = static_cast<uint32_t>(d * kPixelBytes);
  // Under a page that goes off to the side the new one lies still, too.
  const uint32_t still_bytes = way_uncovers(picture.way) ? row_bytes - moved_bytes : 0;
  for (int32_t row = 0; row < panel.rows; ++row) {
    const uint32_t offset = static_cast<uint32_t>(row) * row_bytes;
    const int32_t line = row - body_first;
    if (line < 0 || line >= body) {
      add(picture.head + offset, row_bytes);
    } else if (way_is_upright(picture.way)) {
      // The new page lies still under the old one, which is pushed off it.
      int32_t source = new_after ? line + d : line - d;
      const bool fresh = source < 0 || source >= body;
      if (fresh) source = line;
      add((fresh ? picture.to : picture.from) + static_cast<uint32_t>(source + body_first) * row_bytes, row_bytes);
    } else if (new_after) {
      add(picture.from + offset + moved_bytes, row_bytes - moved_bytes);
      add(picture.to + offset + still_bytes, moved_bytes);
    } else {
      add(picture.to + offset + row_bytes - moved_bytes - still_bytes, moved_bytes);
      add(picture.from + offset, row_bytes - moved_bytes);
    }
  }
  if (run) emit(run, run_bytes);
}

// The driver's own list for one framebuffer.
struct Loop {
  Item* head = nullptr;
  Item* tail = nullptr;
};

// Follows the stream from there to the driver's list that sends `frame` over
// and over. False: no such list, the driver works differently.
template <typename Valid>
bool find_loop(Item* at, const uint8_t* frame, uint32_t frame_bytes, Valid valid, Loop& loop) {
  for (int steps = 0; steps < 4096; ++steps) {
    if (!valid(at)) return false;
    if (at->buffer == frame) {
      uint32_t bytes = 0;
      Item* item = at;
      while (valid(item) && item->buffer == frame + bytes && bytes_of(*item) && bytes + bytes_of(*item) <= frame_bytes) {
        bytes += bytes_of(*item);
        if (item->control & kEnd) break;
        item = item->next;
      }
      if (valid(item) && (item->control & kEnd) && bytes == frame_bytes && item->next == at) {
        loop.head = at;
        loop.tail = item;
        return true;
      }
    }
    at = at->next;
  }
  return false;
}

class Lists {
 public:
  // Two lists with most_items() places each.
  void use(Item* first, Item* second, uint32_t places) {
    items_[0] = first;
    items_[1] = second;
    places_ = places;
    tail_[0] = tail_[1] = nullptr;
  }

  // Which list holds the descriptor the DMA works on; -1: the driver's.
  int index_of(const Item* at) const {
    for (int i = 0; i < 2; ++i) {
      if (items_[i] && at >= items_[i] && at < items_[i] + places_) return i;
    }
    return -1;
  }

  // The list that was written last.
  int newest() const { return next_; }

  // From the next picture on, given where the DMA is.
  void begin(const Loop& from, const Item* at, const Panel& panel, const Picture& picture) {
    loop_ = from;
    const int running = index_of(at);
    next_ = running < 0 ? 0 : 1 - running;
    write(next_, panel, picture);
    // The list of the slide before may just be leaving for the driver's: both
    // lead here.
    if (running >= 0) tail_[running]->next = items_[next_];
    loop_.tail->next = items_[next_];
  }

  // The next picture, while the one that is being sent is not near its end.
  void prepare(const Item* at, const Panel& panel, const Picture& picture) {
    const int running = index_of(at);
    if (running >= 0) next_ = 1 - running;
    write(next_, panel, picture);
    (running >= 0 ? tail_[running] : loop_.tail)->next = items_[next_];
  }

  // The page that left stays after all: the driver's list loops again.
  void restore() { loop_.tail->next = loop_.head; }

  // Where the driver's list ends; after the driver changed the framebuffer it
  // points at the new one's list.
  Item* driver_next() const { return loop_.tail ? loop_.tail->next : nullptr; }

  // Both lists lead back to the driver's.
  void finish(Item* driver_head) {
    for (Item* tail : tail_) {
      if (tail) tail->next = driver_head;
    }
  }

 private:
  void write(int index, const Panel& panel, const Picture& picture) {
    Item* const first = items_[index];
    Item* item = first;
    Item* last = first;
    pieces(panel, picture, [&](const uint8_t* at, uint32_t bytes) {
      item->control = control(bytes, false);
      item->buffer = at;
      item->next = item + 1;
      last = item++;
    });
    last->control = last->control | kEnd;
    // Until another one is ready it is sent again and again.
    last->next = first;
    tail_[index] = last;
    __sync_synchronize();
  }

  Item* items_[2] = {nullptr, nullptr};
  Item* tail_[2] = {nullptr, nullptr};
  uint32_t places_ = 0;
  Loop loop_;
  int next_ = 0;
};

}  // namespace rgb_slide
