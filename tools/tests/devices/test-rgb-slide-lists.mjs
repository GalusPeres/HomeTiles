// The Guition S3's page slide (user 2026-12-23: the trick of the V2 was never
// tried there). The panel gets its picture from an endless list of pieces; a
// picture that is one word too long or too short stays shifted. So the test
// sends whole pictures through the lists, piece by piece, and changes them at
// any moment the firmware may.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

// The S31's DMA wants its descriptors on eight bytes and whole 64 bit words
// (four pixels), the S3's whole 32 bit words.
const chips = ['ESP32S3', 'ESP32S31'].map((chip) => compileAndRun({
  label: `RGB slide lists ${chip}`,
  files: {'sdkconfig.h': `#pragma once\n#define CONFIG_IDF_TARGET_${chip} 1\n`},
  harness: String.raw`
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include "src/devices/common/rgb_slide_lists.h"
using namespace rgb_slide;
constexpr int W = 96, H = 64;
constexpr uint32_t kBytes = W * H * 2;
using Frame = std::vector<uint16_t>;
int at(bool flipped, int x, int y) { return flipped ? (H - 1 - y) * W + (W - 1 - x) : y * W + x; }
void paint(Frame& frame, bool flipped, int page) {
  for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) frame[at(flipped, x, y)] = uint16_t(page << 13 | (y * W + x));
}
// What the screen shows of a picture.
uint16_t wanted(const Panel& p, PageWay way, int moved, int x, int y, int from, int to, int head_page) {
  const int length = way_length(p, way);
  int d = moved < 0 ? 0 : moved > length ? length : moved;
  if (!way_is_upright(way)) d = d / kStep * kStep;  // up and down by one row
  int sx = x, sy = y, page = from;
  if (y < p.head) page = head_page;
  else if (way == PageWay::FromRight) { sx = x + d; if (sx >= W) { sx -= W; page = to; } }
  else if (way == PageWay::FromLeft) { sx = x - d; if (sx < 0) { sx += W; page = to; } }
  else if (way == PageWay::OffRight) { sx = x - d; if (sx < 0) { sx = x; page = to; } }
  else if (way == PageWay::OffLeft) { sx = x + d; if (sx >= W) { sx = x; page = to; } }
  else if (way == PageWay::FromBelow) { sy = y + d; if (sy >= H) { sy = y; page = to; } }
  else { sy = y - d; if (sy < p.head) { sy = y; page = to; } }
  return uint16_t(page << 13 | (sy * W + sx));
}
int fail(const char* what, long a = 0, long b = 0) { std::printf("%s %ld %ld\n", what, a, b); return 1; }

int still() {
  Frame a(W * H), b(W * H), out(W * H);
  long pictures = 0;
  for (int head : {0, 13}) for (bool flipped : {false, true}) {
    paint(a, flipped, 1); paint(b, flipped, 2);
    Panel p; p.width = W; p.rows = H; p.head = head; p.flipped = flipped;
    for (PageWay way : {PageWay::FromRight, PageWay::FromLeft, PageWay::FromBelow, PageWay::FromAbove, PageWay::OffRight, PageWay::OffLeft})
      for (int moved = -2; moved <= way_length(p, way) + 2; ++moved) for (bool new_head : {false, true}) {
        Picture picture; picture.way = way; picture.moved = moved;
        picture.from = reinterpret_cast<uint8_t*>(a.data()); picture.to = reinterpret_cast<uint8_t*>(b.data());
        picture.head = new_head ? picture.to : picture.from;
        uint8_t* to = reinterpret_cast<uint8_t*>(out.data()); uint32_t total = 0, count = 0; bool ok = true;
        pieces(p, picture, [&](const uint8_t* from, uint32_t bytes) {
          const bool in = (from >= picture.from && from + bytes <= picture.from + kBytes) || (from >= picture.to && from + bytes <= picture.to + kBytes);
          if (!in || bytes > kLongestPiece || bytes % (2 * kStep) || (from - (from < picture.to || from >= picture.to + kBytes ? picture.from : picture.to)) % (2 * kStep) || total + bytes > kBytes) { ok = false; return; }
          std::memcpy(to + total, from, bytes); total += bytes; ++count;
        });
        if (!ok || total != kBytes || count > most_items(H)) return fail("pieces", total, count);
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x)
          if (out[at(flipped, x, y)] != wanted(p, way, moved, x, y, 1, 2, new_head ? 2 : 1)) return fail("pixel", moved, y * W + x);
        ++pictures;
      }
    // Cards: the whole screen, and one in each upper corner of it. The part that
    // is uncovered shows them in their place. Beside a card both screens are the
    // same, as on the panel.
    using namespace card_grow;
    for (const auto& [card, grow] : {std::pair<Rect, From>{{0, 0, W, H}, From::Middle}, {{4, 3, 60, 40}, From::TopLeft}, {{32, 3, 60, 40}, From::TopRight}}) {
      Frame with = a;
      for (int y = card.y; y < card.y + card.h; ++y) for (int x = card.x; x < card.x + card.w; ++x) with[at(flipped, x, y)] = b[at(flipped, x, y)];
      for (int of16 : {8, 10, 12, 14, 16}) for (int radius : {0, 9, 16}) {
        Picture picture; picture.is_card = true; picture.grow = grow;
        picture.from = reinterpret_cast<uint8_t*>(a.data()); picture.to = reinterpret_cast<uint8_t*>(with.data());
        picture.at = window(card, grow, of16, kStep, 1);
        picture.rounding = rounding_of(radius, picture.at, kStep);
        uint8_t* to = reinterpret_cast<uint8_t*>(out.data()); uint32_t total = 0, count = 0; bool ok = true;
        pieces(p, picture, [&](const uint8_t* from, uint32_t bytes) {
          const bool in = (from >= picture.from && from + bytes <= picture.from + kBytes) || (from >= picture.to && from + bytes <= picture.to + kBytes);
          if (!in || bytes > kLongestPiece || bytes % (2 * kStep) || (from - (from < picture.to || from >= picture.to + kBytes ? picture.from : picture.to)) % (2 * kStep) || total + bytes > kBytes) { ok = false; return; }
          std::memcpy(to + total, from, bytes); total += bytes; ++count;
        });
        if (!ok || total != kBytes || count > most_items(H)) return fail("card pieces", total, count);
        const Rect& part = picture.at;
        const int r = picture.rounding.radius;
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x) {
          const uint16_t got = out[at(flipped, x, y)], under = a[at(flipped, x, y)], over = with[at(flipped, x, y)];
          const int cx = x - part.x, cy = y - part.y;
          if (cx < 1 - kStep || cy < 0 || cx > part.w + kStep - 2 || cy >= part.h) { if (got != under) return fail("beside a card", of16, y * W + x); continue; }
          const float dx = cx < r ? r - cx - 0.5f : cx >= part.w - r ? cx + 0.5f - (part.w - r) : 0;
          const float dy = cy < r ? r - cy - 0.5f : cy >= part.h - r ? cy + 0.5f - (part.h - r) : 0;
          const float beyond = dx > 0 && dy > 0 ? sqrtf(dx * dx + dy * dy) - r : -9;
          if (cx >= 0 && cx < part.w && beyond < -1 ? got != over : got != over && got != under) return fail("card pixel", of16, y * W + x);
        }
        ++pictures;
      }
    }
  }
  std::printf("%ld ", pictures);
  return 0;
}

// The driver: a list for each framebuffer, both ending at the one on show.
struct Driver {
  Frame fb[2] = {Frame(W * H), Frame(W * H)};
  std::vector<Item> list[2];
  Driver() {
    for (int i = 0; i < 2; ++i) {
      const uint32_t piece = 1024, n = (kBytes + piece - 1) / piece;
      list[i].resize(n);
      for (uint32_t k = 0; k < n; ++k) {
        const uint32_t bytes = k + 1 == n ? kBytes - k * piece : piece;
        list[i][k].control = control(bytes, k + 1 == n);
        list[i][k].buffer = bytes_at(i) + k * piece;
        list[i][k].next = &list[i][k + 1 == n ? 0 : k + 1];
      }
    }
    show(0);
  }
  const uint8_t* bytes_at(int i) { return reinterpret_cast<const uint8_t*>(fb[i].data()); }
  void show(int i) { for (auto& l : list) l.back().next = &list[i][0]; }
};

// The DMA: takes a whole descriptor at a time, its next one with it.
struct Dma {
  Item now; Item* at;
  std::vector<uint8_t> picture; std::vector<uint8_t> last; long pictures = 0; bool broken = false;
  explicit Dma(Item* first) : now(*first), at(first) {}
  // One piece; true at the end of a picture.
  bool step() {
    picture.insert(picture.end(), now.buffer, now.buffer + bytes_of(now));
    const bool end = now.control & kEnd;
    if (end) { broken = broken || picture.size() != kBytes; last.swap(picture); picture.clear(); ++pictures; }
    at = now.next; now.control = at->control; now.buffer = at->buffer; now.next = at->next;
    return end;
  }
};

int stream() {
  std::srand(7);
  const auto valid = [](const Item* item) { return item != nullptr; };
  long slides = 0, changed = 0;
  for (bool flipped : {false, true}) for (int head : {0, 12}) {
    Driver driver; paint(driver.fb[0], flipped, 1); paint(driver.fb[1], flipped, 2);
    std::vector<Item> a(most_items(H)), b(most_items(H)); Lists lists; lists.use(a.data(), b.data(), most_items(H));
    Panel p; p.width = W; p.rows = H; p.head = head; p.flipped = flipped;
    Dma dma(&driver.list[0][0]);
    int shown = 0;
    for (int round = 0; round < 400; ++round) {
      for (int k = std::rand() % 40; k > 0; --k) dma.step();
      const int other = 1 - shown;
      Loop loop;
      if (!find_loop(dma.at, driver.bytes_at(shown), kBytes, valid, loop)) return fail("loop", round);
      if (loop.head != &driver.list[shown][0] || loop.tail != &driver.list[shown].back()) return fail("wrong loop", round);
      Picture picture; picture.way = static_cast<PageWay>(std::rand() % 4);
      picture.from = driver.bytes_at(shown); picture.to = driver.bytes_at(other); picture.head = picture.from;
      const auto shows = [&](int moved, int head_page) {
        const auto* px = reinterpret_cast<const uint16_t*>(dma.last.data());
        for (int y = 0; y < H; ++y) for (int x = 0; x < W; ++x)
          if (px[at(flipped, x, y)] != wanted(p, picture.way, moved, x, y, shown + 1, other + 1, head_page)) return false;
        return true;
      };
      lists.begin(loop, dma.at, p, picture);
      ++slides;
      const int length = way_length(p, picture.way);
      const int frames = std::rand() % 8;
      int place = 0, before = 0;
      for (int f = 0; f < frames; ++f) {
        while (!dma.step()) {}
        // Somewhere in the picture that runs, not near its end.
        // (The firmware keeps 3 ms away from it: rgb_page_slide.cpp.)
        for (int k = std::rand() % 6; k > 0 && !(dma.now.next->control & kEnd); --k) dma.step();
        if (std::rand() % 5 == 0) continue;  // too late for this one
        const int now = std::rand() % (length + 1);
        picture.moved = now; picture.head = now * 2 > length ? picture.to : picture.from;
        lists.prepare(dma.at, p, picture);
        while (!dma.step()) {}
        // The picture after this one shows it.
        while (!dma.step()) {}
        if (!shows(now, now * 2 > length ? other + 1 : shown + 1)) return fail("shown", round, now);
        before = place; place = now; ++changed;
      }
      (void)before;
      for (int k = std::rand() % 6; k > 0; --k) dma.step();
      const bool forward = std::rand() % 3 != 0;
      if (forward) driver.show(other); else lists.restore();
      lists.finish(lists.driver_next());
      if (forward) shown = other;
      if (std::rand() % 2) {
        for (int k = 0; k < 3; ++k) while (!dma.step()) {}
        const auto* px = reinterpret_cast<const uint16_t*>(dma.last.data());
        for (int i = 0; i < W * H; ++i) if (px[i] != driver.fb[shown][i]) return fail("after", round, i);
        if (lists.index_of(dma.at) >= 0) return fail("still ours", round);
      }
      if (dma.broken) return fail("length", round);
    }
  }
  std::printf("%ld %ld\n", slides, changed);
  return 0;
}
int main() { return still() || stream(); }
`,
}));
if (chips.includes(null)) process.exit(0);
for (const [i, out] of chips.entries()) {
  const [pictures, slides, changed] = out.trim().split(/\s+/).map(Number);
  assert.ok(pictures > 2000 && slides === 1600 && changed > 2000, out);
  console.log(`RGB slide lists ${['S3', 'S31'][i]}: ${pictures} pictures right, ${slides} slides with ${changed} changed pictures through one stream`);
}

