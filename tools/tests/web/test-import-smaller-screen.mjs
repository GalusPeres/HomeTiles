// A backup from a large panel on a smaller one (V2, 7 x 5 cells, to the
// Guition S3, 4 x 4): the import stopped at the first tile beside the grid
// ("... has no room"), and a layout that did not fit was left out, so its
// tiles lay unseen in the storage. Now every page is fitted into the smaller
// grid: what lies on it stays, the rest fills the free places, what has no
// room goes to the storage and the last line says how many. Folders and the
// Settings tile are always on the screen (the panel refuses a layout without
// them). A backup without places for the shown layout (made by hand, or older
// than the head bar) shows its tiles, too (issue #186).
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8');
const navigation = read('src/web/admin/folders/navigation.js');
const FIRST_ROW = navigation.slice(navigation.indexOf('  function isScreensaverTileTab('), navigation.indexOf('  function restoreCurrentTileSelectionUi('));
const SAVER = 65534;
const plain = value => JSON.parse(JSON.stringify(value));

// The grids of the boards (grid_layout.h, web_admin_scripts.cpp LAYOUTS).
const V2 = {screen: [1280, 800], classic: [7, 5], bar: [6, 4], portrait: [4, 6.5]};
const S3 = {screen: [480, 480], classic: [4, 4], bar: [3, 3]};
const JC = {screen: [1024, 600], classic: [6, 4], bar: [5, 3], portrait: [3, 6]};
const HALF = [1, 2, 4, 5, 7, 8, 9, 10, 14, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 29];
const over = (a, b) => a.col < b.col + b.span_w && b.col < a.col + a.span_w && a.row < b.row + b.span_h && b.row < a.row + a.span_h;

