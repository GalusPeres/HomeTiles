// Every tile's title stands left beside its icon (issues #156/#169, user
// 2026-12-10): no renderer sets a tile title top right or right-aligned, the
// shared header (tile_header.h corner_title / create) places it, Media shows
// its player's state under its name, and the Web Admin preview follows. Every
// TileType must be listed below with how its title is placed, so a new type
// fails until it is checked.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

const types = [...read('src/types/tile_type.h').matchAll(/^\s*(TILE_[A-Z_]+)\s*=\s*\d+/gm)].map(m => m[1]);
assert.ok(types.length >= 31, 'the TileType list was read');

// How each type places its title. "corner": tile_header::corner_title or the
// shared header beside the disc; "centered": icon over title; "own": the
// user's own alignment (Clock, Text) or a fixed left title; "none": retired
// or no title.
const handling = {
  TILE_EMPTY: ['none'],
  TILE_SENSOR: ['corner', 'src/types/sensor/renderer.cpp'],
  TILE_SCENE: ['centered', 'src/types/scene/renderer.cpp'],
  TILE_KEY: ['none'],
  TILE_FOLDER: ['centered', 'src/types/navigate/renderer.cpp'],
  TILE_SWITCH: ['corner', 'src/types/switch/renderer.cpp'],
  TILE_IMAGE: ['none'],
  TILE_SETTINGS: ['centered', 'src/types/navigate/renderer.cpp'],
  TILE_BACK: ['centered', 'src/types/navigate/renderer.cpp'],
  TILE_CLOCK: ['own', 'src/types/clock/renderer.cpp'],
  TILE_TEXT: ['own', 'src/types/text/renderer.cpp'],
  TILE_COUNTER: ['none'],
  TILE_WEATHER: ['corner', 'src/types/weather/renderer.cpp'],
  TILE_RADAR: ['none'],
  TILE_ENERGY: ['corner', 'src/types/energy/renderer.cpp'],
  TILE_MEDIA: ['corner', 'src/types/media/renderer.cpp'],
  TILE_PIXELANIM: ['own', 'src/types/pixelanim/renderer.cpp'],
  TILE_CLIMATE: ['corner', 'src/types/climate/renderer.cpp'],
  TILE_CAMERA: ['corner', 'src/types/camera/picture.cpp'],
  TILE_COVER: ['corner', 'src/types/cover/renderer.cpp'],
  TILE_BINARY_SENSOR: ['corner', 'src/types/binary_sensor/renderer.cpp'],
  // Number, Select and Date/Time render through the Sensor renderer.
  TILE_NUMBER: ['corner', 'src/types/sensor/renderer.cpp'],
  TILE_SELECT: ['corner', 'src/types/sensor/renderer.cpp'],
  TILE_DATETIME: ['corner', 'src/types/sensor/renderer.cpp'],
  TILE_LOCK: ['corner', 'src/types/device/device_tile.cpp'],
  TILE_ALARM: ['corner', 'src/types/device/device_tile.cpp'],
  TILE_FAN: ['corner', 'src/types/device/device_tile.cpp'],
  TILE_CALENDAR: ['corner', 'src/types/calendar/calendar_tile.cpp'],
  TILE_POWER_FLOW: ['corner', 'src/types/power_flow/renderer.cpp'],
  TILE_VACUUM: ['corner', 'src/types/vacuum/vacuum_tile.cpp'],
  TILE_TIMER: ['corner', 'src/types/timer/renderer.cpp'],
};
assert.deepEqual(types.filter(type => !handling[type]), [], 'every TileType has its title placement listed');

// No title, location or name label top right or right-aligned anywhere in a
// tile renderer (the Clock's and Text's own alignment use variables).
const rightTitle = /lv_obj_align\(\s*[\w.>\-[\]]*(title|location)[\w.>\-[\]]*\s*,\s*LV_ALIGN_TOP_RIGHT|lv_obj_set_style_text_align\(\s*[\w.>\-[\]]*(title|location)[\w.>\-[\]]*\s*,\s*(?:[^;]*\?\s*)?LV_TEXT_ALIGN_RIGHT/;
const renderers = new Set(Object.values(handling).map(([, file]) => file).filter(Boolean));
for (const file of [...renderers, 'src/tiles/runtime/tile_header.h']) {
  assert.ok(!rightTitle.test(read(file)), file + ': no title top right or right-aligned');
}
for (const [type, [how, file]] of Object.entries(handling)) {
  if (how !== 'corner') continue;
  const source = read(file);
  assert.ok(/tile_header::(corner_title|create)\(|LV_TEXT_ALIGN_LEFT/.test(source), type + ': title beside the disc');
}

// The shared helper: left-aligned beside the disc, centred on it; the tall
// header takes it.
const header = read('src/tiles/runtime/tile_header.h');
assert.ok(header.includes('inline lv_obj_t* corner_title(lv_obj_t* card, const Tile& tile, const char* text)') &&
  header.includes('lv_obj_set_style_text_align(title, LV_TEXT_ALIGN_LEFT, 0);') &&
  header.includes('lv_obj_set_pos(title, text_x - pad_x, inset + disc / 2 - lv_font_get_line_height(font) / 2 - pad_y);') &&
  header.includes('if (has_title) header.title = corner_title(card, tile, tile.title.c_str());'),
  'tile_header::corner_title places the title beside the disc');

// Media: name and state from the shared header, the state in the panel's
// words (the same text the popup shows).
const media = read('src/types/media/renderer.cpp');
assert.ok(media.includes('const tile_header::Header header = tile_header::create(card, head, false, 0);') &&
  media.includes('lv_obj_t* state_label = header.state;') && !media.includes('LV_ALIGN_BOTTOM_RIGHT'),
  'Media: name and state line beside the disc');
assert.ok(read('src/tiles/runtime/tile_renderer.cpp').includes(
  'if (widgets.state_label) set_label_text_if_changed(widgets.state_label, media_state_label::text(state));'),
  'Media: the state line follows the player');
const popup = read('src/ui/popups/media/media_popup.cpp');
assert.ok(popup.includes('media_state_label::text(') && !popup.includes('const char* media_state_text('),
  'the popup and the tile share the state words');

// The camera picture: the title beside the circle, on a pill that starts at
// the circle's left edge (head A, b804; no notch, b805).
const cameraHead = read('src/types/camera/picture_layout.h');
assert.ok(cameraHead.includes('out.pill_x = inset;') &&
          cameraHead.includes('out.text_x = inset + disc + 2 * inset;'),
  'Camera: the title beside the circle on its pill');

// Web Admin preview: no tile title rule right-aligned except the Clock's and
// Text's own alignment classes; the shared rule beside the disc.
const css = read('src/web/assets/admin.css');
for (const rule of css.split('}')) {
  const [selector, body = ''] = rule.split('{');
  if (!/tile-title/.test(selector) || !/text-align:\s*right/.test(body)) continue;
  assert.ok(/clock-align-right|text-h-right/.test(selector), 'right-aligned preview title: ' + selector.trim());
}
assert.ok(/\.switch-bar, \.calendar\) > \.tile-title \{[^}]*left:calc\(3 \* var\(--compact-inset, 3px\) \+ var\(--icon-disc-corner, 30px\) - 3px\);[^}]*text-align:left;/.test(css),
  'the preview title beside the disc');
assert.ok(read('src/web/server/render/web_admin_styles.cpp').includes('emit_scaled("corner-title-top", '),
  'the preview takes the panel\'s title top');
console.log('Tile titles: every type left beside its icon, Media with its state, preview alike');
