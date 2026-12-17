// An export names its panel (issue #194): several panels of one model gave
// files that could not be told apart ("waveshare_tiles_<time>.json" on every
// board). Home's own title, the model and the start of the device ID go into
// the name; the ID's end is the vendor part of the MAC, equal on many boards.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8');

const AUTO = 'Zuhause';
// The page of a panel: `title` is what the head bar tab's field holds, null
// without a head bar (the classic layout has no such field).
async function exportName({title = null, model = 'Waveshare Touch LCD 8', id = '9C3F12A0ED30'} = {}) {
  const names = [];
  const notes = [];
  const fields = title === null ? {} : {
    folder0_head_tile_title: {id: 'folder0_head_tile_title', value: title},
    folder0_head_tile_title_auto: {dataset: {autoTitle: AUTO}}
  };
  const context = vm.createContext({
    console: {error() {}, warn() {}, log() {}}, setTimeout: () => 0, clearTimeout() {}, Promise,
    URL: class extends URL { static createObjectURL() { return 'blob:export'; } static revokeObjectURL() {} },
    Blob: class {}, SCREENSAVER_FOLDER_ID: 65534,
    LAYOUTS: {classic: {screenW: 1280, screenH: 800}},
    PANEL_MODEL: model, PANEL_ID: id,
    normalizeMdiIconName: value => value, t: key => key,
    ssClamp: (value, min, max) => Math.max(min, Math.min(max, Number(value))),
    showNotification: text => notes.push(text),
    document: {
      getElementById: key => fields[key] || null,
      querySelector: selector => (selector === 'textarea.home-head-title' ? fields.folder0_head_tile_title || null : null),
      querySelectorAll: () => [], addEventListener() {},
      createElement: () => ({click() { names.push(this.download); }, remove() {}}), body: {appendChild() {}}
    },
    fetch: async url => ({ok: true, json: async () => (url === '/api/folders' ? [] : url === '/api/screensaver' ? {success: true}
      : url === '/api/layouts' ? {success: true} : [])})
  });
  vm.runInContext(read('src/web/admin/settings/display-borders.js'), context, {filename: 'display-borders.js'});
  vm.runInContext(read('src/web/admin/tiles/import-export.js'), context, {filename: 'import-export.js'});
  await context.exportTilesConfig();
  assert.deepEqual(notes, ['exportCreated']);
  assert.equal(names.length, 1);
  return names[0];
}
const TIME = String.raw`\d{4}-\d\d-\d\d_\d\d-\d\d-\d\d\.json$`;
const matches = (name, start) => assert.match(name, new RegExp('^' + start + '_' + TIME, 'u'));

// 1. Home's own title names the panel.
matches(await exportName({title: 'Küche'}), 'hometiles_Küche_Waveshare-Touch-LCD-8_9C3F');
// 2. Automatic ("Home" in the panel's language) or no head bar: model and ID.
matches(await exportName({title: AUTO}), 'hometiles_Waveshare-Touch-LCD-8_9C3F');
matches(await exportName({title: ''}), 'hometiles_Waveshare-Touch-LCD-8_9C3F');
matches(await exportName(), 'hometiles_Waveshare-Touch-LCD-8_9C3F');
// 3. Two panels of one model with the same title still differ.
const start = name => name.replace(new RegExp('_' + TIME), '');
assert.notEqual(start(await exportName({title: 'Flur', id: '9C3F12A0ED30'})), start(await exportName({title: 'Flur', id: '51B712A0ED30'})));
// 4. Nothing a file system refuses, no path, no empty parts.
matches(await exportName({title: ' ../Bad: "1.OG" / Süd\\ '}), 'hometiles_Bad-1-OG-Süd_Waveshare-Touch-LCD-8_9C3F');
matches(await exportName({title: 'Кухня'}), 'hometiles_Кухня_Waveshare-Touch-LCD-8_9C3F');
matches(await exportName({title: '***'}), 'hometiles_Waveshare-Touch-LCD-8_9C3F');
// 5. The time is the browser's own, not UTC.
{
  const name = await exportName();
  const [, date, time] = name.match(/_(\d{4}-\d\d-\d\d)_(\d\d-\d\d-\d\d)\.json$/);
  const shown = new Date(`${date}T${time.replaceAll('-', ':')}`).getTime();
  assert.ok(Math.abs(Date.now() - shown) < 5000, 'local time in the name');
}
// 6. The page brings both values.
const scripts = read('src/web/server/render/web_admin_scripts.cpp');
assert.match(scripts, /const PANEL_MODEL = "[\s\S]{0,120}Device::displayName\(\)/);
assert.match(scripts, /const PANEL_ID = "[\s\S]{0,160}device_id/);
console.log('ok - an export names its panel');
