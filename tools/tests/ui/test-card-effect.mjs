// Popups and Settings open out of their middle, the head's two cards out of
// their corner, and close the same way, "wirklich nur ganz, ganz kurz" (user
// 2026-12-23). The finished card is only uncovered: nothing in it moves (b20
// left out its middle, b21 scaled it and was slow). Checked: the parts, that each of them asks for the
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
  const struct { Rect card; From from; int step_x, step_y; uint32_t picture_us; } cards[] = {
      {{240, 0, 800, 800}, From::Middle, 1, 4, 14564}, {{640, 16, 624, 576}, From::TopRight, 1, 4, 14564},
      {{16, 16, 648, 452}, From::TopLeft, 1, 4, 14564}, {{0, 0, 1280, 800}, From::Middle, 1, 4, 14564},
      {{0, 0, 480, 480}, From::Middle, 2, 1, 23655},
      {{70, 10, 400, 417}, From::TopRight, 2, 1, 23655}, {{10, 10, 382, 361}, From::TopLeft, 2, 1, 23655}};
  for (const auto& c : cards) {
    const Sizes& sizes = sizes_for(c.picture_us);
    CHECK(sizes.count >= 1 && sizes.count <= kMostSizes);
    // Really quick: the whole card is there within 48 ms of its first part.
    CHECK((sizes.count + 1) * c.picture_us <= 48000U);
    Rect last;
    for (uint32_t i = 0; i < sizes.count; ++i) {
      const Rect s = window(c.card, c.from, sizes.of16[i], c.step_x, c.step_y);
      CHECK(s.x >= c.card.x && s.y >= c.card.y && s.x + s.w <= c.card.x + c.card.w && s.y + s.h <= c.card.y + c.card.h);
      CHECK(s.w > last.w && s.h > last.h && s.w < c.card.w && s.h < c.card.h);
      CHECK((s.y - c.card.y) % c.step_y == 0 && (s.x - c.card.x) % c.step_x == 0);
      if (c.from == From::Middle) {
        // On both sides alike.
        CHECK(s.x - c.card.x == c.card.x + c.card.w - s.x - s.w && s.y - c.card.y == c.card.y + c.card.h - s.y - s.h);
      } else {
        // The corner with the time, or Home's line, is there from the first picture on.
        CHECK(s.y == c.card.y && s.h >= 100);
        CHECK(c.from == From::TopLeft ? s.x == c.card.x : s.x + s.w == c.card.x + c.card.w);
      }
      last = s;
    }
    // Its corners never cut into more than the card's own do.
    const Rounding round = rounding_of(31, last, 4);
    CHECK(round.radius == 31);
    for (int line = 0; line < 31; ++line) {
      const float down = 30.5f - line, cut = 31 - sqrtf(31 * 31 - down * down);
      CHECK(round.inset[line] <= cut && round.inset[line] > cut - 4 && round.inset[line] % 4 == 0);
    }
    const Rect all = window(c.card, c.from, 16, c.step_x, c.step_y);
    CHECK(all.x == c.card.x && all.y == c.card.y && all.w == c.card.w && all.h == c.card.h);
  }
  // One panel picture for every part, then the end, both ways.
  for (bool opening : {true, false}) for (int sizes : {1, 2}) {
    Run run;
    run.begin(opening, sizes);
    for (int i = 0; i < sizes; ++i) { CHECK(!run.done()); CHECK(run.next() == (opening ? i : sizes - 1 - i)); }
    CHECK(!run.done());
    CHECK(run.next() == (opening ? Run::kWhole : Run::kWithout) && run.done());
    CHECK(run.next() == (opening ? Run::kWhole : Run::kWithout));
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
// The frame starts at once, and only a piece beside the card waits for the copy
// of the rest: waiting before the first band took 13 ms (V2 b21).
assert.match(body(effect, 'void ask('), /lv_timer_ready\(display->refr_timer\);/);
assert.doesNotMatch(effect, /LV_EVENT_RENDER_START/);
assert.match(body(effect, 'void before_write(const lv_area_t& area) {'), /if \(!g_effect\.active \|\| g_effect\.drawn\) return;[\s\S]*own\.y \+ own\.h\) return;\s*DeviceImpl::displayCardWait\(\);/);
before(read('src/core/display/display_manager.cpp'), 'display_flush_gate::settle();', 'card_effect::before_write(*area);', 'the band before is complete');
// On the S3 the next picture already uncovers the card.
const rgb = read('src/devices/common/rgb_page_slide.cpp');
before(body(rgb, 'bool begin(const Start& start) {'), 'set_card(g_run.next());', 'g_lists.begin(', 'no picture of the old screen in between');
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
