// The head stays while a page slides, and Home comes from below (user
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
struct Piece { uintptr_t from; uint32_t bytes; bool tell, last, marked; };
long send(const RowFrame& frame, int lateness, uint16_t* out, bool& right) {
  static Piece ring[kPlaces];
  static RingFeed<kPlaces> feed;
  for (Piece& piece : ring) { if (piece.marked) { std::puts("a mark is left over"); right = false; } }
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
    Piece& piece = ring[at];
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
int main() {
  long pictures = 0, waits = 0, gaps = 0;
  std::vector<uint16_t> sent(W * H);
  std::vector<uint16_t> from(W * H), to(W * H), out(W * H);
  for (int head : {0, 16}) for (bool flipped : {false, true})
    for (int step : {4, 16, 1}) for (PageWay way : {PageWay::FromRight, PageWay::FromLeft, PageWay::FromBelow, PageWay::FromAbove}) {
      // A pixel names its page and its place on the screen.
      for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        from[panel_at(flipped, x, y)] = static_cast<uint16_t>(y * W + x);
        to[panel_at(flipped, x, y)] = static_cast<uint16_t>(0x8000 | (y * W + x));
      }
      Panel panel; panel.width = H; panel.rows = W; panel.head = head; panel.flipped = flipped;
      // step 1: pieces that may start on any pixel, their length stays 64 bit.
      panel.step = step == 1 ? 4 : step; panel.fine = step == 1;
      const int moves = step == 1 && !head ? 4 : step;
      const int length = way_length(panel, way);
      if (length != (way_is_upright(way) ? H - head : W)) { std::puts("length"); return 1; }
      for (int moved = -3; moved <= length + 3; ++moved) for (bool new_head : {false, true}) {
        const RowFrame frame = compose_rows(panel, way, moved, from.data(), to.data(), (new_head ? to : from).data());
        if (frame.count < 1 || frame.count > 3) { std::puts("count"); return 1; }
        uint8_t* at = reinterpret_cast<uint8_t*>(out.data());
        for (int row = 0; row < W; ++row) for (uint32_t i = 0; i < frame.count; ++i) {
          const Column& column = frame.columns[i];
          const uintptr_t address = column.base[row >= frame.split] + static_cast<uintptr_t>(row) * H * 2;
          // Inside one of the framebuffers, and in 64 bit steps.
          const uintptr_t a = reinterpret_cast<uintptr_t>(from.data()), b = reinterpret_cast<uintptr_t>(to.data());
          const bool in_a = address >= a && address + column.bytes <= a + W * H * 2;
          const bool in_b = address >= b && address + column.bytes <= b + W * H * 2;
          if (!(in_a || in_b)) { std::printf("outside way=%d moved=%d row=%d\n", int(way), moved, row); return 1; }
          if (column.bytes % (2 * panel.step) || (address - (in_a ? a : b)) % (step == 1 ? 2 : 8)) { std::printf("step way=%d moved=%d\n", int(way), moved); return 1; }
          std::memcpy(at, reinterpret_cast<const void*>(address), column.bytes);
          at += column.bytes;
        }
        if (at != reinterpret_cast<uint8_t*>(out.data()) + W * H * 2) { std::puts("size"); return 1; }
        int d = moved < 0 ? 0 : moved > length ? length : moved;
        if (way_is_upright(way)) d = d / moves * moves;
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
          int sx = x, sy = y; bool is_new = false;
          if (y < head) is_new = new_head;
          else if (way == PageWay::FromRight) { sx = x + d; if (sx >= W) { sx -= W; is_new = true; } }
          else if (way == PageWay::FromLeft) { sx = x - d; if (sx < 0) { sx += W; is_new = true; } }
          else if (way == PageWay::FromBelow) { sy = y + d; if (sy >= H) { sy -= H - head; is_new = true; } }
          else { sy = y - d; if (sy < head) { sy += H - head; is_new = true; } }
          const uint16_t want = static_cast<uint16_t>((is_new ? 0x8000 : 0) | (sy * W + sx));
          const uint16_t got = out[panel_at(flipped, x, y)];
          // The pages' border stands on whole steps: up to three rows beside it
          // are the empty ones between the head and the tiles.
          if (got != want && step == 1 && way_is_upright(way) && y >= head) {
            const int edge = way == PageWay::FromBelow ? H - d : head + d, shown = (got & 0x7FFF) / W;
            if (std::abs(y - edge) <= 3 && (got & 0x7FFF) % W == x && shown >= head - 3 && shown < head) { ++gaps; continue; }
          }
          if (got != want) { std::printf("head=%d flipped=%d way=%d moved=%d at %d,%d: %04x not %04x\n", head, flipped, int(way), moved, x, y, got, want); return 1; }
        }
        bool right = true;
        waits += send(frame, moved % 3 == 0 ? 0 : moved % 3 == 1 ? 12 : 40, sent.data(), right);
        if (!right || sent != out) { std::printf("ring way=%d moved=%d\n", int(way), moved); return 1; }
        ++pictures;
      }
    }
  std::printf("%ld %ld %ld\n", pictures, waits, gaps);
}
`,
});
if (out === null) process.exit(0);
const [pictures, waits, gaps] = out.trim().split(' ').map(Number);
assert.ok(pictures > 3000 && waits > 100 && gaps > 1000, out);
console.log(`P4 slide rows: ${pictures} pictures equal the screen they stand for, also through the ring (the DMA had to wait ${waits} times)`);