// A panel with the rules of handleSaveTiles, handleSaveLayouts and readFolderPlaces.
function makePanel(board, active) {
  const [COLS, ROWS] = board.classic, COUNT = Math.min(COLS * ROWS * 2, 64);
  const empty = () => ({type: 0, title: '', icon_name: '', bg_color: 0, col: 0, row: 0, span_w: 1, span_h: 1});
  const panel = {board, active, COUNT, folders: [{id: 0, parent_id: 0, name: 'Home', icon_name: 'home'}], nextFolder: 1, nextView: 1,
                 grids: {0: Array.from({length: COUNT}, empty), [SAVER]: Array.from({length: COUNT}, empty)},
                 places: {bar: {}, portrait: {}, classic_parked: {}, pages: []}, errors: []};
  const put = (folder, index, tile) => (panel.grids[folder][index] = {...empty(), ...tile, view_id: tile.view_id || panel.nextView++});
  panel.createFolder = (parent, name) => {
    const id = panel.nextFolder++;
    panel.folders.push({id, parent_id: parent, name, icon_name: 'folder'});
    panel.grids[id] = Array.from({length: COUNT}, empty);
    put(id, 0, {type: 8, icon_name: 'arrow-left'});
    return id;
  };
  panel.put = put;
  const answer = (status, body) => {
    if (status !== 200) panel.errors.push(body.error);
    return {ok: status === 200, status, json: async () => body};
  };
  panel.fetch = async (url, options = {}) => {
    const u = new URL(url, 'http://panel');
    if (u.pathname === '/api/folders') return answer(200, plain(panel.folders));
    if (u.pathname === '/api/screensaver') return answer(200, {success: true, screen_width: board.screen[0], screen_height: board.screen[1], grid_cols: COLS, grid_rows: ROWS});
    if (u.pathname === '/api/layouts' && options.method !== 'POST') return answer(200, {success: true, stored: active, places: plain(panel.places), settings: {parked: [false, false, false], hidden: false}});
    if (u.pathname === '/api/tiles' && options.method !== 'POST') return answer(200, plain(panel.grids[Number(u.searchParams.get('folder'))]));
    if (u.pathname === '/api/tiles') {
      const fd = options.body, folder = Number(fd.get('folder')), index = Number(fd.get('index')), type = Number(fd.get('type'));
      const rect = Object.fromEntries(['col', 'row', 'span_w', 'span_h'].map(key => [key, Number(fd.get(key))]));
      const hidden = type !== 0 && fd.get('layout_hidden') === '1', grid = panel.grids[folder];
      if (index >= COUNT) return answer(400, {success: false, error: 'Bad index'});
      if (type && (rect.span_w < 1 || rect.span_h < (HALF.includes(type) ? 0.5 : 1) || rect.col + rect.span_w > COLS || rect.row + rect.span_h > ROWS)) return answer(400, {success: false, error: 'Unsupported tile size ' + fd.get('title')});
      if (type && !hidden && grid.some((other, i) => i !== index && other.type && !other.layout_hidden && over(rect, other))) return answer(409, {success: false, error: 'Tile overlaps ' + fd.get('title')});
      if (!type) { grid[index] = empty(); return answer(200, {success: true}); }
      const before = grid[index], tile = {type, title: fd.get('title') || '', ...rect, ...(hidden ? {layout_hidden: true} : {}),
        ...([7, 8].includes(type) && before.type === type ? {view_id: before.view_id} : {})};
      if (type === 4) tile.navigate_target = panel.createFolder(folder, tile.title);
      put(folder, index, tile);
      return answer(200, {success: true, ...(type === 4 ? {navigate_target: tile.navigate_target} : {})});
    }
    if (u.pathname === '/api/layouts') {
      const request = JSON.parse(options.body), key = request.layout, [cols, rows] = board[key];
      const pages = (request.pages || panel.places.pages).filter(Boolean);
      for (const [folderKey, places] of Object.entries(request.folders || {})) {
        const folder = Number(folderKey), shown = [];
        for (const [view, place] of Object.entries(places)) {
          const tile = folder === SAVER ? panel.grids[SAVER][Number(view) - 1] : panel.grids[folder].find(entry => entry.type && entry.view_id === Number(view));
          if (!tile) continue;
          if (folder === 0 && tile.type === 4 && pages.includes(tile.navigate_target)) continue;
          const [col, row, span_w, span_h] = place, p = {col, row, span_w, span_h};
          if (![col, row, span_w, span_h].every(value => Number.isInteger(value * 2))) return answer(409, {success: false, error: 'Invalid place'});
          if (col < 0 || row < 0 || col + span_w > cols || row + span_h > rows) continue;
          if (span_w < 1 || (span_h < 1 && !HALF.includes(tile.type))) return answer(409, {success: false, error: 'Unsupported tile size'});
          if (shown.some(other => over(p, other))) return answer(409, {success: false, error: 'Tile overlaps'});
          if (folder === SAVER && row < rows - (key === 'portrait' ? 3 : 2)) return answer(409, {success: false, error: 'Invalid place'});
          shown.push({...p, view: Number(view)});
        }
        for (const tile of panel.grids[folder]) {
          if (tile.type !== 4 || (folder === 0 && pages.includes(tile.navigate_target))) continue;
          if (!shown.some(entry => entry.view === tile.view_id)) return answer(409, {success: false, error: 'Folder without place'});
        }
        panel.places[key][folder] = places;
      }
      if (request.pages) panel.places.pages = request.pages;
      return answer(200, {success: true});
    }
    throw new Error('unexpected request ' + url);
  };
  // What the panel shows of a folder in a layout: {title: "col,row w x h"}.
  panel.shows = (folder, key = active) => {
    const [cols, rows] = board[key];
    return Object.fromEntries(panel.grids[folder].map((tile, index) => {
      const p = key === 'classic' ? (tile.layout_hidden ? null : [tile.col, tile.row, tile.span_w, tile.span_h])
        : panel.places[key][folder]?.[folder === SAVER ? index + 1 : tile.view_id];
      return tile.type && tile.type !== 8 && p && p[0] + p[2] <= cols && p[1] + p[3] <= rows ? [tile.title || String(tile.type), `${p[0]},${p[1]} ${p[2]}x${p[3]}`] : null;
    }).filter(Boolean));
  };
  panel.folder = name => panel.folders.find(folder => folder.name === name).id;
  return panel;
}

