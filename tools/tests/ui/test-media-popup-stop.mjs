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

// Shown only with the player's stop bit; then the row moves (stop third from
// the left, right of play), without it the five of today.
assert.match(popup, /constexpr uint32_t kFeatureStop = 4096;/);
const extras = fn('apply_extras');
assert.match(extras, /const bool stop = known && \(f & kFeatureStop\);\s*set_shown\(button\(ctx->stop_label\), stop\);/);
assert.match(extras, /lv_obj_t\* const row\[\] = \{ctx->shuffle_label, ctx->previous_label, ctx->play_pause_label, ctx->stop_label,\s*ctx->next_label, ctx->repeat_label\};/);
assert.match(extras, /if \(i == 3 && !stop\) continue;\s*if \(lv_obj_t\* btn = button\(row\[i\]\)\) lv_obj_set_x\(btn, transport_x\(k, stop\)\);/);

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
