// Every board the project ships is in every public list (issue #195): the bug
// report's device field names the boards like the installer, the docs table has
// a row for each, and its "Tested" goes with the installer's status. Boards
// were missing in the form, and confirmed ones still read "Pending".
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const catalog = JSON.parse(read('tools/device-profiles.json'));
const boards = (Array.isArray(catalog) ? catalog : catalog.profiles).filter(profile => profile.publish);

// The row of each board in docs/index.md; a new board needs its row here too.
const DOCS_ROWS = {
  m5stacks_tab5: 'M5Stack Tab5',
  waveshare_4b: 'Waveshare LCD-4B (P4)',
  waveshare_4b_rev3: 'Waveshare LCD-4B / 86 Panel (P4 v3.x)',
  waveshare_touch_lcd_4_3: 'Waveshare LCD-4.3 (P4)',
  waveshare_touch_lcd_4_3_rev3: 'Waveshare LCD-4.3 (P4 v3.x)',
  waveshare_touch_lcd_5: 'Waveshare LCD-5 (P4 pre-v3)',
  waveshare_touch_lcd_5_rev3: 'Waveshare LCD-5 (P4 v3.x)',
  waveshare_touch_lcd_7: 'Waveshare LCD-7 (P4)',
  waveshare_touch_lcd_7_rev3: 'Waveshare LCD-7 (P4 v3.x)',
  waveshare_touch_lcd_7b: 'Waveshare 7B/7B-C (P4 pre-v3)',
  waveshare_touch_lcd_7b_rev3: 'Waveshare 7B/7B-C (P4 v3.x)',
  waveshare_touch_lcd_8: 'Waveshare LCD-8 (P4)',
  waveshare_touch_lcd_8_rev3: 'Waveshare LCD-8 (P4 v3.x)',
  waveshare_touch_lcd_10_1: 'Waveshare LCD-10.1 (P4)',
  waveshare_s3_touch_lcd_4: 'Waveshare LCD-4 Rev 4.0 (S3)',
  waveshare_s3_touch_lcd_4b: 'Waveshare LCD-4B (S3)',
  waveshare_s3_touch_lcd_7: 'Waveshare LCD-7 (S3)',
  waveshare_s3_touch_lcd_7b: 'Waveshare LCD-7B (S3)',
  guition_jc8012p4a1: 'Guition JC8012P4A1 V1',
  guition_jc8012p4a1_v2: 'Guition JC8012P4A1 V2',
  guition_jc8012p4a1_v3: 'Guition JC8012P4A1 V3',
  guition_jc1060p470c: 'Guition JC1060P470C V1',
  guition_jc1060p470c_v2: 'Guition JC1060P470C V2',
  guition_jc1060p470c_v3: 'Guition JC1060P470C V3',
  guition_jc1060f570c: 'Guition JC1060F570C',
  guition_jc4880p443_portrait: 'Guition JC4880P443',
  guition_jc4880p443_portrait_rev3: 'Guition JC4880P443 (P4 v3.x)',
  guition_esp32_4848s040: 'Guition ESP32-4848S040C_I',
  golden_security_gs_t3e_v2: 'Golden Security GS-T3E v2',
  golden_security_gs_t3e_v24: 'Golden Security GS-T3E v2.4',
  elecrow_crowpanel_10_1: 'Elecrow CrowPanel Advanced 10.1',
  elecrow_crowpanel_10_1_rev3: 'Elecrow CrowPanel Advanced 10.1 (P4 v3.x)',
  elecrow_crowpanel_10_1_v10: 'Elecrow CrowPanel Advanced 10.1 V1.0',
  btt_panda_touch: 'BIGTREETECH Panda Touch',
  panlee_zx3d95ce01s: 'Panlee ZX3D95CE01S'
};
// Named in another board's note instead of a row of its own.
const DOCS_NOTES = {waveshare_touch_lcd_10_1_rev3: ['Waveshare LCD-10.1 (P4)', /v3\.1 or newer get a separate experimental firmware/]};

// 1. The form: each board once, by its installer name.
const form = read('.github/ISSUE_TEMPLATE/bug.yml');
const options = form.match(/id: device\n[\s\S]*?options:\n((?:        - .*\n)+)/)[1].trimEnd().split('\n').map(line => line.slice(10));
assert.equal(options[0], 'Choose your device');
assert.deepEqual(options.slice(1).sort(), boards.map(board => board.installer.label).sort(), 'the form offers exactly the installer\'s boards');

// 2. The docs table: a row with its note for each board, and the installer
// warns exactly where the docs do not say Tested.
const docs = read('docs/index.md');
const rows = new Map();
for (const [, name, status, note] of docs.matchAll(/^\| ([^|\n]+?) \| [^|\n]+ \| <span class="ht-device-state">(\w+) <button [^>]*popovertarget="(device-note-\d+)"/gm)) {
  assert.ok(!rows.has(name), 'one row for ' + name);
  assert.equal(docs.split(`id="${note}-title">${name}</div>`).length, 2, 'the note of ' + name);
  rows.set(name, status);
}
const noteOf = name => docs.split('\n').find(line => line.includes(`-title">${name}</div>`));
for (const board of boards) {
  if (DOCS_NOTES[board.key]) {
    assert.match(noteOf(DOCS_NOTES[board.key][0]), DOCS_NOTES[board.key][1]);
    continue;
  }
  const name = DOCS_ROWS[board.key];
  assert.ok(name && rows.has(name), `docs/index.md has no row for ${board.key}`);
  assert.ok(['Tested', 'Partial', 'Experimental', 'Pending'].includes(rows.get(name)), name);
  assert.equal(board.installer.status === 'supported', rows.get(name) === 'Tested', `installer and docs agree on ${board.key}`);
  if (rows.get(name) === 'Tested') assert.doesNotMatch(board.installer.label, /experimental/, board.key);
}
console.log(`ok - all ${boards.length} boards are in the form, the docs and the installer`);
