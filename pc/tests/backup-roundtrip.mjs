// A backup has to come back exactly: a real browser imports it into a running
// panel, exports again, and everything is compared: folders, every field of
// every tile, the places in all layouts, pages, clock and the screensaver.
//   node tests/backup-roundtrip.mjs <export.json> [http://localhost:8090]
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {setTimeout as delay} from 'node:timers/promises';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
const {startDocsBrowser} = await import('file://' + path.join(root, '../tools/lib/docs-browser.mjs').replaceAll('\\', '/'));
const file = path.resolve(process.argv[2]);
const url = process.argv[3] || 'http://localhost:8090';
const chrome = [process.env.CHROME, 'C:/Program Files/Google/Chrome/Application/chrome.exe',
  'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', '/usr/bin/chromium'].find(p => p && fs.existsSync(p));
const profile = fs.mkdtempSync(path.join(os.tmpdir(), 'hometiles-roundtrip-'));
const browser = await startDocsBrowser(chrome, profile);

async function open() {
  await browser.send('Page.navigate', {url});
  await browser.until("document.readyState === 'complete' && !!document.getElementById('settings_tile_import') && typeof exportTilesConfig === 'function'", 'Web Admin', 30000);
}

async function importFile() {
  const {root: doc} = await browser.send('DOM.getDocument');
  const {nodeId} = await browser.send('DOM.querySelector', {nodeId: doc.nodeId, selector: '#settings_tile_import'});
  await browser.send('DOM.setFileInputFiles', {nodeId, files: [file]});
  const end = Date.now() + 120000;
  while (Date.now() < end) {
    const status = await browser.evaluate(`(() => { const e = document.getElementById('tile_import_status');
      return e ? {text: e.textContent, done: e.classList.contains('success'), failed: e.classList.contains('error')} : null; })()`).catch(() => null);
    if (status?.failed) throw new Error('Import: ' + status.text);
    if (status?.done) return status.text;
    await delay(50);
  }
  throw new Error('Import did not end');
}

async function exportAll() {
  await browser.evaluate(`window.backupText = null; { const make = URL.createObjectURL.bind(URL);
    URL.createObjectURL = blob => { blob.text().then(text => { window.backupText = text; }); return make(blob); }; } exportTilesConfig(); 0`);
  await browser.until('!!window.backupText', 'export', 30000);
  return JSON.parse(await browser.evaluate('window.backupText'));
}

// Folders and tiles get new numbers on another panel: names take their place.
function comparable(backup) {
  const folderName = id => {
    const folder = backup.folders.find(f => Number(f.id) === Number(id));
    if (!folder) return Number(id) ? `missing ${id}` : '';
    return Number(folder.id) === 0 ? '/' : `${folderName(folder.parent_id)}${folder.name}/`;
  };
  // A folder no tile leads to cannot be reached and stays out of an import.
  const reachable = new Set([0]);
  for (let grew = true; grew;) {
    grew = false;
    for (const id of [...reachable]) for (const tile of backup.grids[id] || []) {
      if (tile.type === 4 && tile.navigate_target && !reachable.has(tile.navigate_target)) { reachable.add(tile.navigate_target); grew = true; }
    }
  }
  const parked = backup.layouts?.places?.classic_parked || {};
  const label = (folder, tile) => `${tile.type}|${tile.title}|${tile.sensor_entity || tile.scene_alias}|${tile.navigate_target ? folderName(tile.navigate_target) : ''}`;
  const clean = (folder, tile, key) => {
    const {view_id, folder_empty, navigate_target, layout_hidden, col, row, span_w, span_h, ...fields} = tile;
    const hidden = !!layout_hidden || !!parked[folder]?.[key];
    // The same setting written two ways: a folder tile's target number, a
    // scene under its older field, a camera's "fill" as unset or 0.
    if (tile.type === 4) delete fields.key_code;
    if (tile.type === 2) fields.sensor_entity = tile.sensor_entity || tile.scene_alias;
    if (tile.type === 18 && Number(tile.sensor_decimals) < 0) fields.sensor_decimals = 0;
    return {...fields, to: navigate_target ? folderName(navigate_target) : '', hidden, place: hidden ? null : [col, row, span_w, span_h]};
  };
  const out = {folders: {}, places: {bar: {}, portrait: {}}, pages: (backup.layouts?.places?.pages || []).filter(Boolean).map(folderName),
    clock: backup.layouts?.clock, settings_parked: backup.layouts?.settings_parked, active: undefined,
    screensaver: backup.screensaver.config, saverTiles: {}};
  for (const id of reachable) {
    const folder = backup.folders.find(f => Number(f.id) === id);
    out.folders[folderName(id)] = {icon: folder?.icon_name, tiles: (backup.grids[id] || []).filter(t => t.type)
      .map(t => clean(id, t, t.view_id)).sort((a, b) => JSON.stringify(a).localeCompare(JSON.stringify(b)))};
  }
  backup.screensaver.grid.forEach((tile, slot) => { if (tile.type) out.saverTiles[slot] = clean(65534, tile, slot + 1); });
  for (const key of ['bar', 'portrait']) {
    for (const [folder, views] of Object.entries(backup.layouts?.places?.[key] || {})) {
      const id = Number(folder);
      if (id !== 65534 && !reachable.has(id)) continue;
      const list = [];
      for (const [view, place] of Object.entries(views)) {
        const tile = id === 65534 ? backup.screensaver.grid[Number(view) - 1] : (backup.grids[id] || []).find(t => Number(t.view_id) === Number(view));
        if (tile?.type) list.push([label(id, tile), ...place].join(' '));
      }
      out.places[key][id === 65534 ? 'screensaver' : folderName(id)] = list.sort();
    }
  }
  return out;
}

function differences(a, b, at = '', out = []) {
  if (a && b && typeof a === 'object' && typeof b === 'object') {
    for (const key of new Set([...Object.keys(a), ...Object.keys(b)])) differences(a[key], b[key], `${at}/${key}`, out);
  } else if (a !== b) out.push(`${at}: ${JSON.stringify(a)} -> ${JSON.stringify(b)}`);
  return out;
}

try {
  const before = JSON.parse(fs.readFileSync(file, 'utf8'));
  await open();
  console.log('import:', await importFile());
  await delay(1500);
  await open();
  const after = await exportAll();
  if (process.env.KEEP) fs.writeFileSync(process.env.KEEP, JSON.stringify(after));
  const a = comparable(before), b = comparable(after);
  const tiles = Object.values(a.folders).reduce((n, f) => n + f.tiles.length, 0);
  const diff = differences(a, b);
  console.log(`compared ${Object.keys(a.folders).length} folders, ${tiles} tiles, ${Object.keys(a.saverTiles).length} screensaver tiles`);
  for (const line of diff.slice(0, 40)) console.log('  differs', line.slice(0, 220));
  assert.equal(diff.length, 0, `${diff.length} differences`);
  console.log('ok - the backup came back exactly');
} finally {
  await browser.close();
  fs.rmSync(profile, {recursive: true, force: true, maxRetries: 5, retryDelay: 200});
}
