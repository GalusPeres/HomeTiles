// The clock tile's dial under a pressed card (user 2026-12-10, V2 b784): the
// resting dial is one step above the card, which is almost the pressed card's
// color, so the dial vanished under a finger. It takes its own pressed color
// one step above the pressed card and follows the card's press.
import assert from 'node:assert/strict';
import fs from 'node:fs';

const source = fs.readFileSync(new URL('../../../src/types/clock/renderer.cpp', import.meta.url), 'utf8')
  .replace(/\r\n?/g, '\n');

assert.match(source, /dial_pressed = tile_icon_disc::tile_fill\(card, tone_color::pressed_card\(dial_card\), ui_theme::icon\(\), false, true,/,
  'the pressed dial is a step above the pressed card');
assert.match(source, /lv_obj_t\* dial = clock_face::create\(block, 0, 0, l\.size, colors, marks, compact\);\n  if \(dial && dial_presses\) \{\n    lv_obj_set_style_bg_color\(dial, lv_color_hex\(dial_pressed\), LV_PART_MAIN \| LV_STATE_PRESSED\);/,
  'the dial has a pressed color');
assert.ok(source.includes('tile_press::apply(dial);'), 'with the card\'s transitions');
assert.ok(source.includes('lv_obj_add_event_cb(card, clock_dial_follows_card, LV_EVENT_STATE_CHANGED, dial);'),
  'the card\'s press reaches the dial');
assert.match(source, /if \(lv_obj_has_state\(dial, LV_STATE_PRESSED\) != pressed\) lv_obj_set_state\(dial, LV_STATE_PRESSED, pressed\);/);
// A rebuilt face leaves no callback with a dead dial on its card.
assert.ok(source.includes('lv_obj_add_event_cb(dial, clock_dial_deleted, LV_EVENT_DELETE, card);'));
assert.ok(source.includes('lv_obj_remove_event_cb_with_user_data(card, clock_dial_follows_card, dial);'));
// The wall clock keeps its chosen dial color.
assert.match(source, /if \(options\.style == clock_tile::STYLE_WALL\) \{[\s\S]*?\} else \{[\s\S]*?dial_presses = true;/);

console.log('clock dial press ok');
