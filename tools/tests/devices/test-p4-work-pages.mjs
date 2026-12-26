// A slide on a panel whose bridge takes a few large pieces only (ESP32-P4 v3.x,
// Waveshare 5-inch, 2026-12-26: "Kopf wandert mit" is not acceptable): the
// pictures are put together in two work pages by turns (p4_work_pages.h), and
// only what is not in its place yet is copied. Every picture that the panel's
// DMA would read there has to be the one the bands describe, whatever way the
// page goes, also when the finger turns round, when the head changes in the
// middle and when the new page is drawn while it already comes in.
import assert from 'node:assert/strict';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

// While a test build has the maintainer's panels go this way it is all of them:
// each is built with a beta define of its own, and b5 asked for one of them, so
// the V2 kept the old way (2026-12-26).
const version = readRepoFile('src', 'core', 'firmware', 'firmware_version.h');
const switched = version.match(/#if ([^\n]*)\n#define HOMETILES_SLIDE_WORK_PAGES 1\n#endif/);
assert.equal(/HOMETILES_SLIDE_WORK_PAGES/.test(version), !!switched);
if (switched) {
  assert.equal(switched[1], 'defined(HOMETILES_BETA_BUILD)');
  const beta = version.match(/#if ((?:[^\n]*\\\n)*[^\n]*)\n#define HOMETILES_BETA_BUILD 1/)[1];
  for (const define of ['HOMETILES_TEST_BETA', 'HOMETILES_CAMERA_BETA', 'HOMETILES_ISSUE38_BETA']) assert.ok(beta.includes(define), define);
  assert.ok(version.indexOf('#define HOMETILES_BETA_BUILD') < version.indexOf('#define HOMETILES_SLIDE_WORK_PAGES'));
}

const out = compileAndRun({
  label: 'P4 work pages',
  harness: String.raw`
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>
#include "src/devices/common/p4_work_pages.h"
using namespace p4_work_pages;
using namespace p4_dsi_slide;
static int fail(const char* what, int a = 0, int b = 0, int c = 0, int d = 0) { std::printf("FAILED: %s (%d %d %d %d)\n", what, a, b, c, d); std::exit(1); }

struct Screen { int w, h; bool lies; const char* name; };  // the panel's rows and pixels
static std::mt19937 dice(11);

int main() {
  static Parts picture, spare, rest;
  static Plan plan;
  static RowFrame frame;
  long pictures = 0;
  // A small one of each kind for the pixels, the real ones for the cost.
  const Screen screens[] = {{128, 160, false, "small upright"}, {160, 96, true, "small lying"}, {88, 88, true, "small square"},
                            {720, 1280, false, "Waveshare 5"}, {800, 1280, false, "Guition V3"}, {720, 720, true, "Waveshare 4B"}, {1024, 600, true, "JC1060 V3"}};
  for (const Screen& s : screens) {
    const Shape shape{s.w, s.h};
    const bool small = s.w < 200;
    const size_t pixels = static_cast<size_t>(s.w) * s.h;
    std::vector<uint16_t> old_page(pixels), new_page(pixels), work[2];
    for (auto& page : work) page.assign(shape.bytes() / 2, 0xDEAD);
    for (int flipped = 0; flipped < 2; ++flipped) for (int w = 0; w < 6; ++w) for (int with_head = 0; with_head < 2; ++with_head) {
      const PageWay way = static_cast<PageWay>(w);
      Panel panel;
      panel.width = s.w; panel.rows = s.h; panel.lies = s.lies; panel.flipped = flipped != 0; panel.step = 1;
      panel.head = with_head ? (s.lies ? s.h : s.w) / 8 / 4 * 4 : 0;
      const int length = way_length(panel, way);
      long copied = 0; int moved_pictures = 0, most = 0;
      for (int run = 0; run < (small ? 14 : 1); ++run) {
        for (size_t i = 0; i < pixels; ++i) { old_page[i] = static_cast<uint16_t>(dice() & 0x7FFF); new_page[i] = 0x8000; }
        WorkPage holds[2];
        holds[0].begin(); holds[1].begin();
        int d = 0, was = 0, speed = small ? 5 : 26; bool open = false; int opened_at = -1;
        // Along the rows the pictures are where their work page can have them.
        const bool placed = way_is_upright(way) != s.lies && run % 4 != 3;
        for (int n = 0; n < (small ? 60 : 56); ++n) {
          // The finger pulls, turns round and lets go; until the page is drawn
          // only its first pixels come in.
          if (n == 5) {
            for (auto& p : new_page) p = static_cast<uint16_t>(0x8000 | (dice() & 0x7FFF));
            open = true; opened_at = n;
            holds[0].changed(1); holds[1].changed(1);
          }
          if (small) { if (dice() % 9 == 0) speed = static_cast<int>(dice() % 23) - 9; }
          else speed = n < 40 ? 26 : 90;
          d = std::clamp(d + speed, 0, open ? length : std::min(length, 16));
          if (n >= (small ? 57 : 53)) d = run % 2 ? 0 : length;
          const int wanted = d;
          if (placed) {
            d = place_in(n & 1, wanted, was, length);
            if (wanted >= was ? d < was || d > wanted : d > was || d < wanted) fail("a place beyond the finger's", wanted, was, d);
            if (std::abs(d - wanted) > 3) fail("too far behind", wanted, was, d);
            if (n == (small ? 59 : 55) && d != wanted) fail("not at the end", wanted, was, d);
            was = d;
          }
          const bool new_head = open && d * 2 > length;
          compose_rows(frame, panel, way, d, old_page.data(), new_page.data(), new_head ? new_page.data() : old_page.data(), Moving());
          if (!parts_of(frame, shape, old_page.data(), new_page.data(), picture)) fail("parts", w, flipped, with_head, d);
          const int k = n & 1;
          if (!holds[k].plan(shape, picture, plan, spare, rest)) fail("plan", w, flipped, with_head, d);
          if (plan.count > kMostCopies) fail("copies", plan.count);
          uint16_t* memory = work[k].data();
          int here = 0;
          for (uint32_t c = 0; c < plan.count; ++c) {
            const Part& part = plan.copies[c];
            if (part.x < 0 || part.y < 0 || part.x + part.w > s.w || part.y + part.h > shape.all_rows()) fail("a copy beyond the work page", part.x, part.y, part.w, part.h);
            if (part.from_x < 0 || part.from_y < 0 || part.from_x + part.w > s.w || part.from_y + part.h > s.h) fail("a copy from beyond its page", part.from_x, part.from_y, part.w, part.h);
            const uint16_t* from = part.page ? new_page.data() : old_page.data();
            for (int y = 0; y < part.h; ++y) std::memcpy(memory + (part.y + y) * s.w + part.x, from + (part.from_y + y) * s.w + part.from_x, part.w * 2);
            here += part.w * part.h;
          }
          holds[k].done(shape, picture, plan.layout);
          if (n > opened_at + 2 && open) { copied += here; ++moved_pictures; most = std::max(most, here); }
          // What the panel's DMA reads.
          uint32_t bytes = 0;
          if (plan.piece_count < 1 || plan.piece_count > 2) fail("pieces", plan.piece_count);
          static std::vector<uint16_t> shown; shown.resize(pixels);
          for (uint32_t p = 0; p < plan.piece_count; ++p) {
            const Piece& piece = plan.pieces[p];
            if (piece.at % 8 || piece.bytes % 8 || !piece.bytes || piece.at + piece.bytes > shape.bytes()) fail("a piece", piece.at, piece.bytes, shape.bytes(), p);
            if (p + 1 < plan.piece_count && piece.bytes % kBurst) fail("a piece that ends within a request", piece.bytes);
            if (bytes + piece.bytes > pixels * 2) fail("more than a picture");
            std::memcpy(reinterpret_cast<uint8_t*>(shown.data()) + bytes, reinterpret_cast<uint8_t*>(memory) + piece.at, piece.bytes);
            bytes += piece.bytes;
          }
          if (bytes != pixels * 2) fail("not a whole picture", bytes);
          d = wanted;
          // What it should be: the bands themselves.
          uint32_t band = 0; size_t at = 0;
          for (int row = 0; row < s.h; ++row) {
            while (row >= frame.bands[band].end) ++band;
            for (uint32_t i = 0; i < frame.bands[band].count; ++i) {
              const RowPiece& piece = frame.bands[band].pieces[i];
              if (std::memcmp(shown.data() + at, reinterpret_cast<const uint8_t*>(piece.base + static_cast<uintptr_t>(row) * s.w * 2), piece.bytes)) fail("another picture", w, flipped, with_head, d);
              at += piece.bytes / 2;
            }
          }
          ++pictures;
        }
      }
      if (!small && !flipped && with_head) std::printf("%s way %d: %ld of %ld thousand pixels a picture, at most %d\n", s.name, w, copied / moved_pictures / 1000, static_cast<long>(pixels / 1000), most / 1000);
    }
    // Cards that grow and shrink over a page.
    if (small) for (int run = 0; run < 60; ++run) {
      for (size_t i = 0; i < pixels; ++i) { old_page[i] = static_cast<uint16_t>(dice() & 0x7FFF); new_page[i] = static_cast<uint16_t>(0x8000 | (dice() & 0x7FFF)); }
      Panel panel; panel.width = s.w; panel.rows = s.h; panel.lies = s.lies; panel.flipped = run & 1; panel.step = 4;
      WorkPage holds[2]; holds[0].begin(); holds[1].begin();
      for (int n = 0; n < 12; ++n) {
        const int grow = std::min(n, 11 - n) + 1;
        card_grow::Rect at{s.w / 2 / 4 * 4 - grow * 4, s.h / 2 / 4 * 4 - grow * 4, grow * 8, grow * 8};
        if (at.x < 0 || at.y < 0 || at.x + at.w > s.w || at.y + at.h > s.h) continue;
        const card_grow::Rounding rounding = card_grow::rounding_of(run % 3 * 8, at, 4);
        if (n == 0 || n == 11) compose_whole(frame, panel, n ? new_page.data() : old_page.data());
        else compose_window(frame, panel, at, rounding, new_page.data(), old_page.data());
        if (!parts_of(frame, shape, old_page.data(), new_page.data(), picture)) fail("card parts", n);
        const int k = n & 1;
        if (!holds[k].plan(shape, picture, plan, spare, rest)) fail("card plan", n);
        uint16_t* memory = work[k].data();
        for (uint32_t c = 0; c < plan.count; ++c) {
          const Part& part = plan.copies[c];
          const uint16_t* from = part.page ? new_page.data() : old_page.data();
          for (int y = 0; y < part.h; ++y) std::memcpy(memory + (part.y + y) * s.w + part.x, from + (part.from_y + y) * s.w + part.from_x, part.w * 2);
        }
        holds[k].done(shape, picture, plan.layout);
        uint32_t band = 0; size_t at_byte = plan.pieces[0].at;
        if (plan.piece_count != 1) fail("a card in two pieces");
        const uint8_t* shown = reinterpret_cast<const uint8_t*>(memory) + at_byte;
        for (int row = 0; row < s.h; ++row) {
          while (row >= frame.bands[band].end) ++band;
          for (uint32_t i = 0; i < frame.bands[band].count; ++i) {
            const RowPiece& piece = frame.bands[band].pieces[i];
            if (std::memcmp(shown, reinterpret_cast<const uint8_t*>(piece.base + static_cast<uintptr_t>(row) * s.w * 2), piece.bytes)) fail("another card", run, n, row, i);
            shown += piece.bytes;
          }
        }
        ++pictures;
      }
    }
  }
  std::printf("ok %ld\n", pictures);
}
`,
});
if (out === null) process.exit(0);
const lines = out.trim().split('\n');
if (process.env.LOOK) console.log(lines.slice(0, -1).join('\n'));
const [word, pictures] = lines.at(-1).trim().split(' ');
assert.equal(word, 'ok', out);
assert.ok(Number(pictures) > 20000);
console.log(`P4 work pages: ${pictures} pictures equal the ones they stand for, read in one or two pieces`);
