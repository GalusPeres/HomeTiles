// The Media tile's, its popup's and the Web Admin preview's transport buttons
// follow Home Assistant's own media card (frontend src/data/media-player.ts
// computeMediaControls; user 2026-12-03: an idle player showed every button,
// "es soll halt schon alles zusammenpassen zu HA"): shuffle, previous, stop,
// next and repeat only while playing or paused, play while paused or idle,
// pause while playing, play/pause while "on", nothing while off, standby,
// buffering or unknown. An older Bridge without features keeps previous, play
// and next; an unavailable player shows what its features offer, dimmed.
// The real media_controls::shown() (device) and mediaPreviewControls()
// (preview) run against the same table.
import assert from 'node:assert/strict';

import {readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const controls = readRepoFile('src/types/media/controls.h');
const previewSource = readRepoFile('src/types/media/admin.js');
// A function of media/admin.js up to its closing brace at its own indent.
const extractFunction = (name, source) => {
  const start = source.indexOf('  function ' + name + '(');
  assert.ok(start >= 0, name);
  const end = source.indexOf('\n  }\n', start);
  assert.ok(end > start, name + ' end');
  return source.slice(start, end + 4);
};

const PAUSE = 1, PREVIOUS = 16, NEXT = 32, STOP = 4096, PLAY = 16384, SHUFFLE = 32768, REPEAT = 262144;
const ALL = PAUSE | PREVIOUS | NEXT | STOP | PLAY | SHUFFLE | REPEAT;
// Home Assistant's card for these features (assumed_state aside), in the
// order shuffle, previous, play/pause, stop, next, repeat.
const cases = [
  ['playing', ALL, '111111'], ['paused', ALL, '111111'], ['idle', ALL, '001000'],
  ['on', ALL, '001000'], ['off', ALL, '000000'], ['standby', ALL, '000000'],
  ['buffering', ALL, '000000'], ['unknown', ALL, '000000'], ['Playing', ALL, '111111'],
  // Playing without pause: no pause button, stop instead (HA).
  ['playing', ALL & ~PAUSE, '110111'],
  ['paused', PLAY | PAUSE, '001000'], ['idle', PAUSE | PREVIOUS | NEXT, '000000'],
  ['on', PAUSE, '001000'],
  // Unavailable or no state yet: by the features (the callers dim it).
  ['unavailable', PREVIOUS | PLAY | NEXT, '011010'], ['', ALL, '111111'],
];

const harness = String.raw`
#include <cstdio>
${controls.replace('#pragma once', '')}
int main() {
  struct Case { const char* state; bool has; unsigned features; };
  const Case cases[] = {
${cases.map(([state, features]) => `    {"${state}", true, ${features}u},`).join('\n')}
    {"idle", false, 0u},
  };
  for (const Case& c : cases) {
    const media_controls::Shown s = media_controls::shown(c.state, c.has, c.features);
    std::printf("%s/%d/%u: %d%d%d%d%d%d\n", c.state, c.has ? 1 : 0, c.features, s.shuffle, s.previous, s.play_pause,
                s.stop, s.next, s.repeat);
  }
}
`;
const output = compileAndRun({label: 'Media controls by state', harness});
if (output !== null) {
  for (const [state, features, expected] of cases) {
    assert.match(output, new RegExp(`^${state}/1/${features}: ${expected}$`, 'm'), `device ${state}/${features}`);
  }
  // An older Bridge: previous, play and next whatever the state.
  assert.match(output, /^idle\/0\/0: 011010$/m, 'device, older Bridge');
}

// The preview: the same table for its previous, play/pause and next, with
// the features read from the cached payload.
const preview = new Function(`${extractFunction('mediaPreviewText', previewSource)}
${extractFunction('parseMediaPreviewPayload', previewSource)}
${extractFunction('mediaPreviewControls', previewSource)}
return {parseMediaPreviewPayload, mediaPreviewControls};`)();
for (const [state, features, expected] of cases) {
  const parsed = preview.parseMediaPreviewPayload(JSON.stringify({state, supported_features: features}));
  const shown = preview.mediaPreviewControls(parsed);
  const row = [shown.previous, shown.playPause, shown.next].map(Number).join('');
  assert.equal(row, expected[1] + expected[2] + expected[4], `preview ${state}/${features}`);
}
for (const raw of ['{"state":"idle"}', 'idle', '']) {
  const shown = preview.mediaPreviewControls(preview.parseMediaPreviewPayload(raw));
  assert.deepEqual(shown, {previous: true, playPause: true, next: true}, `preview without features: ${raw}`);
}
const apply = extractFunction('applyMediaPreview', previewSource);
assert.match(apply, /const shown = mediaPreviewControls\(state\);/);
assert.match(apply, /\[-sideOffset, 'skip-previous', false, shown\.previous\][\s\S]*?\[0, playing \? 'pause' : 'play', true, shown\.playPause\], \[sideOffset, 'skip-next', false, shown\.next\]\]\) \{\s*if \(!visible\) continue;/);
// A narrow tile with the extra controls spreads the five buttons evenly
// (tile_extras.cpp build); otherwise previous/next keep the button side.
assert.match(apply, /const step = Math\.trunc\(\(cardW - 2 \* edge - L\.button\) \/ 4\);\s*const sideOffset = \(\(Number\(tile\?\.key_code\) \|\| 0\) & 3\) && step < L\.buttonSide \? step : L\.buttonSide;/);

// The tile: its state update hides the buttons the rule leaves out, with the
// features from the same payload (no copy of the payload).
const renderer = readRepoFile('src/tiles/runtime/tile_renderer.cpp');
assert.match(renderer, /#include "src\/types\/media\/controls\.h"/);
const update = renderer.slice(renderer.indexOf('void update_media_tile_state('), renderer.indexOf('void queue_media_tile_update('));
assert.match(update, /extract_json_number_field_cstr\(payload_start, "supported_features", features\)/);
assert.match(update, /media_controls::shown\(state\.c_str\(\), has_features,/);
assert.match(update, /const bool shown_flags\[\] = \{shown\.previous, shown\.play_pause, shown\.next\};\s*lv_obj_t\* const controls\[\] = \{widgets\.previous_label, widgets\.play_pause_label, widgets\.next_label\};/);
assert.match(update, /if \(shown_flags\[i\]\) lv_obj_remove_flag\(button, LV_OBJ_FLAG_HIDDEN\);\s*else lv_obj_add_flag\(button, LV_OBJ_FLAG_HIDDEN\);/);

// The popup takes the same rule (its own test runs apply_extras).
assert.match(readRepoFile('src/ui/popups/media/media_popup.cpp'),
  /const media_controls::Shown shown = media_controls::shown\(x\.state\.c_str\(\), known, f\);/);

console.log('Media controls by state like Home Assistant (tile, popup, preview): PASS');
