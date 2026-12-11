// The Media tile's extra controls (#159; user 2026-12-11, mockup
// build/design-mockups/media-power), the same on every tile size: the
// "volume" option puts a speaker on the left of the transport row, "more
// buttons" three dots on the right. Each opens a small box like the popup's
// menu (the card's color and shadow, one distance to the tile's edge, corners
// concentric), closes after 10 s or on its opener, and a tap on the tile only
// closes it. The volume bars of the tile and the popup share one curve: the
// first two thirds hold 0..30 %.
import assert from 'node:assert/strict';

import {adminSource, extractFunction, readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

// The curve, compiled as the firmware has it.
const curve = readRepoFile('src/types/media/volume_curve.h');
const output = compileAndRun({label: 'Media volume curve', harness: String.raw`
#include <cmath>
#include <cstdio>
${curve.replace('#pragma once', '')}
int main() {
  using namespace volume_curve;
  int failures = 0;
  auto check = [&](bool ok, const char* what) { if (!ok) { std::printf("FAIL %s\n", what); ++failures; } };
  check(volume_at(0.0f) == 0.0f && std::fabs(volume_at(1.0f) - 1.0f) < 1e-6f, "ends");
  check(std::fabs(volume_at(2.0f / 3.0f) - 0.30f) < 1e-6f, "two thirds of the bar hold 30 %");
  check(percent_at(1.0f / 3.0f) == 15, "a third of the bar is 15 %");
  check(std::fabs(position_of(0.30f) - 2.0f / 3.0f) < 1e-6f, "30 % sits at two thirds");
  check(volume_at(-1.0f) == 0.0f && std::fabs(volume_at(2.0f) - 1.0f) < 1e-6f, "clamped");
  for (int pct = 0; pct <= 100; ++pct) {
    // The 1000 steps of both bars give every percent back.
    const int step = static_cast<int>(position_of(pct / 100.0f) * 1000 + 0.5f);
    if (percent_at(step / 1000.0f) != pct) { std::printf("FAIL percent %d\n", pct); ++failures; }
  }
  // The speaker by the bar's thirds (b801: the old 35/70 % steps).
  check(icon_level(0, false) == 0 && icon_level(50, true) == 0, "silent or muted");
  check(icon_level(1, false) == 1 && icon_level(14, false) == 1, "first third low");
  check(icon_level(15, false) == 2 && icon_level(29, false) == 2, "second third medium");
  check(icon_level(30, false) == 3 && icon_level(100, false) == 3, "last third high");
  int last = 0;
  for (int step = 0; step <= 1000; ++step) {
    const int pct = percent_at(step / 1000.0f);
    if (pct < last) { std::printf("FAIL falls at %d\n", step); ++failures; }
    last = pct;
  }
  std::printf("%s\n", failures ? "FAILED" : "OK");
  return failures ? 1 : 0;
}
`});
if (output !== null) assert.match(output, /^OK$/m, output);

// Popup and tile take the speaker from the same thirds.
assert.match(readRepoFile('src/ui/popups/media/media_popup.cpp'),
  /static uint8_t volume_icon_bucket_for_percent\(int32_t pct, bool muted\) \{\s*return static_cast<uint8_t>\(volume_curve::icon_level\(static_cast<int>\(pct\), muted\)\);/);

// The options in key_code like Power flow's; off by default.
const config = readRepoFile('src/tiles/config/tile_config.h');
assert.match(config, /static constexpr uint8_t kMediaVolumeBit = 0x01;\s*static constexpr uint8_t kMediaMoreBit = 0x02;\s*static constexpr uint8_t kMediaOptionBits = 0x03;/);
assert.match(config, /static inline bool mediaTileOption\(const Tile& tile, uint8_t bit\) \{\s*return tile\.type == TILE_MEDIA && \(tile\.key_code & bit\) != 0;/);
// The request keeps them without the fields and sets or clears each.
const handler = readRepoFile('src/types/media/web_handler.cpp');
assert.match(handler, /tile\.key_code &= kMediaOptionBits;/);
assert.match(handler, /\{\{"media_volume", kMediaVolumeBit\}, \{"media_more", kMediaMoreBit\}\}/);
assert.match(handler, /if \(!server\.hasArg\(option\.name\)\) continue;/);
// The editor: two checkboxes under one heading, through the central texts.
const html = readRepoFile('src/types/media/web_html.cpp');
assert.match(html, /appendHtmlEscaped\(html, tr\.media_tile_extras\);/);
assert.match(html, /\{\{"media_volume", tr\.media_tile_volume\}, \{"media_more", tr\.media_tile_more\}\}/);
assert.match(html, /<label class="inline-checkbox"><input type="checkbox" id="\)html";\s*html \+= tab_id;/);
// The browser reads the same bits from a stored tile and from copied fields.
const MEDIA_TILE_OPTIONS = Object.freeze([['media_volume', 1], ['media_more', 2]]);
assert.match(adminSource, /const MEDIA_TILE_OPTIONS = Object\.freeze\(\[\['media_volume', 1\], \['media_more', 2\]\]\);/);
const bits = new Function('MEDIA_TILE_OPTIONS', `${extractFunction('mediaTileOptionBits')}; return mediaTileOptionBits;`)(MEDIA_TILE_OPTIONS);
assert.equal(bits({key_code: 3}), 3);
assert.equal(bits({key_code: 6}), 2, 'other bits are not options');
assert.equal(bits({}), 0);
assert.equal(bits({media_volume: '1', media_more: '0', key_code: 2}), 1, 'copied fields win');
assert.equal(bits({media_volume: 'on', media_more: 'true'}), 3);

// The tile.
const extras = readRepoFile('src/types/media/tile_extras.cpp');
const fn = name => {
  const found = cppFunctionDefinitions(extras).filter(f => f.name === name);
  assert.equal(found.length, 1, name);
  return found[0].source;
};
const build = fn('build');
assert.match(build, /if \(!volume && !more\) return;/, 'a tile without options looks as before');
assert.match(build, /row_button\(ex, LV_ALIGN_BOTTOM_LEFT, media_tile::kCoverLeft, "volume-medium"\)/);
assert.match(build, /row_button\(ex, LV_ALIGN_BOTTOM_RIGHT, -media_tile::kCoverLeft, "dots-horizontal"\)/);
assert.match(build, /lv_obj_add_event_cb\(card, card_delete_cb, LV_EVENT_DELETE, ex\);/);
// A narrow tile spreads the five buttons evenly (the Web Admin preview too,
// test-media-controls-state.mjs).
assert.match(build, /const int step = \(lv_obj_get_width\(card\) - 2 \* media_tile::kEdge - media_tile::kControlButtonSize\) \/ 4;\s*if \(step < media_tile::kControlSideOffset\)/);
// The renderer builds them after its widgets, the state update applies them.
assert.match(readRepoFile('src/types/media/renderer.cpp'), /media_tile_extras::build\(card, tile, target\[index\]\);/);
assert.match(readRepoFile('src/tiles/runtime/tile_renderer.cpp'), /media_tile_extras::apply\(widgets, extras\);/);
// A tap on the tile beside an open box only closes it, on a clear layer over
// the card without the tile's press (user 2026-12-11 on b799: the tile's
// press looked like the popup opening).
assert.match(fn('make_shield'), /lv_obj_set_pos\(shield, -g\.pad_l, -g\.pad_t\);\s*lv_obj_set_size\(shield, g\.card_w, g\.card_h\);\s*lv_obj_add_event_cb\(shield, shield_cb, LV_EVENT_CLICKED, ex\);/);
const openBox = fn('open_box');
assert.match(openBox, /ex->shield = make_shield\(ex, g\);\s*ex->box = make_box\(ex, g\);/, 'the box over its shield');
// The box's buttons press like the row's (b799: no press on the opener).
assert.match(openBox, /else build_more_box\(ex, g\);[\s\S]*tile_icon_source::refresh_controls\(ex->card\);/);
assert.match(fn('close_box'), /ex->box = ex->shield = ex->opener = ex->slider = ex->number = nullptr;/);
// Every tap acts, short or long (b799: a longer touch did nothing).
for (const name of ['row_cb', 'item_cb', 'opener_cb', 'shield_cb']) {
  assert.match(fn(name), /if \(lv_event_get_code\(e\) != LV_EVENT_CLICKED\) return;/, name);
}
assert.ok(!/SHORT_CLICKED/.test(extras), 'no short click only');
// The box: one distance to the edge on every side, concentric corners, the
// card's color and the popup cards' shadow.
const box = fn('make_box');
assert.match(fn('geometry'), /g\.side = g\.pad_l \+ media_tile::kCoverLeft;\s*g\.off = g\.side \/ 2;/);
assert.match(box, /lv_obj_set_size\(box, g\.card_w - 2 \* g\.off, g\.button \+ 2 \* g\.pad_y\);/);
assert.match(box, /const int radius = std::max<int>\(0, lv_obj_get_style_radius\(ex->card, LV_PART_MAIN\) - g\.off\);/);
assert.match(box, /lv_obj_set_style_bg_color\(box, lv_obj_get_style_bg_color\(ex->card, LV_PART_MAIN\), 0\);/);
assert.match(box, /popup_layout::apply_card_shadow\(box\);\s*lv_obj_set_style_shadow_width\(box, popup_layout::shadow_width_for\(radius\), 0\);/);
assert.match(extras, /constexpr uint32_t kCloseAfterMs = 10000;/);
assert.match(fn('open_box'), /ex->touched_ms = lv_tick_get\(\);\s*ex->timer = lv_timer_create\(timer_cb, kCheckMs, ex\);/);
// It closes 10 s after the last touch, and at once when its page or folder
// was left (b799: it stayed open).
const check = fn('timer_cb');
assert.match(check, /if \(!lv_obj_is_visible\(ex->card\)\) \{\s*close_box\(ex\);\s*return;\s*\}/);
assert.match(check, /if \(!ex->dragging && lv_tick_elaps\(ex->touched_ms\) >= kCloseAfterMs\) close_box\(ex\);/);
// The bar in the popup's colors (b799: other colors than the popup's).
assert.match(fn('build_volume_box'), /const lv_color_t used = lv_color_hex\(fill\.tinted \? icon_color_of\(ex\) : ui_theme::icon\(\)\);\s*const lv_color_t knob_color = lv_color_hex\(ui_theme::icon\(\)\);/);
assert.match(fn('make_box'), /lv_obj_add_event_cb\(box, box_touch_cb, LV_EVENT_PRESSED, ex\);/, 'a touch restarts the 10 s');
// The openers in the box close it, without a circle at rest (round_button
// shows its fill only while pressed).
assert.match(fn('build_volume_box'), /lv_obj_t\* opener = box_button\(ex, g, g\.side, [^;]*\);\s*ex->opener = opener;\s*if \(opener\) lv_obj_add_event_cb\(opener, opener_cb, LV_EVENT_CLICKED, ex\);/);
assert.match(fn('build_more_box'), /lv_obj_t\* opener = box_button\(ex, g, g\.card_w - g\.side - g\.button, "dots-horizontal"\);/);
assert.match(fn('round_button'), /lv_obj_set_style_bg_opa\(btn, LV_OPA_TRANSP, LV_PART_MAIN \| LV_STATE_DEFAULT\);\s*tile_icon_disc::mark_control\(btn\);/);
// The volume box: the popup's bar on the curve, following the finger; the
// value let go is published once and held until Home Assistant reports it.
const volumeBox = fn('build_volume_box');
assert.match(volumeBox, /lv_slider_set_range\(ex->slider, 0, kVolumeSteps\);/);
assert.match(volumeBox, /slider_follow::attach\(ex->slider\);\s*for \(lv_event_code_t code : \{LV_EVENT_PRESSED, LV_EVENT_VALUE_CHANGED, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST\}\)/);
const slider = fn('slider_cb');
// The tile's speakers (row and open box) follow the knob (b801: only on open).
assert.match(fn('volume_icon'), /switch \(volume_curve::icon_level\(pct, muted\)\)/);
assert.match(slider, /show_number\(ex, pct\);\s*\/\/[^\n]*\n\s*show_speaker\(ex, pct, false\);\s*if \(!released\) return;/);
assert.match(fn('show_speaker'), /set_icon\(ex->volume_button, icon\);\s*if \(ex->open == Open::Volume\) set_icon\(ex->opener, icon\);/);
assert.match(slider, /const int pct = volume_curve::percent_at\(position\);/);
assert.match(slider, /if \(!released\) return;\s*ex->hold_pct = pct;\s*ex->hold_since_ms = millis\(\);[\s\S]*mqttPublishMediaVolume\(ex->entity_id\.c_str\(\), pct \/ 100\.0f\);/);
assert.match(fn('apply'), /if \(ex->hold_pct >= 0 && pct != ex->hold_pct && millis\(\) - ex->hold_since_ms < kVolumeHoldMs\) \{\s*pct = ex->hold_pct;/);
// Shuffle and repeat on in the tile's icon color like the popup's (b801:
// white like every icon).
const toggles = fn('paint_toggles');
assert.match(toggles, /const lv_color_t icon = lv_color_hex\(icon_color_of\(ex\)\);/);
assert.match(toggles, /lv_obj_set_style_text_color\(label, on\[i\] \? icon : lv_color_hex\(ui_theme::text_secondary\(\)\), 0\);/);
assert.match(toggles, /if \(dot\) lv_obj_set_style_bg_color\(dot, icon, 0\);/);
assert.match(readRepoFile('src/ui/popups/media/media_popup.cpp'), /lv_obj_set_style_text_color\(label, lv_color_hex\(on \? c\.icon : c\.secondary\), 0\);/);
// The more box: on/off, stop, shuffle, repeat (the popup menu's order), only
// what Home Assistant offers for the player in its state, spread evenly.
assert.match(extras, /enum Item : uint8_t \{ kPower, kStop, kShuffle, kRepeat, kItemCount \};/);
const offered = fn('offered_items');
assert.match(offered, /media_controls::power\(ex->state\.c_str\(\), ex->has_features, ex->features\) != media_controls::Power::None/);
assert.match(offered, /if \(shown\.stop\) bits \|= 1u << kStop;\s*if \(shown\.shuffle && ex->has_shuffle\) bits \|= 1u << kShuffle;\s*if \(shown\.repeat && ex->repeat\.length\(\)\) bits \|= 1u << kRepeat;/);
assert.match(fn('build_more_box'), /box_button\(ex, g, g\.side \+ \(count \? span \* k \/ count : 0\), kIcons\[i\]\)/);
const item = fn('item_cb');
assert.match(item, /mqttPublishMediaCommand\(ex->entity_id\.c_str\(\), off_state\(ex\) \? "turn_on" : "turn_off"\);\s*close_box\(ex, true\);/);
assert.match(item, /mqttPublishMediaCommand\(ex->entity_id\.c_str\(\), "stop"\);\s*close_box\(ex, true\);/);
assert.match(item, /if \(!ex \|\| !btn \|\| unavailable\(ex\)\) return;/);
// No volume for an off player (Home Assistant reports none) and no mute.
assert.match(fn('volume_offered'), /return !off_state\(ex\) && ex->has_volume && media_controls::sets_volume\(ex->has_features, ex->features\);/);
assert.ok(!/mqttPublishMediaMute/.test(extras), 'no mute on the tile');
// Its object, timer and pending delete go with the card.
assert.match(fn('card_delete_cb'), /if \(ex->timer\) lv_timer_delete\(ex->timer\);\s*if \(ex->dying_box \|\| ex->dying_shield\) lv_async_call_cancel\(delete_dying_cb, ex\);\s*delete ex;/);
// The page caches copy the widgets with memcpy: only plain fields.
assert.match(readRepoFile('src/types/media/widgets.h'), /lv_obj_t\* volume_button = nullptr;\s*lv_obj_t\* more_button = nullptr;/);

// The row's spacing (user 2026-12-11): the row's bottom distance, the side
// distance and the gap under the cover are one value per board.
const layout = readRepoFile('src/types/media/tile_layout.h');
assert.match(layout, /kEdge = kPadH \+ kCoverLeft/);
assert.match(layout, /kControlBottomOffset = kPadV - kEdge/);
assert.match(layout, /kFooterGap = kEdge/);

// Every language has the three texts, none empty.
const i18n = readRepoFile('src/core/i18n/i18n.cpp');
const languages = [...i18n.matchAll(/\{&kStrings(\w+), &kLocale\w+\}/g)].map(match => match[1]);
assert.ok(languages.length >= 9, 'every built-in language');
const shown = new Set();
for (const lang of languages) {
  const start = i18n.indexOf(`static const Strings kStrings${lang} = {`);
  const table = i18n.slice(start, i18n.indexOf('\n};', start));
  const texts = [...table.matchAll(/^\s*"((?:[^"\\]|\\.)*)",\s*$/gm)].map(match => match[1]).slice(-5, -2);
  assert.equal(texts.length, 3, lang);
  for (const text of texts) assert.ok(text.length > 0, `${lang}: empty`);
  shown.add(texts.join('|'));
}
assert.ok(shown.size > 1, 'translated, not one text for all');

console.log('Media tile extras (#159): volume curve, options, box, openers, items by state, texts: PASS');
