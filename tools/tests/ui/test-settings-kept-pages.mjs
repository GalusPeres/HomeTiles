// Settings opens as it is (settings_screen.cpp prepare_ahead): the Display and
// the Localization page stay built while it is closed and are built ahead
// while the panel rests (S3 log 2026-12-23: 137 ms from the touch to Settings,
// 75 to 130 ms to a page, most of it building). The real Settings screen on
// host LVGL (tools/settings-preview.mjs --kept) is opened, left and prepared
// 400 times at random while its values change: every opened page is the same,
// pixel by pixel, as one built anew, and one whose values did not change is not
// built again.
import assert from 'node:assert/strict';
import path from 'node:path';
import {spawnSync} from 'node:child_process';
import {readRepoFile, repoRoot} from '../../lib/admin-source.mjs';

// The loop prepares it only while the panel rests, after every page.
const tiles = readRepoFile('src/ui/tabs/tiles/tab_tiles_unified.cpp');
const from = tiles.indexOf('static void prepare_the_rest_while_resting() {');
const body = tiles.slice(from, tiles.indexOf('\n}\n', from));
for (const reason of ['!g_navigation_further_closed', 'g_navigation_preload_cursor < g_navigation_preload_target_count',
  'g_folder_switch_pending', 'powerManager.isInSleep()', 'is_image_screensaver_visible()',
  'displayManager.getLastActivityTime() < kNavigationPreloadIdleMs', 'mqttInboundBusy(kNavigationPreloadQuietMs)']) {
  assert.ok(body.includes(reason), 'waits: ' + reason);
}
assert.match(tiles, /if \(!did_reload\) process_navigation_preload\(\);\s*if \(!did_reload\) prepare_the_rest_while_resting\(\);/);

// Every value a page shows is in its key: what the builders read of the model.
const screen = readRepoFile('src/ui/tabs/settings/settings_screen.cpp');
const between = (a, b) => screen.slice(screen.indexOf(a), screen.indexOf(b, screen.indexOf(a)));
const key = between('uint32_t page_key(Category category) {', 'bool page_current(Category category) {');
const read = between('void build_night_group(', 'void clear_locale_refs()') + between('lv_obj_t* rotation_segment(', 'int display_slider_width(');
const fixed = new Set(['text', 'sleep_steps', 'quarter_turns', 'NightTime', 'DisplayValues', 'NightValues', 'SoundValues', 'LocaleList']);
for (const [, name] of read.matchAll(/settings_model::(\w+)/g)) {
  if (fixed.has(name) || /_(?:selected|changed|picked)$/.test(name)) continue;
  assert.ok(key.includes('settings_model::' + name), 'page_key misses ' + name);
}
for (const field of readRepoFile('src/ui/tabs/settings/settings_model.h').match(/struct DisplayValues \{([\s\S]*?)\};/)[1].matchAll(/int (\w+);/g)) {
  assert.ok(key.includes('d.' + field[1]), 'page_key misses DisplayValues::' + field[1]);
}
for (const field of readRepoFile('src/ui/tabs/settings/settings_model.h').match(/struct NightValues \{([\s\S]*?)\};/)[1].matchAll(/(?:int|uint8_t) (\w+);/g)) {
  assert.ok(key.includes('night.' + field[1]), 'page_key misses NightValues::' + field[1]);
}

const panels = ['s3', 'p8', 'p4880'];
const run = spawnSync(process.execPath, [path.join(repoRoot, 'tools/settings-preview.mjs'), ...panels, '--kept', '--no-mockup'],
  {encoding: 'utf8', timeout: 480000, maxBuffer: 1 << 26});
assert.equal(run.status, 0, (run.stdout + run.stderr).split('\n').filter(l => /^step|error|failed/.test(l)).join('\n'));
if (/^SKIP:/m.test(run.stdout)) {
  console.log(run.stdout.trim());
  process.exit(0);
}
for (const panel of panels) assert.match(run.stdout, new RegExp(`^${panel}: kept OK: \\d+ of \\d+`, 'm'));
console.log('Settings opens as it is: every kept page equals a new one, on ' + panels.length + ' layouts: PASS');
