// The import writes a tile with its type's own form fields. A field the
// type's request handler reads but the import never sends comes back as its
// default, without any message: the Climate tile lost what its header shows
// (climate_view), the screensaver clock its classic place (user 2026-12-17).
// Every tile type is imported here by the real code, and every field its
// handler (src/types/<type>/) reads has to be in the request. A new type or a
// new field fails until the import carries it.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8');

// Tile type -> the folder of its handler; the types without fields of their
// own say so.
const FOLDERS = {
  0: null, 1: 'sensor', 2: 'scene', 4: 'navigate', 5: 'switch', 7: null, 8: null, 9: 'clock', 10: 'text', 12: 'weather',
  14: 'energy', 15: 'media', 16: 'pixelanim', 17: 'climate', 18: 'camera', 19: 'cover', 20: 'binary_sensor', 21: 'number',
  22: 'select', 23: 'datetime', 24: 'device', 25: 'device', 26: 'device', 27: 'calendar', 28: 'power_flow', 29: 'device', 30: 'timer'
};
// The enum's values; a retired one keeps its number but has no tile.
const declaration = read('src/types/tile_type.h').match(/enum TileType[^{]*\{([\s\S]*?)\};/);
assert.ok(declaration, 'tile_type.h declares TileType');
const types = Object.fromEntries(declaration[1].split('\n').filter(line => !/retired/.test(line))
  .map(line => line.match(/(TILE_[A-Z_]+)\s*=\s*(\d+)/)).filter(Boolean).map(([, name, id]) => [Number(id), name]));
assert.ok(Object.keys(types).length >= 27, `found only ${Object.keys(types).length} tile types`);

// Fields a handler reads that an import rightly leaves out.
const NOT_CARRIED = {
  // The same value under the name of the Sensor tile: the handler takes it
  // only when the type's own field is missing.
  14: ['sensor_entity'], 17: ['sensor_gauge_min'], 27: ['sensor_entity'],
  // One handler serves four types; these belong to one of them each.
  24: ['bar_orientation', 'vacuum_every', 'vacuum_layout', 'vacuum_map'],
  25: ['bar_orientation', 'vacuum_every', 'vacuum_layout', 'vacuum_map'],
  26: ['vacuum_every', 'vacuum_layout', 'vacuum_map'],
  29: ['bar_orientation']
};

const handlerFields = folder => {
  const dir = path.join(root, 'src/types', folder);
  const text = fs.readdirSync(dir).filter(name => /\.(cpp|h)$/.test(name)).map(name => fs.readFileSync(path.join(dir, name), 'utf8')).join('\n');
  return [...new Set([...text.matchAll(/\b(?:arg|hasArg)\("([a-z_0-9]+)"\)/g)].map(m => m[1]))].sort();
};

// A stored tile with every field GET /api/tiles reports set to something
// that is not its default.
const fields = [...new Set([...read('src/web/server/handlers/web_admin_tiles.cpp')
  .match(/auto appendTileJson = [\s\S]*?\n  \};/)[0].matchAll(/\\"([a-z_]+)\\":/g)].map(m => m[1]))];
const sample = type => Object.assign(Object.fromEntries(fields.map(name => [name, 1])),
  {type, layout_hidden: false, title: 'T', icon_name: 'cog', icon_colors: '', sensor_entity: 'sensor.a', scene_alias: 'scene.a',
   key_macro: 'x', col: 0, row: 0, span_w: 2, span_h: 2, weather_temperature_sensor: 'sensor.t', weather_humidity_sensor: 'sensor.h',
   flow_entities: 'sensor.f', camera_entries: 'camera.a', vacuum_map: 'camera.m', sensor_unit: 'W'});

const sent = [];
const context = vm.createContext({
  console: {error() {}, warn() {}, log() {}}, FormData, Promise, setTimeout: () => 0,
  GRID_COLS: 7, GRID_ROWS: 5, TILES_PER_GRID: 64, MEDIA_TILE_TYPE: 15, MEDIA_TILE_MIN_SPAN: 2, MEDIA_TILE_MIN_SPAN_H: 1.5, MEDIA_TILE_MAX_SPAN: 4,
  SCREENSAVER_FOLDER_ID: 65534, tabByFolder: {0: 'folder0'}, currentTileTab: 'folder0', firstAllowedGridRow: () => 0,
  normalizeIconName: value => String(value || ''), ssClamp: (value, min, max) => Math.max(min, Math.min(max, Number(value))),
  devicePreviewKind: type => ({24: 'lock', 25: 'alarm', 26: 'fan', 29: 'vacuum'})[type],
  getClimateLayoutPayload: value => value || 0,
  t: key => key, document: {getElementById: () => null, querySelector: () => null, querySelectorAll: () => [], addEventListener() {}},
  window: {addEventListener() {}},
  fetch: async (url, options) => { sent.push([...options.body.keys()]); return {ok: true, status: 200, json: async () => ({success: true})}; }
});
// The types' own scripts with the lists and readers the import uses.
for (const file of ['src/types/calendar/admin.js', 'src/types/camera/admin.js', 'src/types/power_flow/admin.js',
                    'src/web/admin/tiles/layout.js', 'src/web/admin/tiles/import-export.js']) {
  vm.runInContext(read(file), context, {filename: file});
}

const missing = [];
for (const [id, name] of Object.entries(types)) {
  const type = Number(id);
  assert.ok(type in FOLDERS, `${name} (${type}) is new: name its handler here`);
  if (!FOLDERS[type]) continue;
  sent.length = 0;
  await context.postTile(0, 1, sample(type));
  const keys = new Set(sent[0]);
  for (const field of handlerFields(FOLDERS[type])) {
    if (!keys.has(field) && !(NOT_CARRIED[type] || []).includes(field)) missing.push(`${name}: ${field}`);
  }
}
assert.deepEqual(missing, [], 'the import sends every field a tile type stores');
console.log(`ok - the import carries every field of ${Object.keys(types).length} tile types`);
