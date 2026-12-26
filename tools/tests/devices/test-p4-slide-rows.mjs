// The head stays while a page slides, Home lies still under the page that is
// pushed away, so do the pages under a folder that goes off to the side, and a card grows out of its middle or its corner (user
// 2026-12-23), lying in its place from the first picture on: every picture is
// put together row by row from the two framebuffers. Checked against what the screen should show, pixel by pixel,
// for all six ways, all mountings (a panel that stands upright inside and one
// that lies as the screen does), with and without a head.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({
  label: 'P4 slide rows',
  harness: String.raw`
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "src/devices/common/p4_dsi_slide_rows.h"
using namespace p4_dsi_slide;
// The screen is W x H, the panel H x W (a small one with the V2's shape).
constexpr int W = 128, H = 80;
// Or it lies as the screen: its rows are the screen's.
bool lies = false;
int row_pixels() { return lies ? W : H; }
int rows_there() { return lies ? H : W; }
int panel_at(bool flipped, int x, int y) {
  if (lies) return flipped ? (H - 1 - y) * W + (W - 1 - x) : y * W + x;
  // display: (x, y) lies in row x at H-1-y, flipped in row W-1-x at y.
  return flipped ? (W - 1 - x) * H + y : x * H + (H - 1 - y);
}
// The DMA on its ring: takes a piece at a time with its mark, tells at the end
// of a half, waits at a piece without one. The firmware hears of it later,
// sometimes of two halves at once.
constexpr uint32_t kPlaces = 32;
struct Sent { uintptr_t from; uint32_t bytes; bool tell, last, marked; };
long in_groups = 0;
long send_in(uint32_t group, const RowFrame& frame, int lateness, uint16_t* out, bool& right) {
  static Sent ring[kPlaces];
  static RingFeed<kPlaces> feed;
  for (Sent& piece : ring) { if (piece.marked) { std::puts("a mark is left over"); right = false; } }
  const auto put = [&](uint32_t place, uintptr_t from, uint32_t bytes, bool tell, bool last) {
    if (ring[place].marked) { std::puts("written while it is sent"); right = false; }
    ring[place] = {from, bytes, tell, last, true};
  };
  const auto marked = [&](uint32_t place) { return ring[place].marked; };
  feed.frame = frame; feed.rows = rows_there(); feed.row_bytes = row_pixels() * 2;
  feed.group = group;
  feed.start(put);
  uint32_t pieces = 0;
  uint8_t* to = reinterpret_cast<uint8_t*>(out);
  uint32_t at = 0; int told = -1; long waits = 0;
  for (int steps = 0; steps < 100000; ++steps) {
    if (told >= 0 && told-- == 0) feed.refill(marked, put);
    Sent& piece = ring[at];
    if (!piece.marked) { ++waits; if (told < 0) told = 0; feed.refill(marked, put); if (!ring[at].marked) { std::puts("stuck"); right = false; return 0; } continue; }
    if (to + piece.bytes > reinterpret_cast<uint8_t*>(out) + W * H * 2) { std::puts("too much"); right = false; return 0; }
    std::memcpy(to, reinterpret_cast<const void*>(piece.from), piece.bytes); to += piece.bytes;
    ++pieces;
    if (!piece.bytes || piece.bytes % 2 || (group > 1 && piece.bytes % 8) || (group > 1 && piece.from % 8)) { std::puts("no whole words"); right = false; }
    piece.marked = false;
    if (piece.tell && told < 0) told = lateness ? std::rand() % lateness : 0;
    if (piece.last) break;
    at = (at + 1) % kPlaces;
  }
  if (to != reinterpret_cast<uint8_t*>(out) + W * H * 2) { std::puts("not a whole picture"); right = false; }
  // The panel's bridge counts to 15 and stands still where a picture ends in
  // between (chip manual 44.4.1; Waveshare 5-inch, ESP32-P4 v3.2).
  if (pieces % group) { std::printf("%u pieces\n", pieces); right = false; }
  return waits;
}
long send(const RowFrame& frame, int lateness, uint16_t* out, bool& right) {
  static std::vector<uint16_t> grouped(W * H);
  bool words = true;
  for (uint32_t b = 0; b < frame.count; ++b) for (uint32_t i = 0; i < frame.bands[b].count; ++i) {
    words = words && frame.bands[b].pieces[i].bytes % 8 == 0 && frame.bands[b].pieces[i].base % 8 == 0;
  }
  if (words) for (uint32_t group : {15U, 8U}) {
    ++in_groups;
    send_in(group, frame, lateness, grouped.data(), right);
  }
  const long waits = send_in(1, frame, lateness, out, right);
  if (words && std::memcmp(out, grouped.data(), W * H * 2)) { std::puts("another picture in groups"); right = false; }
  return waits;
}
std::vector<uint16_t> from(W * H + 8), to(W * H), out(W * H), sent(W * H);
std::vector<uint16_t> copies[4], coming_copies[4];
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
  for (int row = 0; row < rows_there(); ++row) {
    while (band < frame.count && row >= frame.bands[band].end) ++band;
    if (band >= frame.count || frame.count > RowFrame::kMostBands || frame.bands[band].count < 1 || frame.bands[band].count > 4) { std::printf("%s bands moved=%d row=%d\n", what, moved, row); return false; }
    for (uint32_t i = 0; i < frame.bands[band].count; ++i) {
      const RowPiece& piece = frame.bands[band].pieces[i];
      const uintptr_t address = piece.base + static_cast<uintptr_t>(row) * row_pixels() * 2;
      const auto inside = [&](const uint16_t* buffer, size_t pixels) {
        const uintptr_t a = reinterpret_cast<uintptr_t>(buffer);
        return address >= a && address + piece.bytes <= a + pixels * 2 && (address - a) % 8 == 0;
      };
      bool in = inside(from.data(), from.size()) || inside(to.data(), to.size());
      for (const auto& copy : copies) in = in || (!copy.empty() && inside(copy.data(), copy.size()));
      for (const auto& copy : coming_copies) in = in || (!copy.empty() && inside(copy.data(), copy.size()));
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
  for (bool lying : {false, true}) for (int head : {0, 16, 17}) for (bool flipped : {false, true}) for (int ready : {0, 2, 7}) {
    lies = lying;
    // A head of any height where it is whole rows.
    if (!lies && head == 17) continue;
    paint(flipped);
    Moving moving, coming;
    for (int k = 1; k < 4; ++k) {
      copies[k].clear();
      if (!(ready >> (k - 1) & 1)) continue;
      copies[k].assign(W * H + 8, 0);
      for (int i = -4; i < W * H + 4 - k; ++i) copies[k][4 + i] = from[4 + i + k];
      moving.at[k] = reinterpret_cast<uintptr_t>(copies[k].data() + 4);
      if (!lies) continue;
      // As the firmware makes them (make_copies()): both pages', with the
      // page's first pixel in front.
      copies[k].assign(W * H + 4, old_page()[0]);
      coming_copies[k].assign(W * H + 4, to[0]);
      for (int i = 0; i < W * H - k; ++i) { copies[k][4 + i] = old_page()[i + k]; coming_copies[k][4 + i] = to[i + k]; }
      moving.at[k] = reinterpret_cast<uintptr_t>(copies[k].data() + 4);
      coming.at[k] = reinterpret_cast<uintptr_t>(coming_copies[k].data() + 4);
    }
    for (PageWay way : {PageWay::FromRight, PageWay::FromLeft, PageWay::FromBelow, PageWay::FromAbove, PageWay::OffRight, PageWay::OffLeft}) {
      Panel panel; panel.width = row_pixels(); panel.rows = rows_there(); panel.head = head; panel.flipped = flipped; panel.lies = lies;
      const int length = way_length(panel, way);
      if (length != (way_is_upright(way) ? H - head : W)) { std::puts("length"); return 1; }
      for (int moved = -3; moved <= length + 3; ++moved) for (bool new_head : {false, true}) {
        static RowFrame frame; compose_rows(frame, panel, way, moved, old_page(), to.data(), new_head ? to.data() : old_page(), moving, coming);
        if (!read(frame, 4, "page", moved)) return 1;
        int d = moved < 0 ? 0 : moved > length ? length : moved;
        // One pixel at a time with all three copies, two with the middle one.
        if (!lies && way_is_upright(way) && d < length) d = ready == 7 ? d : ready == 2 ? d / 2 * 2 : d / 4 * 4;
        // Lying, up and down goes by single rows, to the side as the copies allow.
        if (lies && !way_is_upright(way) && d < length) d = ready == 7 ? d : ready == 2 ? d / 2 * 2 : d / 4 * 4;
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
          int sx = x, sy = y; bool is_new = false;
          if (y < head) is_new = new_head;
          else if (way == PageWay::FromRight) { sx = x + d; if (sx >= W) { sx -= W; is_new = true; } }
          else if (way == PageWay::FromLeft) { sx = x - d; if (sx < 0) { sx += W; is_new = true; } }
          else if (way == PageWay::OffRight) { sx = x - d; if (sx < 0) { sx = x; is_new = true; } }
          else if (way == PageWay::OffLeft) { sx = x + d; if (sx >= W) { sx = x; is_new = true; } }
          else if (way == PageWay::FromBelow) { sy = y + d; if (sy >= H) { sy = y; is_new = true; } }
          else { sy = y - d; if (sy < head) { sy = y; is_new = true; } }
          const uint16_t want = static_cast<uint16_t>((is_new ? 0x8000 : 0) | (sy * W + sx));
          const uint16_t got = out[panel_at(flipped, x, y)];
          if (got == want) continue;
          // Up to three rows beside the moving page's edge are empty ones.
          const int edge = way == PageWay::FromBelow ? H - d : head + d;
          if (!lies && way_is_upright(way) && is_new && std::abs(y - edge) <= 3 && !(got & 0x8000)) { ++gaps; continue; }
          // Lying, up to three columns beside the pages' border come from the
          // empty rim at the other end of a row.
          const int border = way_goes_left(way) ? W - d : d, column = (got & 0x7FFF) % W;
          if (lies && !way_is_upright(way) && std::abs(x - border) <= 3 && (column < 4 || column >= W - 4)) { ++gaps; continue; }
          std::printf("lies=%d head=%d flipped=%d ready=%d way=%d moved=%d at %d,%d: %04x not %04x\n", lies, head, flipped, ready, int(way), moved, x, y, got, want); return 1;
        }
        bool right = true;
        waits += send(frame, moved % 3 == 0 ? 0 : moved % 3 == 1 ? 12 : 40, sent.data(), right);
        if (!right || sent != out) { std::printf("ring way=%d moved=%d\n", int(way), moved); return 1; }
        ++pictures;
        // Tried out, the same pieces show a picture that both framebuffers
        // hold in its place (stand_still()).
        const RowFrame moving_frame = frame;
        static std::vector<uint16_t> was_from, was_to; was_from = from; was_to = to;
        for (int i = 0; i < W * H; ++i) from[4 + i] = to[i];
        stand_still(frame, old_page(), to.data());
        if (!read(frame, 4, "still", moved)) return 1;
        if (out != to || frame.count != moving_frame.count) { std::puts("the picture moves in a test"); return 1; }
        for (uint32_t b = 0; b < frame.count; ++b) {
          if (frame.bands[b].count != moving_frame.bands[b].count || frame.bands[b].end != moving_frame.bands[b].end) { std::puts("other bands"); return 1; }
          for (uint32_t i = 0; i < frame.bands[b].count; ++i) if (frame.bands[b].pieces[i].bytes != moving_frame.bands[b].pieces[i].bytes) { std::puts("other pieces"); return 1; }
        }
        from = was_from; to = was_to;
      }
    }
  }
  // A panel whose pieces may start on any pixel or on every second one (the S3
  // panels that are copied by the CPU, the PC) needs no copies for that.
  lies = true;
  for (int step : {1, 2, 8}) for (bool flipped : {false, true}) for (PageWay way : {PageWay::FromRight, PageWay::FromLeft, PageWay::OffRight, PageWay::OffLeft}) for (int moved = 0; moved <= W; ++moved) {
    paint(flipped);
    Panel panel; panel.width = W; panel.rows = H; panel.head = 16; panel.flipped = flipped; panel.lies = true; panel.step = step;
    static RowFrame frame; compose_rows(frame, panel, way, moved, old_page(), to.data(), old_page(), Moving());
    const int d = moved < W ? moved / step * step : W;
    for (int row = 0; row < H; ++row) {
      uint32_t band = 0; while (row >= frame.bands[band].end) ++band;
      uint8_t* at = reinterpret_cast<uint8_t*>(out.data() + row * W);
      for (uint32_t i = 0; i < frame.bands[band].count; ++i) {
        const RowPiece& piece = frame.bands[band].pieces[i];
        std::memcpy(at, reinterpret_cast<const void*>(piece.base + static_cast<uintptr_t>(row) * W * 2), piece.bytes); at += piece.bytes;
      }
    }
    for (int y = 16; y < H; ++y) for (int x = 0; x < W; ++x) {
      int sx = way_goes_left(way) ? x + d : x - d;
      const bool is_new = sx < 0 || sx >= W; if (is_new) sx = way_uncovers(way) ? x : sx + (sx < 0 ? W : -W);
      if (out[panel_at(flipped, x, y)] != static_cast<uint16_t>((is_new ? 0x8000 : 0) | (y * W + sx))) { std::printf("step=%d way=%d moved=%d at %d,%d\n", step, int(way), moved, x, y); return 1; }
    }
  }
  // Cards: the whole screen, a popup of the screen's height, one in each
  // corner. The part that is uncovered shows them in their place, the rest is
  // the screen without them.
  using namespace card_grow;
  lies = false;
  for (bool flipped : {false, true}) {
    paint(flipped);
    Panel panel; panel.width = H; panel.rows = W; panel.head = 16; panel.flipped = flipped;
    static RowFrame frame;
    for (const Rect card : {Rect{0, 0, W, H}, Rect{24, 0, 80, H}, Rect{23, 8, 81, 64}, Rect{4, 4, 61, 60}, Rect{60, 4, 64, 60}})
      for (From grow : {From::Middle, From::TopLeft, From::TopRight}) for (int of16 : {8, 10, 12, 14, 16}) for (int radius : {0, 12, 20, 40}) {
        const Rect part = window(card, grow, of16, 1, 4);
        const Rect at = panel_rect(panel, part);
        const Rounding rounding = rounding_of(radius, at, 4);
        compose_window(frame, panel, at, rounding, to.data(), old_page());
        if (!read(frame, 4, "card", of16)) return 1;
        const int r = rounding.radius;
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
          const int p = panel_at(flipped, x, y);
          const uint16_t got = out[p], under = old_page()[p], over = to[p];
          const int cx = x - part.x, cy = y - part.y;
          if (cx < 0 || cy < 0 || cx >= part.w || cy >= part.h) { if (got != under) { std::puts("beside a card"); return 1; } continue; }
          // How far beyond the corner's circle the pixel lies.
          const float dx = cx < r ? r - cx - 0.5f : cx >= part.w - r ? cx + 0.5f - (part.w - r) : 0;
          const float dy = cy < r ? r - cy - 0.5f : cy >= part.h - r ? cy + 0.5f - (part.h - r) : 0;
          const float beyond = dx > 0 && dy > 0 ? sqrtf(dx * dx + dy * dy) - r : -9;
          // Nothing of the card is missing within the circle; outside of it a
          // step of four pixels may be left.
          if (beyond < -1 ? got != over : got != over && got != under) { std::printf("corner %d %d of %d: %f\n", cx, cy, of16, beyond); return 1; }
          if (dy > 0 && dx > 0 && got == over && beyond > 5.7f) { std::printf("not round %d %d: %f\n", cx, cy, beyond); return 1; }
        }
        bool right = true;
        waits += send(frame, cards % 40, sent.data(), right);
        if (!right || sent != out) { std::puts("card ring"); return 1; }
        ++cards;
      }
    for (const uint16_t* page : {static_cast<const uint16_t*>(to.data()), old_page()}) {
      compose_whole(frame, panel, page);
      if (!read(frame, 4, "whole", 0) || std::memcmp(out.data(), page, W * H * 2)) { std::puts("whole"); return 1; }
    }
  }
  std::printf("%ld %ld %ld %ld %ld\n", pictures, waits, gaps, cards, in_groups);
}
`,
});
if (out === null) process.exit(0);
const [pictures, waits, gaps, cards, inGroups] = out.trim().split(' ').map(Number);
assert.ok(pictures > 13000 && waits > 100 && gaps > 1000 && cards === 600 && inGroups > 10000, out);
console.log(`P4 slide rows: ${pictures} pictures of pages and ${cards} of cards equal the screen they stand for, also through the ring (the DMA had to wait ${waits} times), ${inGroups} times in whole groups of pieces`);
