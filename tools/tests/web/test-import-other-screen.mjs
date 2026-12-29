// A backup from one screen on another (a V2's 1280 x 800 on 1920 x 1080, user
// 2026-12-17): the tiles came along, but their places in the head bar and
// upright layouts only between equal screens, so Home stood empty with every
// tile in the storage. The places are cells, not pixels: a layout comes along
// whenever its grid there holds every place.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8');
const SAVER = 65534;

// The panel after the tiles were written: source view -> its tile here.
function makePage({screen, bar, portrait}) {
  const posts = [];
  const grids = {0: [{type: 1, view_id: 101}, {type: 4, view_id: 102, navigate_target: 31}, {type: 5, view_id: 103}], 31: [{type: 8, view_id: 200}, {type: 18, view_id: 201}]};
  const context = vm.createContext({
    console: {error() {}, warn() {}, log() {}}, setTimeout: () => 0, Promise,
    GRID_COLS: 7, GRID_ROWS: 5, TILES_PER_GRID: 64, MEDIA_TILE_TYPE: 15, MEDIA_TILE_MIN_SPAN: 2, MEDIA_TILE_MIN_SPAN_H: 1.5, MEDIA_TILE_MAX_SPAN: 4, SCREENSAVER_FOLDER_ID: SAVER,
    HEAD_BAR: true, GRID_SHOWN_COLS: bar[0], GRID_SHOWN_ROWS: bar[1], currentTileTab: 'folder0', tabByFolder: {},
    LAYOUTS: {classic: {available: true, screenW: screen[0], screenH: screen[1], cols: 7, rows: 5},
              bar: {available: true, cols: bar[0], rows: bar[1]}, portrait: {available: !!portrait, cols: portrait?.[0], rows: portrait?.[1]}},
    normalizeIconName: value => value, t: key => key, document: {getElementById: () => null},
    fetch: async (url, options) => {
      if (options?.method === 'POST') { posts.push(JSON.parse(options.body)); return {ok: true, status: 200, json: async () => ({success: true})}; }
      const folder = new URL(url, 'http://panel').searchParams.get('folder');
      return {ok: true, status: 200, json: async () => grids[folder]};
    }
  });
  const navigation = read('src/web/admin/folders/navigation.js');
  vm.runInContext(navigation.slice(navigation.indexOf('  function screensaverFirstRow('), navigation.indexOf('  function firstAllowedGridRow(')), context);
  for (const file of ['layout.js', 'import-fit.js', 'import-export.js']) {
    vm.runInContext(read('src/web/admin/tiles/' + file), context, {filename: file});
  }
  vm.runInContext(`importedSlots = [{source: 0, view: 1, target: 0, index: 0}, {source: 0, view: 2, target: 0, index: 1},
    {source: 0, view: 3, target: 0, index: 2}, {source: 7, view: 9, target: 31, index: 1}];`, context);
  return {context, posts, restore: layouts => context.restoreImportLayouts(layouts, {0: 0, 7: 31}, [{sourceIndex: 0, targetIndex: 0, tile: {type: 1}}, {sourceIndex: 4, targetIndex: 1, tile: {type: 5}}])};
}

// A V2: head bar 6 x 4, upright 4 x 6.5; one tile beside the screen (the
// window's storage), the screensaver on the two bottom rows.
const backup = () => ({
  screen_width: 1280, screen_height: 800, active: 'bar',
  places: {
    bar: {0: {1: [5, 3, 1, 1], 3: [6, 0, 1, 1]}, 7: {9: [2, 1, 2, 2]}, [SAVER]: {1: [5, 3.5, 1, 0.5], 5: [0, 2, 2, 2]}},
    portrait: {0: {1: [3, 5.5, 1, 1]}, 7: {9: [0, 1, 2, 2]}, [SAVER]: {1: [3, 6, 1, 0.5]}},
    classic_parked: {}, pages: [7, 0]
  },
  clock: {classic: [588, 273, 96, 72], bar: [561, 252, 96, 72], portrait: [508, 245, 80, 56]}, settings_parked: [false, true, true]
});
const of = (posts, layout) => posts.find(post => post.layout === layout);
const plain = value => JSON.parse(JSON.stringify(value));