// The Guition S3 around them.
const read = (file) => fs.readFileSync(new URL(`../../../${file}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const body = (source, signature) => {
  const start = source.indexOf(signature);
  assert.ok(start >= 0, `${signature} exists`);
  return source.slice(start, source.indexOf('\n}\n', start));
};
const slide = read('src/devices/common/rgb_page_slide.cpp');
// Without sdkconfig.h the chip has no name yet and the whole file is empty.
assert.match(read('src/devices/common/rgb_page_slide.h'), /#include <sdkconfig\.h>[\s\S]*CONFIG_IDF_TARGET_ESP32S3/);
// The lists lie in internal memory, and nothing changes while the DMA already
// reads where a list leads.
assert.match(body(slide, 'bool init(const Config& config, uint8_t shown) {'), /heap_caps_aligned_alloc\(alignof\(rgb_slide::Item\), places \* sizeof\(rgb_slide::Item\), MALLOC_CAP_INTERNAL \| MALLOC_CAP_DMA\)/);
assert.match(body(slide, 'void task(void*) {'), /if \(g_active && since_us\(g_frame_us\) < g_config\.period_us - kHandsOffUs\) prepare\(\);/);
assert.ok(body(slide, 'void wait_past_the_end() {').includes('if (since_us(g_frame_us) < g_config.period_us - kHandsOffUs) break;'));
for (const start of ['bool begin(const Start& start) {', 'bool begin_list(const ListStart& start) {']) {
  const begin = body(slide, start);
  const past = begin.indexOf('wait_past_the_end();');
  assert.ok(past > 0 && past < begin.indexOf('find_loop(current()'), 'past the end it is clear where the DMA is');
}
assert.doesNotMatch(body(slide, 'bool IRAM_ATTR frame_done() {'), /Serial|heap_caps|xSemaphore|g_lists/);
const device = read('src/devices/common/rgb_sliding_display.h');
const end = device.slice(device.indexOf('void endSlide(bool forward) {'), device.indexOf('bool sliding() const', device.indexOf('void endSlide(bool forward) {')));
assert.ok(end.indexOf('esp_lcd_panel_draw_bitmap(') < end.indexOf('rgb_page_slide::end(forward);'), 'the driver knows the new framebuffer first');
// A flash write, the update check and the screensaver end a slide before they
// touch the stream.
assert.match(device, /void stopStream\(\) \{\s*endSlide\(true\);\s*watch_\.stop\(\);/);
assert.match(device, /if \(atomic_pending_ \|\| storage_transition_ \|\| sliding_\) return;/);
assert.match(device, /slide_off_ = true;/);
console.log('RGB page slide: ok');
