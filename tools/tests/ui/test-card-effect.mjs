// Popups and Settings open out of their middle, the head's two cards out of
// their corner, and close the same way, "wirklich nur ganz, ganz kurz" (user
// 2026-12-23), the whole card smaller with its text (b20 left out its middle,
// and the text came apart). Checked: the sizes themselves, that each of them asks for the
// movement once, and the orders in which a frame drawn out of sight and the
// panel's own movement hand over to each other.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const read = (file) => fs.readFileSync(new URL(`../../../${file}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const body = (source, signature) => {
  const start = source.indexOf(signature);
  assert.ok(start >= 0, `${signature} exists`);
  return source.slice(start, source.indexOf('\n}\n', start));
};
const before = (text, first, second, why) => {
  assert.ok(text.includes(first) && text.includes(second), `${first} / ${second}`);
  assert.ok(text.indexOf(first) < text.indexOf(second), why);
};

const out = compileAndRun({
  label: 'card effect',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include "src/ui/navigation/card_grow.h"
using namespace card_grow;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main() {
  // The V2's popup, status card, pages' overview and Settings, and the S3's.
  const struct { Rect card; From from; int step; bool one_way; uint32_t picture_us; } cards[] = {
      {{240, 0, 800, 800}, From::Middle, 4, false, 14564}, {{640, 64, 624, 528}, From::TopRight, 4, false, 14564},
      {{16, 64, 648, 356}, From::TopLeft, 4, false, 14564}, {{0, 0, 1280, 800}, From::Middle, 4, false, 14564},
      {{0, 0, 480, 480}, From::Middle, 1, true, 23655},
      {{70, 42, 400, 353}, From::TopRight, 1, true, 23655}, {{10, 42, 382, 297}, From::TopLeft, 1, true, 23655}};
  for (const auto& c : cards) {
    const Sizes& sizes = sizes_for(c.picture_us, c.card.w * c.card.h);
    CHECK(sizes.count >= 2 && sizes.count <= kMostSizes);
    // Really quick: the whole card is there within four of the V2's pictures.
    CHECK((sizes.count + 1) * c.picture_us <= 72000U);
    Rect last;
    for (uint32_t i = 0; i < sizes.count; ++i) {
      const int of16 = sizes.of16[i];
      const Rect s = shrunk(c.card, c.from, of16, c.step, c.one_way);
      CHECK(s.x >= c.card.x && s.y >= c.card.y && s.x + s.w <= c.card.x + c.card.w && s.y + s.h <= c.card.y + c.card.h);
      CHECK(s.w > last.w - (c.one_way ? 1 : 0) && s.h > last.h && s.h < c.card.h);
      CHECK((s.y - c.card.y) % c.step == 0 && s.h % c.step == 0);
      // Both ways alike, or only flatter.
      CHECK(c.one_way ? s.w == c.card.w : s.w == c.card.w * of16 / 16);
      if (c.from == From::Middle) {
        const int left = s.x - c.card.x, right = c.card.x + c.card.w - s.x - s.w;
        const int above = s.y - c.card.y, below = c.card.y + c.card.h - s.y - s.h;
        CHECK(right - left >= 0 && right - left <= 1 && below - above >= 0 && below - above <= 2 * c.step);
      } else {
        CHECK(s.y == c.card.y);
        CHECK(c.from == From::TopLeft ? s.x == c.card.x : s.x + s.w == c.card.x + c.card.w);
      }
      last = s;
    }
    // It starts as at least three quarters of itself: there with the first picture.
    CHECK(sizes.of16[0] >= 12);
  }
  // One panel picture for every size, then the end, both ways.
  for (bool opening : {true, false}) {
    Run run;
    run.begin(opening, 3);
    for (int i = 0; i < 3; ++i) { CHECK(!run.done()); CHECK(run.next(7) == (opening ? i : 2 - i)); }
    CHECK(run.next(7) == (opening ? Run::kWhole : Run::kWithout) && run.done());
    CHECK(run.next(7) == (opening ? Run::kWhole : Run::kWithout));
    // A size that is not made yet is waited for, never left out.
    run.begin(opening, 3);
    const int first = opening ? 0 : 2;
    CHECK(run.next(0) == (opening ? Run::kWithout : Run::kWhole));
    CHECK(run.next(1U << first) == first && run.next(1U << first) == first && run.next(7) == 1);
    // One that cannot be made: the end at once.
    run.jump();
    CHECK(run.next(0) == (opening ? Run::kWhole : Run::kWithout) && run.done());
  }
  std::puts("ok");
}
`,
});
if (out !== null) assert.equal(out.trim(), 'ok', out);

// Each opens and closes with it, and only for real: not when one popup takes
// another one's place, when the status card changes its tab, over the
// screensaver, or while the popups are built at the start.
const shell = read('src/ui/popups/popup_shell.cpp');
assert.match(shell, /if \(!was_open && moves\(\)\) card_effect::opening\(shell\.frame, card_grow::From::Middle\);/);
assert.match(shell, /if \(!g_replacing && moves\(\)\) card_effect::closing\(shell\.frame, card_grow::From::Middle\);/);
assert.match(shell, /g_replacing = true;\s*if \(dismiss_previous\) dismiss_previous\(\);\s*g_replacing = false;/);
assert.match(body(shell, 'bool moves() {'), /!g_screensaver_open/);
const status = read('src/ui/status/status_menu.cpp');
assert.match(status, /if \(!was_open\) \{\s*card_effect::opening\(g_state\.card, card_grow::From::TopRight\);/);
before(body(status, 'void close() {'), 'card_effect::closing(g_state.card', 'teardown();', 'while the card still is there');
const pages = read('src/ui/tabs/tiles/page_preview.cpp');
before(body(pages, 'void close() {'), 'card_effect::closing(g_state.card, card_grow::From::TopLeft);', 'lv_obj_delete(', 'while the card still is there');
assert.match(pages, /card_effect::opening\(card, card_grow::From::TopLeft\);/);
const manager = read('src/ui/ui_manager.cpp');
const tab = body(manager, 'void UIManager::switchToTab(uint8_t index) {');
assert.match(tab, /card_effect::opening\(whole_screen\(\), 0, tile_radius::kDefault, card_grow::From::Middle\);[\s\S]*?lv_refr_now\(disp\);/);
assert.match(tab, /if \(from_settings\) card_effect::closing\(whole_screen\(\), 0, tile_radius::kDefault, card_grow::From::Middle\);\s*if \(disp\) \{\s*lv_refr_now\(disp\);/);
before(body(manager, 'bool UIManager::startSlide('), 'card_effect::finish();', 'page_slide::begin(', 'a page never waits for a card');

const effect = read('src/ui/navigation/card_effect.cpp');
// Taken up when LVGL starts the frame: one that is opened and closed again
// before (popups that are only prepared) moves nothing.
assert.match(effect, /\[\]\(lv_event_t\*\) \{ take_up\(\); \}, LV_EVENT_REFR_START/);
assert.match(body(effect, 'void ask('), /if \(same && \(opening \? g_request\.closed : g_request\.open\)\) \{\s*g_request = Request\{\};\s*return;/);
assert.match(effect, /if \(page_slide::active\(\)\) return;\s*finish\(\);\s*if \(!DeviceImpl::displayCardReady\(\)\) return;/);
// The last piece of the frame is in the framebuffer, then the panel moves.
assert.match(read('src/core/display/display_manager.cpp'), /if \(lv_display_flush_is_last\(lv_disp\)\) card_effect::drawn\(\);/);
// Ended before it was drawn (the screensaver came), nothing unfinished shows.
for (const [file, signature] of [['src/devices/common/p4_dsi_camera_presenter.cpp', 'void Presenter::endSlide(bool forward) {'],
  ['src/devices/guition_esp32_4848s040/device_guition_esp32_4848s040.cpp', '  void endSlide(bool forward) {']]) {
  const source = read(file);
  const start = source.indexOf(signature);
  assert.ok(start >= 0, file);
  const end = source.slice(start, start + 1400);
  assert.match(end, /const bool never_drawn = card_\.(is_card && !card_drawn_|active && !card_\.drawn);/, file);
  before(end, 'if (never_drawn) {', file.includes('common') ? 'showHiddenUi();' : 'esp_lcd_panel_draw_bitmap(', file);
}
console.log('card effect: shapes, movement and every caller');
