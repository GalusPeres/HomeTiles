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
int main() {
  long pictures = 0;
  std::vector<uint16_t> from(W * H), to(W * H), out(W * H);
  for (int head : {0, 16}) for (bool flipped : {false, true})
    for (PageWay way : {PageWay::FromRight, PageWay::FromLeft, PageWay::FromBelow, PageWay::FromAbove}) {
      // A pixel names its page and its place on the screen.
      for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
        from[panel_at(flipped, x, y)] = static_cast<uint16_t>(y * W + x);
        to[panel_at(flipped, x, y)] = static_cast<uint16_t>(0x8000 | (y * W + x));
      }
      Panel panel; panel.width = H; panel.rows = W; panel.head = head; panel.flipped = flipped;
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
          if (column.bytes % 8 || (address - (in_a ? a : b)) % 8) { std::printf("step way=%d moved=%d\n", int(way), moved); return 1; }
          std::memcpy(at, reinterpret_cast<const void*>(address), column.bytes);
          at += column.bytes;
        }
        if (at != reinterpret_cast<uint8_t*>(out.data()) + W * H * 2) { std::puts("size"); return 1; }
        int d = moved < 0 ? 0 : moved > length ? length : moved;
        if (way_is_upright(way)) d = d / 4 * 4;
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
          int sx = x, sy = y; bool is_new = false;
          if (y < head) is_new = new_head;
          else if (way == PageWay::FromRight) { sx = x + d; if (sx >= W) { sx -= W; is_new = true; } }
          else if (way == PageWay::FromLeft) { sx = x - d; if (sx < 0) { sx += W; is_new = true; } }
          else if (way == PageWay::FromBelow) { sy = y + d; if (sy >= H) { sy -= H - head; is_new = true; } }
          else { sy = y - d; if (sy < head) { sy += H - head; is_new = true; } }
          const uint16_t want = static_cast<uint16_t>((is_new ? 0x8000 : 0) | (sy * W + sx));
          const uint16_t got = out[panel_at(flipped, x, y)];
          if (got != want) { std::printf("head=%d flipped=%d way=%d moved=%d at %d,%d: %04x not %04x\n", head, flipped, int(way), moved, x, y, got, want); return 1; }
        }
        ++pictures;
      }
    }
  std::printf("%ld\n", pictures);
}
`,
});
if (out === null) process.exit(0);
assert.ok(Number(out) > 3000, out);
console.log(`P4 slide rows: ${out.trim()} pictures equal the screen they stand for`);
