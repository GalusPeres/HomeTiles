// From Settings opened on a page or in a folder, the swipe to Home showed the
// page Settings was opened from for one frame before Home (user 2026-12-16,
// V2: "er nimmt einen Umweg"): switchToFolder asked for the folder, which
// switches a loop pass later, and showed the tiles' tab at once with a
// synchronous refresh. The tab now waits for the switch.
import assert from 'node:assert/strict';

import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const ui = readRepoFile('src/ui/ui_manager.cpp');
const tiles = readRepoFile('src/ui/tabs/tiles/tab_tiles_unified.cpp');
const fn = (source, name) => {
  const found = cppFunctionDefinitions(source).find((f) => f.name === name);
  assert.ok(found, name);
  return found.source;
};

const toFolder = fn(ui, 'UIManager::switchToFolder');
const asked = toFolder.indexOf('tiles_switch_to_folder(folder_id);');
const waits = toFolder.indexOf('tiles_tab_after_switch = true;');
const shows = toFolder.lastIndexOf('switchToTab(0);');
assert.ok(asked >= 0 && waits > asked && shows > waits, 'another tab waits for the folder switch before the tiles tab shows');
assert.match(toFolder, /if \(active_tab_index != 0 && active_tab_index != UINT8_MAX && tiles_folder_switch_pending\(\)\) \{\s*tiles_tab_after_switch = true;\s*return;\s*\}/,
  'only from another tab and only while the switch is pending');

const after = fn(ui, 'UIManager::showTilesAfterFolderSwitch');
assert.match(after, /if \(!tiles_tab_after_switch\) return;\s*tiles_tab_after_switch = false;\s*switchToTab\(0\);/,
  'the waiting tab shows once');
assert.match(fn(ui, 'UIManager::switchToTab'), /tiles_tab_after_switch = false;/, 'a tab asked for directly replaces the waiting one');

// The tab comes after the switch and before its frame, also when the loop's
// own reload pass ran the switch.
const pending = fn(tiles, 'tiles_process_pending_folder_switch');
const early = pending.indexOf('uiManager.showTilesAfterFolderSwitch();');
const ran = pending.indexOf('if (g_folder_switch_pending) return;');
const late = pending.lastIndexOf('uiManager.showTilesAfterFolderSwitch();');
const frame = pending.indexOf('lv_refr_now(display);');
assert.ok(early >= 0 && early < ran, 'a switch that already ran shows the waiting tab');
assert.ok(late > ran && late < frame, 'the tab shows after the switch, before its frame');
console.log('ok settings home no detour');