function loadPage(panel) {
  const {board, active} = panel, notifications = [], reloads = [];
  const layout = key => ({available: !!board[key], cols: board[key]?.[0], rows: board[key]?.[1], screenW: board.screen[0], screenH: board.screen[1]});
  const context = vm.createContext({
    console: {error: (...text) => panel.errors.push(text.join(' ')), warn() {}, log() {}}, URL, FormData, Promise,
    setTimeout: (run, ms) => { reloads.push(ms); return 0; },
    HEAD_BAR: active !== 'classic', GRID_SHOWN_COLS: board[active][0], GRID_SHOWN_ROWS: board[active][1], ACTIVE_LAYOUT: active,
    GRID_COLS: board.classic[0], GRID_ROWS: board.classic[1], TILES_PER_GRID: panel.COUNT, MEDIA_TILE_TYPE: 15, MEDIA_TILE_MIN_SPAN: 2, MEDIA_TILE_MIN_SPAN_H: 1.5, MEDIA_TILE_MAX_SPAN: 4,
    LAYOUTS: {classic: layout('classic'), bar: layout('bar'), portrait: layout('portrait')},
    SCREENSAVER_FOLDER_ID: SAVER, tabByFolder: {}, currentTileTab: 'folder0', normalizeIconName: value => String(value || ''),
    ssClamp: (value, min, max) => Math.max(min, Math.min(max, Number(value))), devicePreviewKind: () => 'lock', getClimateLayoutPayload: value => value || 0,
    cameraPictureOptionsOf: () => ({picture: false, fit: 'cover', every: 0, transparency: 0, head: 'none', tap: 'popup'}),
    cameraDisplay: () => '0',
    t: key => ({layoutParkedTiles: '**{n} tiles** in the storage', layoutParkedTile: '**1 tile** in the storage', importConflict: 'CONFLICT {tile} | {folder}'}[key] || key),
    showNotification: (text, ok = true) => notifications.push({text, ok}), localStorage: {removeItem() {}}, location: {reload() {}},
    document: {getElementById: () => null, querySelector: () => null, addEventListener() {}}, fetch: panel.fetch,
    readSettingsAccessState: () => ({}), saveSettingsAccess: async () => ({ok: true})
  });
  vm.runInContext(FIRST_ROW, context, {filename: 'navigation.js'});
  for (const file of ['src/types/power_flow/admin.js', 'src/web/admin/tiles/layout.js', 'src/web/admin/tiles/import-fit.js', 'src/web/admin/tiles/import-export.js']) vm.runInContext(read(file), context, {filename: file});
  return {context, notifications, reloads};
}

const tile = (view_id, type, title, col, row, span_w = 1, span_h = 1, extra = {}) => ({view_id, type, title, icon_name: '', bg_color: 0, col, row, span_w, span_h, ...extra});
// Home of a V2: sensors on top, a large weather and a power flow tile, four
// folder tiles (one of them a page), Settings in the last corner.
const backup = () => ({
  version: 3,
  folders: [{id: 0, parent_id: 0, name: 'Home'}, {id: 5, parent_id: 0, name: 'Rooms'}, {id: 6, parent_id: 0, name: 'Garden'}, {id: 7, parent_id: 0, name: 'Cams'}, {id: 8, parent_id: 0, name: 'Energy'}],
  grids: {
    0: [tile(1, 1, 'Indoor', 0, 0, 1, 0.5), tile(2, 1, 'Outdoor', 1, 0, 1, 0.5), tile(3, 5, 'Lamp', 2, 0), tile(4, 12, 'Weather', 4, 0, 3, 2),
        tile(5, 28, 'Flow', 0, 2, 3, 2), tile(6, 15, 'Radio', 3, 2, 2, 2), tile(7, 4, 'Rooms', 5, 2, 1, 1, {navigate_target: 5}),
        tile(8, 4, 'Garden', 6, 2, 1, 1, {navigate_target: 6}), tile(9, 4, 'Cams', 5, 3, 1, 1, {navigate_target: 7}), tile(10, 4, 'Energy', 6, 3, 1, 1, {navigate_target: 8}),
        tile(11, 7, '', 6, 4), tile(12, 1, 'Stored', 0, 0, 1, 1, {layout_hidden: true})],
    5: [tile(20, 8, '', 0, 0), tile(21, 19, 'Blinds', 6, 4)], 6: [tile(30, 8, '', 0, 0)], 7: [tile(40, 8, '', 6, 0), tile(41, 18, 'Door', 0, 0, 6, 4)], 8: [tile(50, 8, '', 0, 0)]
  },
  layouts: {
    screen_width: 1280, screen_height: 800, grids: {bar: [6, 4], portrait: [4, 6.5]}, active: 'bar',
    places: {
      bar: {0: {1: [0, 0, 1, 0.5], 2: [1, 0, 1, 0.5], 3: [0, 1, 1, 1], 4: [3, 0, 3, 2], 5: [0, 2, 2, 2], 6: [2, 2, 2, 2], 8: [4, 2, 1, 1], 9: [5, 2, 1, 1], 10: [4, 3, 1, 1], 11: [5, 3, 1, 1], 12: [6, 0, 1, 1]},
            5: {21: [5, 3, 1, 1]}, 7: {41: [0, 0, 6, 4]}, [SAVER]: {1: [5, 3, 1, 1], 3: [0, 2, 4, 2]}},
      portrait: {}, classic_parked: {}, pages: [5, 0]
    }
  },
  screensaver: {config: {}, source_layout: {screen_width: 1280, screen_height: 800, grid_cols: 7, grid_rows: 5},
                grid: [tile(0, 1, 'Saver clock', 6, 4), tile(0, 0, '', 0, 0), tile(0, 15, 'Saver radio', 0, 3, 4, 2)]}
});

