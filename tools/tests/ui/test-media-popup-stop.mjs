// Stop (#160) and on/off (#179) like Home Assistant's player window
// (frontend computeMediaControls; user 2026-12-11, mockup
// build/design-mockups/media-power): the main row keeps its five buttons; on
// a running player stop and on/off are in the menu's bottom row (on/off
// first, stop second), on an off player on/off sits in the card's bottom
// left corner on the edge L and the volume row and the bars go away. Which
// buttons show follows Home Assistant (media_controls::shown and ::power,
// controls.h, shared with the tile): shuffle, previous, stop, next and repeat
// only while playing or paused; play while paused or idle, pause while
// playing, nothing while off or buffering; on/off with TURN_ON while off,
// with TURN_OFF while running. The real apply_extras() runs against
// stand-ins for LVGL.
import assert from 'node:assert/strict';

import {readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const popup = readRepoFile('src/ui/popups/media/media_popup.cpp');
const fn = name => {
  const found = cppFunctionDefinitions(popup).filter(f => f.name === name);
  assert.equal(found.length, 1, name);
  return found[0].source;
};

const controls = readRepoFile('src/types/media/controls.h');
assert.match(controls, /constexpr uint32_t kStop = 4096;/);
assert.match(controls, /constexpr uint32_t kTurnOn = 128;/);
assert.match(controls, /constexpr uint32_t kTurnOff = 256;/);
assert.match(popup, /#include "src\/types\/media\/controls\.h"/);
const features = popup.match(/^constexpr uint32_t kFeature\w+ = \d+;$/gm);
const menuViews = popup.match(/^constexpr MediaView kMenuViews\[\] = [^\n]+;$/m);
const viewEnum = popup.match(/^enum class MediaView : uint8_t \{[^}]*\};$/m);
assert.ok(features && menuViews && viewEnum, 'feature bits, menu views and views');
const harness = String.raw`
#include <cstdint>
#include <cstdio>
#include <string>
struct String {
  std::string s;
  String(const char* c = "") : s(c) {}
  unsigned length() const { return s.size(); }
  const char* c_str() const { return s.c_str(); }
  bool equalsIgnoreCase(const char* o) const {
    std::string a = s, b = o;
    for (auto& c : a) c = (c >= 'A' && c <= 'Z') ? c + 32 : c;
    for (auto& c : b) c = (c >= 'A' && c <= 'Z') ? c + 32 : c;
    return a == b;
  }
};
struct lv_obj_t { lv_obj_t* parent = nullptr; bool hidden = false; };
lv_obj_t* lv_obj_get_parent(lv_obj_t* o) { return o->parent; }
void set_shown(lv_obj_t* o, bool shown) { if (o) o->hidden = !shown; }
struct MediaColors {};
void style_toggle(lv_obj_t*, const MediaColors&, bool) {}
void set_icon(lv_obj_t*, const char*) {}
struct MediaSlider { bool shown = true; };
void slider_set_shown(MediaSlider& s, bool shown) { s.shown = shown; }
${viewEnum[0]}
${features.map(line => '[[maybe_unused]] ' + line).join('\n')}
${menuViews[0]}
${controls.replace('#pragma once', '')}
struct MediaExtras { bool has_features = false; uint32_t features = 0; String state; bool has_shuffle = false; bool shuffle = false; String repeat; };
MediaExtras g_x;
const MediaExtras& extras_of(const String&) { return g_x; }
struct MediaPopupContext {
  String entity_id;
  lv_obj_t *shuffle_label, *previous_label, *play_pause_label, *next_label, *repeat_label, *volume_icon_label;
  lv_obj_t* power_label;
  lv_obj_t* bars;
  MediaColors colors;
  MediaSlider volume_slider;
  lv_obj_t* volume_value_label;
  lv_obj_t* menu_button;
  MediaView view = MediaView::Player;
};
bool g_lists = false;
bool menu_view_offered(const MediaPopupContext*, MediaView) { return g_lists; }
${fn('player_off')}
${fn('power_offered')}
${fn('stop_offered')}
${fn('any_list_offered')}
${fn('apply_extras')}
int main() {
  static lv_obj_t buttons[7], labels[7], value, menu, bars;
  for (int i = 0; i < 7; ++i) labels[i].parent = &buttons[i];
  MediaPopupContext ctx{};
  ctx.shuffle_label = &labels[0]; ctx.previous_label = &labels[1]; ctx.play_pause_label = &labels[2];
  ctx.next_label = &labels[3]; ctx.repeat_label = &labels[4]; ctx.power_label = &labels[5];
  ctx.volume_icon_label = &labels[6]; ctx.volume_value_label = &value; ctx.menu_button = &menu; ctx.bars = &bars;
  auto row = [&](const char* name) {
    std::printf("%s:", name);
    for (int i = 0; i < 5; ++i) std::printf(" %d", buttons[i].hidden ? 0 : 1);
    std::printf(" | %d %d %d %d %d %d\n", buttons[5].hidden ? 0 : 1, buttons[6].hidden ? 0 : 1,
                ctx.volume_slider.shown ? 1 : 0, value.hidden ? 0 : 1, bars.hidden ? 0 : 1, menu.hidden ? 0 : 1);
  };
  using namespace media_controls;
  const uint32_t all = kShuffle | kPrevious | kPlay | kPause | kStop | kNext | kRepeat | kFeatureVolumeSet |
                       kTurnOn | kTurnOff;
  g_x.has_features = true;
  g_x.features = all;
  g_x.has_shuffle = true;
  g_x.repeat = "off";
  for (const char* state : {"playing", "paused", "idle", "off", "standby", "on", "buffering", "unavailable"}) {
    g_x.state = state;
    apply_extras(&ctx);
    row(state);
  }
  g_x.state = "playing";
  g_x.features = all & ~kStop & ~kTurnOff;
  apply_extras(&ctx);
  row("playing-nostop-nopower");
  g_lists = true;
  apply_extras(&ctx);
  row("playing-lists");
  g_lists = false;
  g_x.state = "off";
  g_x.features = all & ~kTurnOn;
  apply_extras(&ctx);
  row("off-noturnon");
  g_x = MediaExtras();
  apply_extras(&ctx);
  row("old-bridge");
}
`;
const output = compileAndRun({label: 'Media popup buttons by state', harness});
if (output !== null) {
  // Shuffle, previous, play/pause, next, repeat | card on/off, mute icon,
  // volume bar, volume number, bars, menu button.
  const expect = {
    'playing': '1 1 1 1 1 \\| 0 1 1 1 1 1', 'paused': '1 1 1 1 1 \\| 0 1 1 1 1 1',
    'idle': '0 0 1 0 0 \\| 0 1 1 1 1 1',
    // Off like Home Assistant: on/off on the card, no volume, no bars.
    'off': '0 0 0 0 0 \\| 1 0 0 0 0 1', 'standby': '0 0 0 0 0 \\| 1 0 0 0 0 1',
    'on': '0 0 1 0 0 \\| 0 1 1 1 1 1', 'buffering': '0 0 0 0 0 \\| 0 1 1 1 1 1',
    // Unavailable: what the features offer, dimmed (apply_availability).
    'unavailable': '1 1 1 1 1 \\| 0 1 1 1 1 1',
    // Neither stop nor on/off nor a list: no menu button.
    'playing-nostop-nopower': '1 1 1 1 1 \\| 0 1 1 1 1 0',
    'playing-lists': '1 1 1 1 1 \\| 0 1 1 1 1 1',
    'off-noturnon': '0 0 0 0 0 \\| 0 0 0 0 0 0',
    // An older Bridge (no features, no state): previous, play and next.
    'old-bridge': '0 1 1 1 0 \\| 0 1 1 1 1 0',
  };
  for (const [name, row] of Object.entries(expect)) {
    assert.match(output, new RegExp(`^${name}: ${row}$`, 'm'), `${name}: ${output}`);
  }
}

// The main row is today's five; the card has no stop. On/off is built
// hidden in the bottom left corner on the edge L, the menu button's row,
// mirrored to it; the mute icon has the same corner on a running player.
const player = fn('build_player');
assert.match(player, /auto cx = \[&\]\(int k\) \{ return W \/ 2 \+ \(k - 2\) \* ml::kStep - ml::kButton \/ 2; \};/);
for (const [k, icon] of [[0, 'shuffle-variant'], [1, 'skip-previous'], [2, 'play'], [3, 'skip-next'], [4, 'repeat']]) {
  assert.match(player, new RegExp(`control_button\\(ctx, cx\\(${k}\\), ml::kTransportTop, "${icon}"`), `main row ${icon}`);
}
assert.doesNotMatch(player, /"stop"/, 'no stop on the card');
assert.match(player, /lv_obj_add_flag\(control_button\(ctx, L, ml::kVolumeTop, "power-standby", MediaAction::Power, &ctx->power_label\),\s*LV_OBJ_FLAG_HIDDEN\);/);
assert.match(player, /lv_obj_set_pos\(ctx->menu_button, W - L - ml::kButton, ml::kVolumeTop\);/, 'the menu button mirrors it');
assert.match(player, /const int mute_x = L;/);
assert.doesNotMatch(readRepoFile('src/ui/popups/media/media_popup_layout.h'), /kStopStep/);

// Stop and on/off in the menu's bottom row (test-media-popup-menu.mjs
// checks its order and spacing).
const menu = fn('build_menu');
assert.match(menu, /ctx->menu_power = round_button\(ctx->list_box, c, ml::kButton, "power-standby", c\.control_icon, nullptr\);/);
assert.match(menu, /lv_obj_t\* stop = round_button\(ctx->list_box, c, ml::kButton, "stop", c\.control_icon, &ctx->stop_label\);/);
const toggle = fn('toggle_menu');
assert.match(toggle, /if \(view == MediaView::Player && \(power_offered\(x\) \|\| stop_offered\(x\)\)\) view = MediaView::Actions;/,
  'only on/off or stop: the menu with its buttons and no list');

// The press sends "stop" (the Bridge maps it to media_player.media_stop) and
// shows play at once; on/off sends turn_on for an off player, else turn_off
// (Bridge MEDIA_COMMAND_ALIASES). Both close the menu onto the player.
const command = fn('on_media_command');
assert.match(command, /case MediaAction::Stop: \{[\s\S]*?ctx->is_playing = false;[\s\S]*?set_icon\(ctx->play_pause_label, "play"\);\s*mqttPublishMediaCommand\(ctx->entity_id\.c_str\(\), "stop"\);\s*if \(ctx->view != MediaView::Player\) open_view\(ctx, MediaView::Player\);/);
assert.match(command, /case MediaAction::Power: \{[\s\S]*?const bool turn_on = player_off\(extras_of\(ctx->entity_id\)\.state\);\s*mqttPublishMediaCommand\(ctx->entity_id\.c_str\(\), turn_on \? "turn_on" : "turn_off"\);\s*if \(ctx->view != MediaView::Player\) open_view\(ctx, MediaView::Player\);/);

// Dimmed when unavailable, recolored with the card, cleared on rebuild.
const availability = fn('apply_availability');
assert.match(availability, /ctx->stop_label/);
assert.match(availability, /ctx->power_label/);
assert.match(availability, /set_control_enabled\(ctx->menu_power, ctx->available\);/);
assert.match(fn('reset_player_parts'), /ctx->power_label = nullptr;/);
assert.match(fn('delete_menu'), /ctx->menu_power = ctx->stop_label = nullptr;/);
assert.match(fn('recolor_player'), /for \(lv_obj_t\* label : \{ctx->shuffle_label, ctx->previous_label, ctx->play_pause_label, ctx->stop_label,\s*ctx->next_label, ctx->repeat_label, ctx->volume_icon_label, ctx->power_label\}\) \{\s*recolor_button/);

console.log('Media popup stop (#160) and on/off (#179) like Home Assistant, buttons by state: PASS');
