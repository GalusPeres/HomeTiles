// Issue #160: Stop right of Play when the player reports Home Assistant's stop
// feature (4096), mockup build/design-mockups/media-stop. The six buttons sit
// kStopStep apart around the card's middle (0.85 of the step on the 800 card,
// 0.8 elsewhere, so shuffle and repeat stay clear of the times under the time
// bar); without stop the five of today. The real transport_x() and kStopStep
// run for every card size against the mockup's own formula.
import assert from 'node:assert/strict';

import {readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const popup = readRepoFile('src/ui/popups/media/media_popup.cpp');
const layout = readRepoFile('src/ui/popups/media/media_popup_layout.h');
const fn = name => {
  const found = cppFunctionDefinitions(popup).filter(f => f.name === name);
  assert.equal(found.length, 1, name);
  return found[0].source;
};
const stopStep = layout.match(/^constexpr int kStopStep = [^\n]+;$/m);
assert.ok(stopStep, 'media_popup_layout.h must define kStopStep');

// The cards of the mockup: V2/8"/10.1" (800), Tab5 (720), 1024x600, 480x480.
const cdiv = (a, b) => Math.trunc(a / b);
const scale1024 = v => cdiv(v * 5 + 3, 6);
const scale480 = v => cdiv(v * 2 + 1, 3);
const devices = [
  {name: 'v2', W: 800, button: 78, step: 116},
  {name: 'tab5', W: 720, button: 78, step: 116},
  {name: 'w1024', W: 600, button: scale1024(78), step: scale1024(116)},
  {name: 's3', W: 480, button: scale480(78), step: scale480(116)},
];
// The mockup's placement (media-stop/index.html).
const mockup = ({W, button, step}, k, stop) => {
  if (!stop) return cdiv(W, 2) + (k - 2) * step - cdiv(button, 2);
  const spacing = Math.round(step * (W >= 800 ? 0.85 : 0.8));
  return cdiv(W, 2) - cdiv(button, 2) + Math.round((k - 2.5) * spacing);
};

const harness = String.raw`
#include <cstdio>
${devices.map(d => `namespace ${d.name} {
namespace popup_layout { constexpr int kCardWidth = ${d.W}; }
namespace ml {
constexpr int kButton = ${d.button};
constexpr int kStep = ${d.step};
${stopStep[0]}
}
${fn('transport_x')}
}`).join('\n')}
int main() {
${devices.map(d => `  for (int k = 0; k < 6; ++k) std::printf("${d.name} stop %d %d\\n", k, ${d.name}::transport_x(k, true));
  for (int k = 0; k < 5; ++k) std::printf("${d.name} five %d %d\\n", k, ${d.name}::transport_x(k, false));`).join('\n')}
}
`;
const output = compileAndRun({label: 'Media popup Stop placement', harness});
if (output !== null) {
  for (const d of devices) {
    for (let k = 0; k < 6; ++k) {
      assert.match(output, new RegExp(`^${d.name} stop ${k} ${mockup(d, k, true)}$`, 'm'), `${d.name}: Stop row button ${k}`);
    }
    for (let k = 0; k < 5; ++k) {
      assert.match(output, new RegExp(`^${d.name} five ${k} ${mockup(d, k, false)}$`, 'm'), `${d.name}: today's button ${k}`);
    }
    // Shuffle and repeat in today's places on the smaller cards (1 px of
    // rounding at most), clear of the times.
    if (d.W < 800) {
      assert.ok(mockup(d, 0, true) >= mockup(d, 0, false) - 1, `${d.name}: shuffle stays clear of the time`);
      assert.ok(mockup(d, 5, true) <= mockup(d, 4, false) + 1, `${d.name}: repeat stays clear of the time`);
    }
  }
}

// Which buttons show, like Home Assistant's own media card (frontend
// computeMediaControls, user 2026-12-03: "alles zusammenpassen zu HA"):
// shuffle, previous, stop, next and repeat only while playing or paused, each
// with its feature bit; play while paused or idle, pause while playing,
// nothing while off or buffering (media_controls::shown, controls.h, shared
// with the tile). Stop moves the row (right of play), without it the five of
// today. The real apply_extras() runs against stand-ins for LVGL.
const controls = readRepoFile('src/types/media/controls.h');
assert.match(controls, /constexpr uint32_t kStop = 4096;/);
assert.match(popup, /#include "src\/types\/media\/controls\.h"/);
const features = popup.match(/^constexpr uint32_t kFeature\w+ = \d+;$/gm);
const menuViews = popup.match(/^constexpr MediaView kMenuViews\[\] = [^\n]+;$/m);
assert.ok(features && menuViews, 'feature bits and menu views');
const v2 = devices[0];
const extrasHarness = String.raw`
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
struct lv_obj_t { lv_obj_t* parent = nullptr; bool hidden = false; int x = -1; };
lv_obj_t* lv_obj_get_parent(lv_obj_t* o) { return o->parent; }
void lv_obj_set_x(lv_obj_t* o, int x) { o->x = x; }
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
namespace popup_layout { constexpr int kCardWidth = ${v2.W}; }
namespace ml {
constexpr int kButton = ${v2.button};
constexpr int kStep = ${v2.step};
${stopStep[0]}
}
${fn('transport_x')}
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
    std::printf(" play_x=%d\n", buttons[2].x);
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
const extrasOutput = compileAndRun({label: 'Media popup buttons by state', harness: extrasHarness});
if (extrasOutput !== null) {
  const six = mockup(v2, 2, true), five = mockup(v2, 2, false);
  const expect = {
    'playing': `1 1 1 1 1 1 play_x=${six}`, 'paused': `1 1 1 1 1 1 play_x=${six}`,
    'idle': `0 0 1 0 0 0 play_x=${five}`, 'off': `0 0 0 0 0 0 play_x=${five}`,
    'on': `0 0 1 0 0 0 play_x=${five}`, 'buffering': `0 0 0 0 0 0 play_x=${five}`,
    // Unavailable: what the features offer, dimmed (apply_availability).
    'unavailable': `1 1 1 1 1 1 play_x=${six}`,
    'playing-nostop': `1 1 1 0 1 1 play_x=${five}`,
    // An older Bridge (no features, no state): previous, play and next.
    'old-bridge': `0 1 1 0 1 0 play_x=${five}`,
  };
  for (const [name, row] of Object.entries(expect)) {
    assert.match(extrasOutput, new RegExp(`^${name}: ${row}$`, 'm'), `${name}: ${extrasOutput}`);
  }
}

// Built hidden beside play, a normal control button.
const player = fn('build_player');
assert.match(player, /lv_obj_add_flag\(control_button\(ctx, cx\(2\), ml::kTransportTop, "stop", MediaAction::Stop, &ctx->stop_label\),\s*LV_OBJ_FLAG_HIDDEN\);/);
// The volume row keeps today's columns.
assert.match(player, /const int mute_x = cx\(0\) \+ ml::kVolumeInward;/);
assert.match(player, /auto cx = \[&\]\(int k\) \{ return transport_x\(k, false\); \};/);

// The press sends "stop" (the Bridge maps it to media_player.media_stop) and
// shows play at once.
const command = fn('on_media_command');
assert.match(command, /case MediaAction::Stop: \{[\s\S]*?ctx->is_playing = false;[\s\S]*?set_icon\(ctx->play_pause_label, "play"\);\s*mqttPublishMediaCommand\(ctx->entity_id\.c_str\(\), "stop"\);/);

// Dimmed when unavailable, recolored with the card, cleared on rebuild.
for (const name of ['apply_availability', 'reset_player_parts']) {
  assert.match(fn(name), /ctx->stop_label/, `${name} covers the Stop button`);
}
assert.match(popup, /for \(lv_obj_t\* label : \{ctx->shuffle_label, ctx->previous_label, ctx->play_pause_label, ctx->stop_label,\s*ctx->next_label, ctx->repeat_label, ctx->volume_icon_label\}\) \{\s*recolor_button/);

console.log('Media popup Stop (#160): right of play with the stop feature, mockup spacing: PASS');
