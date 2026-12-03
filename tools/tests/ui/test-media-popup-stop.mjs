// Issue #160: Stop like Home Assistant's player window (frontend #54794, user
// 2026-12-03: "alles zusammenpassen zu HA", mockup
// build/design-mockups/media-stop): not in the main row, which keeps today's
// five buttons, but an extra button in the bottom left corner on the edge L,
// mirrored to the menu button, while the player reports stop and plays or is
// paused. Which buttons show follows Home Assistant's computeMediaControls
// (media_controls::shown, controls.h, shared with the tile): shuffle,
// previous, stop, next and repeat only while playing or paused; play while
// paused or idle, pause while playing, nothing while off or buffering. The
// real apply_extras() runs against stand-ins for LVGL.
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
assert.match(popup, /#include "src\/types\/media\/controls\.h"/);
const features = popup.match(/^constexpr uint32_t kFeature\w+ = \d+;$/gm);
const menuViews = popup.match(/^constexpr MediaView kMenuViews\[\] = [^\n]+;$/m);
assert.ok(features && menuViews, 'feature bits and menu views');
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
enum class MediaView { Player, Group, Source, Library };
${features.map(line => '[[maybe_unused]] ' + line).join('\n')}
${menuViews[0]}
${controls.replace('#pragma once', '')}
struct MediaExtras { bool has_features = false; uint32_t features = 0; String state; bool has_shuffle = false; bool shuffle = false; String repeat; };
MediaExtras g_x;
const MediaExtras& extras_of(const String&) { return g_x; }
struct MediaPopupContext {
  String entity_id;
  lv_obj_t *shuffle_label, *previous_label, *play_pause_label, *stop_label, *next_label, *repeat_label, *volume_icon_label;
  MediaColors colors;
  MediaSlider volume_slider;
  lv_obj_t* volume_value_label;
  lv_obj_t* menu_button;
  MediaView view = MediaView::Player;
};
bool menu_view_offered(const MediaPopupContext*, MediaView) { return false; }
${fn('apply_extras')}
int main() {
  static lv_obj_t buttons[7], labels[7], value, menu;
  for (int i = 0; i < 7; ++i) labels[i].parent = &buttons[i];
  MediaPopupContext ctx{};
  ctx.shuffle_label = &labels[0]; ctx.previous_label = &labels[1]; ctx.play_pause_label = &labels[2];
  ctx.stop_label = &labels[3]; ctx.next_label = &labels[4]; ctx.repeat_label = &labels[5];
  ctx.volume_icon_label = &labels[6]; ctx.volume_value_label = &value; ctx.menu_button = &menu;
  auto row = [&](const char* name) {
    std::printf("%s:", name);
    for (int i = 0; i < 6; ++i) std::printf(" %d", buttons[i].hidden ? 0 : 1);
    std::printf("\n");
  };
  g_x.has_features = true;
  using namespace media_controls;
  g_x.features = kShuffle | kPrevious | kPlay | kPause | kStop | kNext | kRepeat | kFeatureVolumeSet;
  g_x.has_shuffle = true;
  g_x.repeat = "off";
  for (const char* state : {"playing", "paused", "idle", "off", "on", "buffering", "unavailable"}) {
    g_x.state = state;
    apply_extras(&ctx);
    row(state);
  }
  g_x.state = "playing";
  g_x.features &= ~kStop;
  apply_extras(&ctx);
  row("playing-nostop");
  g_x = MediaExtras();
  apply_extras(&ctx);
  row("old-bridge");
}
`;
const output = compileAndRun({label: 'Media popup buttons by state', harness});
if (output !== null) {
  // Shuffle, previous, play/pause, stop, next, repeat.
  const expect = {
    'playing': '1 1 1 1 1 1', 'paused': '1 1 1 1 1 1', 'idle': '0 0 1 0 0 0', 'off': '0 0 0 0 0 0',
    'on': '0 0 1 0 0 0', 'buffering': '0 0 0 0 0 0',
    // Unavailable: what the features offer, dimmed (apply_availability).
    'unavailable': '1 1 1 1 1 1',
    'playing-nostop': '1 1 1 0 1 1',
    // An older Bridge (no features, no state): previous, play and next.
    'old-bridge': '0 1 1 0 1 0',
  };
  for (const [name, row] of Object.entries(expect)) {
    assert.match(output, new RegExp(`^${name}: ${row}$`, 'm'), `${name}: ${output}`);
  }
}

// The main row is today's five; Stop is built hidden in the bottom left
// corner on the edge L, the menu button's row, mirrored to it.
const player = fn('build_player');
assert.match(player, /auto cx = \[&\]\(int k\) \{ return W \/ 2 \+ \(k - 2\) \* ml::kStep - ml::kButton \/ 2; \};/);
for (const [k, icon] of [[0, 'shuffle-variant'], [1, 'skip-previous'], [2, 'play'], [3, 'skip-next'], [4, 'repeat']]) {
  assert.match(player, new RegExp(`control_button\\(ctx, cx\\(${k}\\), ml::kTransportTop, "${icon}"`), `main row ${icon}`);
}
assert.doesNotMatch(player, /ml::kTransportTop, "stop"/, 'Stop not in the main row');
assert.match(player, /lv_obj_add_flag\(control_button\(ctx, L, ml::kVolumeTop, "stop", MediaAction::Stop, &ctx->stop_label\),\s*LV_OBJ_FLAG_HIDDEN\);/);
assert.match(player, /lv_obj_set_pos\(ctx->menu_button, W - L - ml::kButton, ml::kVolumeTop\);/, 'the menu button mirrors it');
// The volume row keeps its columns between the two corners.
assert.match(player, /const int mute_x = cx\(0\) \+ ml::kVolumeInward;/);
assert.doesNotMatch(readRepoFile('src/ui/popups/media/media_popup_layout.h'), /kStopStep/);

// The press sends "stop" (the Bridge maps it to media_player.media_stop) and
// shows play at once.
const command = fn('on_media_command');
assert.match(command, /case MediaAction::Stop: \{[\s\S]*?ctx->is_playing = false;[\s\S]*?set_icon\(ctx->play_pause_label, "play"\);\s*mqttPublishMediaCommand\(ctx->entity_id\.c_str\(\), "stop"\);/);

// Dimmed when unavailable, recolored with the card, cleared on rebuild.
for (const name of ['apply_availability', 'reset_player_parts']) {
  assert.match(fn(name), /ctx->stop_label/, `${name} covers the Stop button`);
}
assert.match(popup, /for \(lv_obj_t\* label : \{ctx->shuffle_label, ctx->previous_label, ctx->play_pause_label, ctx->stop_label,\s*ctx->next_label, ctx->repeat_label, ctx->volume_icon_label\}\) \{\s*recolor_button/);

console.log('Media popup Stop (#160): bottom left like Home Assistant, buttons by state: PASS');
