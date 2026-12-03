// Issue #158: a Sensor tile can be set to open no popup at all ("Never"),
// for a value whose history helps nobody (departure times). The mode is kept
// in the V7 popup byte as 2, only for Sensor tiles; every other type keeps
// long or short press. The tile then registers no popup callback and is no
// popup target of the View select.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';

import { repoRoot } from '../../lib/admin-source.mjs';
import { compileAndRun } from '../../lib/cpp-host.mjs';
import { cppFunctionDefinitions } from '../../lib/cpp-source.mjs';

const read = (relative) => fs.readFileSync(path.join(repoRoot, relative), 'utf8').replace(/\r\n/g, '\n');
const header = read('src/tiles/config/tile_config.h');
const definition = (name) => {
  const found = cppFunctionDefinitions(header).find((entry) => entry.name === name);
  assert.ok(found, `tile_config.h must define ${name}`);
  return found.source;
};
const enumBlock = (name) => {
  const match = header.match(new RegExp(`enum ${name} : uint8_t \\{[\\s\\S]*?\\};`));
  assert.ok(match, `tile_config.h must declare ${name}`);
  return match[0];
};

// ---- The real mode accessors ------------------------------------------------
const harness = String.raw`
#include <cstdint>
#include <cstdio>
enum { TILE_SENSOR = 1, TILE_WEATHER = 7, TILE_SWITCH = 8, TILE_NUMBER = 21 };
struct Tile { int type = 0; uint8_t popup_open_mode = 0; uint8_t key_code = 0; uint8_t key_modifier = 0; };
${enumBlock('TilePopupOpenMode')}
${enumBlock('SwitchPopupOpenModeStorage')}
static inline bool tileTypeStoresPopupModeDirectly(int type) { return type != TILE_SWITCH; }
${definition('tileTypeAllowsNoPopup')}
${definition('getTilePopupOpenMode')}
${definition('setTilePopupOpenMode')}
int main() {
  const int types[] = {TILE_SENSOR, TILE_NUMBER, TILE_WEATHER, TILE_SWITCH};
  const char* names[] = {"sensor", "number", "weather", "switch"};
  for (int t = 0; t < 4; ++t) {
    for (int mode = 0; mode < 3; ++mode) {
      Tile tile; tile.type = types[t];
      setTilePopupOpenMode(tile, static_cast<uint8_t>(mode));
      std::printf("%s %d %d\n", names[t], mode, getTilePopupOpenMode(tile));
    }
    // A stored 2 read by a type that does not allow it is a long press.
    Tile stored; stored.type = types[t]; stored.popup_open_mode = 2;
    if (types[t] != TILE_SWITCH) std::printf("%s stored2 %d\n", names[t], getTilePopupOpenMode(stored));
  }
}
`;
const output = compileAndRun({ label: 'Sensor popup mode Never', harness });
if (output !== null) {
  const seen = Object.fromEntries(output.trim().split('\n').map((line) => {
    const [type, mode, result] = line.split(' ');
    return [`${type} ${mode}`, Number(result)];
  }));
  // long 0, short 1, never 2
  assert.deepEqual([seen['sensor 0'], seen['sensor 1'], seen['sensor 2']], [0, 1, 2], 'Sensor keeps all three');
  for (const type of ['number', 'weather', 'switch']) {
    assert.deepEqual([seen[`${type} 0`], seen[`${type} 1`], seen[`${type} 2`]], [0, 1, 0],
      `${type} keeps long or short press only`);
  }
  assert.equal(seen['sensor stored2'], 2);
  assert.equal(seen['number stored2'], 0);
  assert.equal(seen['weather stored2'], 0);
}

// ---- Storage: the V7 byte keeps 2 for a Sensor tile ------------------------
const config = read('src/tiles/config/tile_config.cpp');
assert.match(config, /out\.popup_open_mode = tileTypeStoresPopupMode\(in\.type\) \? getTilePopupOpenMode\(in\)/,
  'Packing stores the mode as the accessor reads it, Never included');
assert.match(config, /mode == TILE_POPUP_OPEN_SHORT_PRESS \|\|\s*\(mode == TILE_POPUP_OPEN_NEVER && tileTypeAllowsNoPopup\(out\.type\)\)/,
  'Unpacking reads Never back for the types that allow it');

// ---- The tile, the View select, the request handler ------------------------
const renderer = read('src/types/sensor/renderer.cpp');
assert.match(renderer, /if \(popup_mode != TILE_POPUP_OPEN_NEVER\) \{[\s\S]*?lv_obj_add_event_cb\(card, sensor_popup_click_cb, popup_event, data\);\s*\}/,
  'A Never tile registers no popup callback');
assert.equal((renderer.match(/sensor_popup_click_cb, /g) || []).length, 1, 'One place adds the popup callback');
const navigation = read('src/ui/navigation/view_navigation.cpp');
const supported = navigation.slice(navigation.indexOf('bool popupSupported('), navigation.indexOf('bool fullScreenSupported('));
assert.match(supported, /if \(getTilePopupOpenMode\(tile\) == TILE_POPUP_OPEN_NEVER\) return false;/,
  'A tile without a popup is no View select popup target');
const handler = read('src/types/sensor/web_handler.cpp');
assert.match(handler, /requested == TILE_POPUP_OPEN_NEVER\s*\? TILE_POPUP_OPEN_NEVER/);

// ---- Web Admin choice and its text in every language -----------------------
const html = read('src/types/sensor/web_html.cpp');
assert.match(html, /\{\{"0", tr\.long_press\}, \{"1", tr\.short_press\}, \{"2", tr\.popup_never\}\};\s*append_switch_choice\(html, tab_id, "sensor_popup_open_mode", tr\.popup_open, presses, 3\);/);
assert.match(read('src/core/i18n/i18n.h'), /const char\* long_press;\n(?:\s*\/\/[^\n]*\n)*\s*const char\* popup_never;/);
const i18n = read('src/core/i18n/i18n.cpp');
// [long press, never] per language; Never sits right after the long press.
const expected = {
  De: ['Long Press', 'Nie'], En: ['Long Press', 'Never'], Fr: ['Appui long', 'Jamais'],
  Pl: ['Długie naciśnięcie', 'Nigdy'], Cs: ['Dlouhé stisknutí', 'Nikdy'],
  Es: ['Pulsación larga', 'Nunca'], Sk: ['Dlhé stlačenie', 'Nikdy'],
  Ru: ['Долго', 'Никогда'],
  It: ['Pressione prolungata', 'Mai'],
};
const tables = [...i18n.matchAll(/^static const Strings kStrings(\w+) = \{\n([\s\S]*?)\n\};/gm)];
assert.equal(tables.length, Object.keys(expected).length, 'every language');
for (const [, code, body] of tables) {
  const [longPress, never] = expected[code];
  const lines = body.split('\n').map((line) => line.trim());
  // The long press right before the value Y offset (the popup trigger group).
  const offset = lines.findIndex((line, index) => line === `"${longPress}",` && /-100/.test(lines[index + 2] || ''));
  assert.ok(offset >= 0, `${code}: the popup trigger entries`);
  assert.equal(lines[offset + 1], `"${never}",`, `${code}: Never after the long press`);
}

console.log('Sensor popup mode Never (#158): PASS');
