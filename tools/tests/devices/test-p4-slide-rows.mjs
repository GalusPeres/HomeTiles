// The head stays while a page slides, Home lies still under the page that is
// pushed away, and a card grows out of its middle or its corner (user
// 2026-12-23): every picture is put together row by row from the two
// framebuffers. Checked against what the screen should show, pixel by pixel,
// for all four ways, both mountings, with and without a head.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({
  label: 'P4 slide rows',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "src/devices/common/p4_dsi_slide_rows.h"
using namespace p4_dsi_slide;
// The screen is W x H, the panel H x W (a small one with the V2's shape).
constexpr int W = 128, H = 80;
int panel_at(bool flipped, int x, int y) {
  // display: (x, y) lies in row x at H-1-y, flipped in row W-1-x at y.
  return flipped ? (W - 1 - x) * H + y : x * H + (H - 1 - y);
}
// The DMA on its ring: takes a piece at a time with its mark, tells at the end
// of a half, waits at a piece without one. The firmware hears of it later,
// sometimes of two halves at once.
constexpr uint32_t kPlaces = 32;
struct Sent { uintptr_t from; uint32_t bytes; bool tell, last, marked; };
long send(const RowFrame& frame, int lateness, uint16_t* out, bool& right) {
  static Sent ring[kPlaces];
  static RingFeed<kPlaces> feed;
  for (Sent& piece : ring) { if (piece.marked) { std::puts("a mark is left over"); right = false; } }
  const auto put = [&](uint32_t place, uintptr_t from, uint32_t bytes, bool tell, bool last) {
    if (ring[place].marked) { std::puts("written while it is sent"); right = false; }
    ring[place] = {from, bytes, tell, last, true};
  };
  const auto marked = [&](uint32_t place) { return ring[place].marked; };
  feed.frame = frame; feed.rows = W; feed.row_bytes = H * 2;
  feed.start(put);
  uint8_t* to = reinterpret_cast<uint8_t*>(out);
  uint32_t at = 0; int told = -1; long waits = 0;
  for (int steps = 0; steps < 100000; ++steps) {
    if (told >= 0 && told-- == 0) feed.refill(marked, put);
    Sent& piece = ring[at];
    if (!piece.marked) { ++waits; if (told < 0) told = 0; feed.refill(marked, put); if (!ring[at].marked) { std::puts("stuck"); right = false; return 0; } continue; }
    if (to + piece.bytes > reinterpret_cast<uint8_t*>(out) + W * H * 2) { std::puts("too much"); right = false; return 0; }
    std::memcpy(to, reinterpret_cast<const void*>(piece.from), piece.bytes); to += piece.bytes;
    piece.marked = false;
    if (piece.tell && told < 0) told = lateness ? std::rand() % lateness : 0;
    if (piece.last) break;
    at = (at + 1) % kPlaces;
  }
  if (to != reinterpret_cast<uint8_t*>(out) + W * H * 2) { std::puts("not a whole picture"); right = false; }
  return waits;
}
std::vector<uint16_t> from(W * H + 8), to(W * H), out(W * H), sent(W * H);
std::vector<uint16_t> copies[4];
void paint(bool flipped) {
  // A pixel names its page and its place on the screen.
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
    from[4 + panel_at(flipped, x, y)] = static_cast<uint16_t>(y * W + x);
    to[panel_at(flipped, x, y)] = static_cast<uint16_t>(0x8000 | (y * W + x));
  }
}
const uint16_t* old_page() { return from.data() + 4; }
// Reads the frame as the DMA does. Every piece whole 64 bit words of a buffer.
bool read(const RowFrame& frame, int step, const char* what, int moved) {
  uint8_t* at = reinterpret_cast<uint8_t*>(out.data());
  uint32_t band = 0;
  for (int row = 0; row < W; ++row) {
    while (band < frame.count && row >= frame.bands[band].end) ++band;
    if (band >= frame.count || frame.bands[band].count < 1 || frame.bands[band].count > 4) { std::printf("%s bands moved=%d row=%d\n", what, moved, row); return false; }
    for (uint32_t i = 0; i < frame.bands[band].count; ++i) {
      const RowPiece& piece = frame.bands[band].pieces[i];
      const uintptr_t address = piece.base + static_cast<uintptr_t>(row) * H * 2;
      const auto inside = [&](const uint16_t* buffer, size_t pixels) {
        const uintptr_t a = reinterpret_cast<uintptr_t>(buffer);
        return address >= a && address + piece.bytes <= a + pixels * 2 && (address - a) % 8 == 0;
      };
      bool in = inside(from.data(), from.size()) || inside(to.data(), to.size());
      for (const auto& copy : copies) in = in || (!copy.empty() && inside(copy.data(), copy.size()));
      if (!in || piece.bytes % (2 * step)) { std::printf("%s outside moved=%d row=%d\n", what, moved, row); return false; }
      std::memcpy(at, reinterpret_cast<const void*>(address), piece.bytes);
      at += piece.bytes;
    }
  }
  if (at != reinterpret_cast<uint8_t*>(out.data()) + W * H * 2) { std::printf("%s size\n", what); return false; }
  return true;
}
int main() {
  long pictures = 0, waits = 0, gaps = 0, cards = 0;
  // ready: which of the three copies are there.
  for (int head : {0, 16}) for (bool flipped : {false, true}) for (int ready : {0, 2, 7}) {
    paint(flipped);
    Moving moving;
    for (int k = 1; k < 4; ++k) {
      copies[k].clear();
      if (!(ready >> (k - 1) & 1)) continue;
      copies[k].assign(W * H + 8, 0);
      for (int i = -4; i < W * H + 4 - k; ++i) copies[k][4 + i] = from[4 + i + k];
      moving.at[k] = reinterpret_cast<uintptr_t>(copies[k].data() + 4);
    }
    for (PageWay way : {PageWay::FromRight, PageWay::FromLeft, PageWay::FromBelow, PageWay::FromAbove}) {
      Panel panel; panel.width = H; panel.rows = W; panel.head = head; panel.flipped = flipped;
      const int length = way_length(panel, way);
      if (length != (way_is_upright(way) ? H - head : W)) { std::puts("length"); return 1; }
      for (int moved = -3; moved <= length + 3; ++moved) for (bool new_head : {false, true}) {
        const RowFrame frame = compose_rows(panel, way, moved, old_page(), to.data(), new_head ? to.data() : old_page(), moving);
        if (!read(frame, 4, "page", moved)) return 1;
        int d = moved < 0 ? 0 : moved > length ? length : moved;
        // One pixel at a time with all three copies, two with the middle one.
        if (way_is_upright(way) && d < length) d = ready == 7 ? d : ready == 2 ? d / 2 * 2 : d / 4 * 4;
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
          int sx = x, sy = y; bool is_new = false;
          if (y < head) is_new = new_head;
          else if (way == PageWay::FromRight) { sx = x + d; if (sx >= W) { sx -= W; is_new = true; } }
          else if (way == PageWay::FromLeft) { sx = x - d; if (sx < 0) { sx += W; is_new = true; } }
          else if (way == PageWay::FromBelow) { sy = y + d; if (sy >= H) { sy = y; is_new = true; } }
          else { sy = y - d; if (sy < head) { sy = y; is_new = true; } }
          const uint16_t want = static_cast<uint16_t>((is_new ? 0x8000 : 0) | (sy * W + sx));
          const uint16_t got = out[panel_at(flipped, x, y)];
          if (got == want) continue;
          // Up to three rows beside the moving page's edge are empty ones.
          const int edge = way == PageWay::FromBelow ? H - d : head + d;
          if (way_is_upright(way) && is_new && std::abs(y - edge) <= 3 && !(got & 0x8000)) { ++gaps; continue; }
          std::printf("head=%d flipped=%d ready=%d way=%d moved=%d at %d,%d: %04x not %04x\n", head, flipped, ready, int(way), moved, x, y, got, want); return 1;
        }
        bool right = true;
        waits += send(frame, moved % 3 == 0 ? 0 : moved % 3 == 1 ? 12 : 40, sent.data(), right);
        if (!right || sent != out) { std::printf("ring way=%d moved=%d\n", int(way), moved); return 1; }
        ++pictures;
      }
    }
  }
  // Cards: the whole screen, a popup of the screen's height, one in each corner.
  using namespace card_grow;
  for (bool flipped : {false, true}) {
    paint(flipped);
    Panel panel; panel.width = H; panel.rows = W; panel.head = 16; panel.flipped = flipped;
    for (const Rect card : {Rect{0, 0, W, H}, Rect{24, 0, 80, H}, Rect{23, 8, 81, 64}, Rect{4, 4, 61, 60}, Rect{60, 4, 64, 60}})
      for (From grow : {From::Middle, From::TopLeft, From::TopRight}) for (int open = 0; open <= kOpen; open += 8) {
        const Shape shape = card_grow::shape(card, grow, open, 1, 4, false);
        const Span spans[2] = {shape.x, shape.y};
        const int size[2] = {card.w, card.h}, at[2] = {card.x, card.y};
        for (int k = 0; k < 2; ++k) {
          if (spans[k].first < 0 || spans[k].last < 0 || spans[k].at < at[k] || spans[k].at + spans[k].size() > at[k] + size[k]) { std::puts("shape"); return 1; }
          if (open == kOpen && (spans[k].at != at[k] || spans[k].size() != size[k])) { std::puts("not whole"); return 1; }
        }
        if (!read(compose_card(panel, card, shape, to.data(), old_page()), 4, "card", open)) return 1;
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
          const int cx = x - shape.x.at, cy = y - shape.y.at;
          uint16_t want = static_cast<uint16_t>(y * W + x);
          if (cx >= 0 && cx < shape.x.size() && cy >= 0 && cy < shape.y.size()) {
            const int sx = card.x + (cx < shape.x.first ? cx : card.w - shape.x.size() + cx);
            const int sy = card.y + (cy < shape.y.first ? cy : card.h - shape.y.size() + cy);
            want = static_cast<uint16_t>(0x8000 | (sy * W + sx));
          }
          const uint16_t got = out[panel_at(flipped, x, y)];
          if (got != want) { std::printf("card flipped=%d from=%d open=%d at %d,%d: %04x not %04x\n", flipped, int(grow), open, x, y, got, want); return 1; }
        }
        bool right = true;
        waits += send(compose_card(panel, card, shape, to.data(), old_page()), open % 40, sent.data(), right);
        if (!right || sent != out) { std::printf("card ring open=%d\n", open); return 1; }
        ++cards;
      }
  }
  std::printf("%ld %ld %ld %ld\n", pictures, waits, gaps, cards);
}
`,
});
if (out === null) process.exit(0);
const [pictures, waits, gaps, cards] = out.trim().split(' ').map(Number);
assert.ok(pictures > 8000 && waits > 100 && gaps > 1000 && cards > 3000, out);
console.log(`P4 slide rows: ${pictures} pictures of pages and ${cards} of cards equal the screen they stand for, also through the ring (the DMA had to wait ${waits} times)`);
