// Popups and Settings open out of their middle, the head's two cards out of
// their corner, and close the same way, "wirklich nur ganz, ganz kurz" (user
// 2026-12-23). Checked: the shapes themselves, that each of them asks for the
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
#include "src/ui/navigation/page_slide_motion.h"
using namespace card_grow;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
int main() {
  // The V2's popup, status card and pages' overview, and the S3's.
  const struct { Rect card; From from; int step_x, step_y; bool one_way; } cards[] = {
      {{240, 0, 800, 800}, From::Middle, 1, 4, false}, {{640, 16, 624, 624}, From::TopRight, 1, 4, false},
      {{16, 16, 648, 448}, From::TopLeft, 1, 4, false}, {{0, 0, 480, 480}, From::Middle, 2, 1, true},
      {{70, 10, 400, 420}, From::TopRight, 2, 1, true}, {{10, 10, 382, 362}, From::TopLeft, 2, 1, true}};
  for (const auto& c : cards) {
    Shape last;
    for (int open = 0; open <= kOpen; ++open) {
      const Shape s = shape(c.card, c.from, open, c.step_x, c.step_y, c.one_way);
      const Span spans[2] = {s.x, s.y}, olds[2] = {last.x, last.y};
      const int at[2] = {c.card.x, c.card.y}, size[2] = {c.card.w, c.card.h}, step[2] = {c.step_x, c.step_y};
      for (int k = 0; k < 2; ++k) {
        CHECK(spans[k].at >= at[k] && spans[k].at + spans[k].size() <= at[k] + size[k]);
        // Grows, never shrinks on the way.
        CHECK(open == 0 || spans[k].size() >= olds[k].size());
        CHECK(open == kOpen || ((spans[k].at - at[k]) % step[k] == 0 && spans[k].first % step[k] == 0));
        if (open == kOpen) CHECK(spans[k].at == at[k] && spans[k].size() == size[k]);
      }
      // Out of the middle on both sides alike; a corner stays where it is.
      if (c.from == From::Middle) {
        const int left = s.x.at - c.card.x, right = c.card.x + c.card.w - s.x.at - s.x.size();
        CHECK(right - left >= 0 && right - left <= 2 * c.step_x);
      } else {
        CHECK(s.y.at == c.card.y);
        CHECK(c.from == From::TopLeft ? s.x.at == c.card.x : s.x.at + s.x.size() == c.card.x + c.card.w);
      }
      last = s;
    }
  }
  // A popup starts at eight tenths: it is there with the first picture.
  CHECK(shape(cards[0].card, From::Middle, 1, 1, 4, false).y.size() >= 632);
  // The movement: monotonic, in time, exactly at its end. V2 and S3 panel.
  for (uint32_t picture : {14564U, 23655U}) for (bool opening : {true, false}) {
    page_slide::Motion m;
    uint32_t now = 0xFFFFF000U;
    const int from = opening ? 0 : kOpen, to = kOpen - from;
    m.run(from, to, opening ? kOpenUs : kCloseUs, now);
    int at = from, pictures = 0;
    while (!m.settled()) {
      const int next = m.next(now += picture);
      CHECK(opening ? next >= at && next <= to : next <= at && next >= to);
      at = next;
      ++pictures;
    }
    CHECK(at == to && static_cast<uint32_t>(pictures) * picture <= 120000U);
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
assert.match(tab, /card_effect::opening\(whole_screen\(\), 0, card_grow::From::Middle\);[\s\S]*?lv_refr_now\(disp\);/);
assert.match(tab, /if \(from_settings\) card_effect::closing\(whole_screen\(\), 0, card_grow::From::Middle\);\s*if \(disp\) \{\s*lv_refr_now\(disp\);/);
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