const run = async (board, active, file) => {
  const panel = makePanel(board, active);
  panel.put(0, panel.COUNT - 1, {type: 7, col: board.classic[0] - 1, row: board.classic[1] - 1});
  const page = loadPage(panel);
  await page.context.importTilesPayload(plain(file));
  return {panel, page, last: page.notifications.at(-1)};
};
const count = (panel, key = panel.active) => panel.folders.reduce((sum, folder) => sum + Object.keys(panel.shows(folder.id, key)).length, 0);

// 1. Every board takes the V2's backup in every layout it can show.
for (const [board, layouts] of [[S3, ['classic', 'bar']], [JC, ['classic', 'bar', 'portrait']], [V2, ['classic', 'bar', 'portrait']]]) {
  for (const active of layouts) {
    const {panel, last} = await run(board, active, backup());
    const name = `${board.screen.join('x')} ${active}`;
    assert.deepEqual(panel.errors, [], name + ' refused nothing');
    assert.equal(last.ok, true, name + ': ' + last.text);
    assert.match(last.text, /^importComplete/, name);
    // Every folder can be reached: on Home, or as a page of the head bar.
    for (const key of layouts) {
      const home = panel.shows(0, key), pages = key === 'classic' ? [] : panel.places.pages;
      if (key === 'portrait' && active !== 'portrait') continue;  // no places in the backup, not shown
      for (const folder of ['Rooms', 'Garden', 'Cams', 'Energy']) {
        assert.ok(home[folder] || pages.includes(panel.folder(folder)), `${name}: ${folder} is out of reach in ${key}`);
      }
    }
    assert.equal(panel.grids[0].filter(entry => entry.type).length, 12, name + ': every tile of Home came along');
  }
}

// 2. The S3: what lies on its grid stays, the rest fills up, the count is said.
{
  const {panel, page, last} = await run(S3, 'classic', backup());
  const home = panel.shows(0);
  assert.equal(home.Indoor, '0,0 1x0.5');
  assert.equal(home.Outdoor, '1,0 1x0.5');
  assert.equal(home.Lamp, '2,0 1x1');
  assert.equal(home.Flow, '0,2 3x2', 'the power flow keeps its place and size');
  assert.equal(home.Weather, undefined, 'no room for 3 x 2 beside them');
  assert.equal(home.Radio, undefined);
  assert.equal(home.Stored, undefined, 'what lay in the storage stays there');
  assert.equal(home['7'] !== undefined, true, 'Settings is on the screen');
  assert.equal(last.text, 'importComplete · 3 tiles in the storage', 'Weather, Radio and the picture below');
  assert.ok(page.reloads.at(-1) >= 3000, 'time to read it');
  assert.deepEqual(panel.shows(panel.folder('Rooms')), {Blinds: '1,0 1x1'}, 'the first free place beside Back');
  assert.equal(panel.shows(panel.folder('Cams')).Door, undefined, 'six columns become four: no room beside Back');
}
// 3. The head bar there: 3 x 3, the page folder needs no place on Home.
{
  const {panel, last} = await run(S3, 'bar', backup());
  const home = panel.shows(0);
  assert.equal(home.Rooms, undefined, 'a page is not on Home');
  assert.deepEqual(panel.places.pages, [panel.folder('Rooms'), 0]);
  assert.equal(home.Indoor, '0,0 1x0.5');
  assert.equal(home.Lamp, '0,1 1x1');
  assert.deepEqual(panel.shows(panel.folder('Rooms')), {Blinds: '0,0 1x1'});
  assert.deepEqual(panel.shows(panel.folder('Cams')), {Door: '0,0 3x3'}, 'a picture over the whole page stays that');
  assert.match(last.text, /in the storage$/);
  for (const place of Object.values(panel.shows(SAVER))) assert.ok(Number(place.split(',')[1].split(' ')[0]) >= 1, 'the screensaver keeps its two rows');
}
// 4. Without places for the shown layout (issue #186): by hand, or an export
// from before the head bar.
for (const change of [file => { delete file.layouts; delete file.screensaver; }, file => { file.layouts.places = {bar: {}, portrait: {}, pages: []}; }]) {
  const file = backup();
  change(file);
  const {panel, last} = await run(V2, 'bar', file);
  assert.deepEqual(panel.errors, []);
  assert.equal(last.ok, true, last.text);
  const home = panel.shows(0);
  assert.equal(home.Indoor, '0,0 1x0.5', 'the tiles are on the head bar\'s screen');
  for (const folder of ['Rooms', 'Garden', 'Cams', 'Energy']) assert.ok(home[folder], folder);
  assert.ok(count(panel) >= 10, 'most of them: ' + count(panel));
}
// 5. The same grid keeps its rule: a file whose tiles overlap is refused
// before anything is written, and names the tile.
{
  const file = backup();
  file.grids[0][2].col = 4;
  const {panel, last} = await run(V2, 'classic', file);
  assert.deepEqual(last, {text: 'CONFLICT Weather | Home', ok: false});
  assert.equal(panel.grids[0].filter(entry => entry.type).length, 1, 'nothing was written');
}