// 1. A larger screen: every tile on its cells, pages and clock too.
{
  const page = makePage({screen: [1920, 1080], bar: [9, 5], portrait: [5, 9]});
  assert.equal(await page.restore(backup()), true);
  const bar = of(page.posts, 'bar');
  assert.deepEqual(plain(bar.folders[0]), {101: [5, 3, 1, 1], 103: [9, 0, 1, 1]}, 'on its cells; the stored tile stays beside the larger screen');
  assert.deepEqual(plain(bar.folders[31]), {201: [2, 1, 2, 2]});
  assert.deepEqual(plain(bar.folders[SAVER]), {1: [5, 4.5, 1, 0.5], 2: [0, 3, 2, 2]}, 'the screensaver keeps to the bottom rows');
  assert.deepEqual(plain(bar.pages), [31, 0]);
  assert.deepEqual(plain(bar.clock), [561, 252, 96, 72]);
  assert.equal(bar.settings_parked, true);
  assert.deepEqual(plain(of(page.posts, 'portrait').folders[SAVER]), {1: [3, 8.5, 1, 0.5]});
  assert.deepEqual(plain(of(page.posts, 'classic').clock), [588, 273, 96, 72]);
}
// 2. The same screen: exactly as exported.
{
  const page = makePage({screen: [1280, 800], bar: [6, 4], portrait: [4, 6.5]});
  await page.restore(backup());
  assert.deepEqual(plain(of(page.posts, 'bar').folders), {0: {101: [5, 3, 1, 1], 103: [6, 0, 1, 1]}, 31: {201: [2, 1, 2, 2]},
                                                          [SAVER]: {1: [5, 3.5, 1, 0.5], 2: [0, 2, 2, 2]}});
}
// 3. A smaller screen that cannot hold it takes the tiles into the places it
// has (test-import-smaller-screen.mjs); the stored tile stays beside it.
{
  const page = makePage({screen: [480, 480], bar: [3, 3]});
  assert.equal(await page.restore(backup()), true);
  const bar = of(page.posts, 'bar');
  assert.deepEqual(plain(bar.folders), {0: {101: [0, 0, 1, 1], 103: [3, 0, 1, 1]}, 31: {201: [0, 0, 2, 2]},
                                        [SAVER]: {1: [2, 1, 1, 0.5], 2: [0, 1, 2, 2]}});
  assert.deepEqual(plain(bar.pages), [31, 0]);
  assert.deepEqual(plain(bar.clock), [561, 252, 96, 72]);
}
// 4. A screen this version does not know: new backups say their grids.
{
  const other = {...backup(), screen_width: 1600, screen_height: 900};
  const page = makePage({screen: [1920, 1080], bar: [9, 5], portrait: [5, 9]});
  await page.restore(other);
  assert.equal(of(page.posts, 'bar').folders, undefined, 'nothing to go by');
  const told = makePage({screen: [1920, 1080], bar: [9, 5], portrait: [5, 9]});
  await told.restore({...other, grids: {bar: [6, 4], portrait: [4, 6.5]}});
  assert.deepEqual(plain(of(told.posts, 'bar').folders[0]), {101: [5, 3, 1, 1], 103: [9, 0, 1, 1]});
}
assert.match(read('src/web/admin/tiles/import-export.js'), /grids: \{bar: \[LAYOUTS\.bar\?\.cols, LAYOUTS\.bar\?\.rows\], portrait: \[LAYOUTS\.portrait\?\.cols, LAYOUTS\.portrait\?\.rows\]\}/);
console.log('ok - a backup keeps its arrangement on every screen that holds it');
