// A page turn is drawn where the panel shows it. b582 drew the first frame
// after a page turn into the framebuffer the panel does not scan and showed
// it as a whole: nothing happened until the whole screen was drawn, and the
// panel felt unresponsive after every swipe (user 2026-10-28), like b128's UI
// frame swap. The presenter keeps the hidden frame calls unused.
//
// A page that follows the finger (page_slide.h, 2026-12-23) is drawn out of
// sight too, but never without the shown page moving at once: only there.
import assert from 'node:assert/strict';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n?/g, '\n');
const tab = read('src/ui/tabs/tiles/tab_tiles_unified.cpp');
assert.ok(!tab.includes('displayBeginHiddenFrame') && !tab.includes('displayEndHiddenFrame'),
  'page turns never draw out of sight');
assert.match(tab, /tiles_process_reload_requests\(\);\s*if \(g_folder_switch_pending\) return;[\s\S]*?yield\(\);\s*page_slide::before_draw\(\);\s*if \(!page_wipe::draw\(display\)\) lv_refr_now\(display\);\s*page_slide::drawn\(\);\s*yield\(\);/,
  'the page turn is drawn at once where it shows');
// The slide starts the panel's movement before the page is switched and drawn,
// and lets go of the finger never leaves the picture standing.
const manager = read('src/ui/ui_manager.cpp');
const slide = manager.slice(manager.indexOf('bool UIManager::slidePage('));
assert.ok(slide.indexOf('page_slide::begin(') < slide.indexOf('turnPage(step);'), 'the shown page moves first');
assert.match(read('src/ui/navigation/page_slide.cpp'),
  /if \(!g_slide\.drawn\) DeviceImpl::displaySlideFollow\(g_slide\.forward \? kStrip : 0\);/,
  'a flick moves on by itself while the new page is drawn');
console.log('Page turn: drawn where it shows (the hidden frame of b582 felt unresponsive)');