// 6. The fitting alone: random pages, never an overlap, nothing outside,
// folders always placed while they fit, the same result every time.
{
  const {context} = loadPage(makePanel(S3, 'classic'));
  let seed = 7;
  const random = n => { seed = (seed * 1103515245 + 12345) % 2147483648; return Math.floor(seed / 2147483648 * n); };
  const types = [1, 4, 5, 12, 14, 15, 17, 18, 28];
  for (let round = 0; round < 3000; round++) {
    const [cols, rows, top] = [[3, 3, 0], [4, 4, 0], [3, 5.5, 0], [4, 6.5, 3.5], [5, 3, 1], [3, 3, 1]][random(6)];
    const entries = Array.from({length: 1 + random(30)}, () => {
      const type = types[random(types.length)];
      return {type, must: type === 4, stored: random(6) === 0,
              place: {col: random(14) / 2, row: random(10) / 2, span_w: 1 + random(5) / 2, span_h: [0.5, 1, 1.5, 2, 3][random(5)]}};
    });
    const places = plain(context.fitImportPlaces(entries, cols, rows, top));
    const shown = places.map((place, index) => ({...place, index})).filter((place, index) => places[index]);
    for (const p of shown) {
      assert.ok(p.col >= 0 && p.row >= top && p.col + p.span_w <= cols && p.row + p.span_h <= rows, 'on the grid ' + JSON.stringify(p));
      assert.ok([p.col, p.row, p.span_w, p.span_h].every(value => Number.isInteger(value * 2)) && p.span_w >= 1);
      assert.ok(p.span_h >= (HALF.includes(entries[p.index].type) ? 0.5 : 1));
      if ([15, 28].includes(entries[p.index].type)) assert.ok(p.span_w >= Math.min(2, cols) && p.span_h >= Math.min(2, rows - top));
      assert.ok(entries[p.index].must || !entries[p.index].stored, 'the storage stays the storage');
    }
    shown.forEach((a, i) => shown.slice(i + 1).forEach(b => assert.ok(!over(a, b), 'no overlap')));
    const folders = entries.filter(entry => entry.must).length;
    if (folders <= Math.floor(cols) * Math.floor(rows - top)) assert.ok(entries.every((entry, i) => !entry.must || places[i]), 'every folder has a place');
    // A tile whose own place is free there keeps it.
    entries.forEach((entry, i) => {
      const p = entry.place;
      if (entry.stored || entry.must || places[i] || p.col + p.span_w > cols || p.row + p.span_h > rows || p.row < top || (p.span_h < 1 && !HALF.includes(entry.type)) || [15, 28].includes(entry.type)) return;
      assert.ok(shown.some(other => over(other, p)), 'left out although its place is free');
    });
    assert.deepEqual(plain(context.fitImportPlaces(entries, cols, rows, top)), places);
  }
}
console.log('ok - a backup from a larger screen fits into every smaller one');
