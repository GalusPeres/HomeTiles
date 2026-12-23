// A turned page is drawn over the old one strip by strip from the side it is
// pulled from (user 2026-12-23), on a panel too slow to move whole pages. The
// loop is busy for about 100 ms with it: a finger that lifts and comes back in
// that time must not be lost, and must not wait for the show.
import assert from 'node:assert/strict';
import fs from 'node:fs';

const read = (file) => fs.readFileSync(new URL(`../../../${file}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const wipe = read('src/ui/navigation/page_wipe.cpp');
const draw = wipe.slice(wipe.indexOf('bool draw(lv_display_t* display) {'));
assert.ok(draw.indexOf('lv_obj_update_layout(lv_screen_active());') < draw.indexOf('lv_inv_area(display, nullptr);'),
  'what a layout moves is dropped with the rest and drawn with the strips');
assert.match(draw, /const lv_area_t strip = \{w \* k \/ kStrips, 0, w \* \(k \+ 1\) \/ kStrips - 1, h - 1\};/);
assert.match(draw, /const int32_t k = step > 0 \? kStrips - 1 - i : i;/, 'the next page comes from the right');
assert.match(draw, /g_step = 0;\s*if \(!display \|\| step == 0 \|\| millis\(\) - g_step_ms > kTurnMs \|\| page_preview::is_open\(\)\) return false;/);
assert.match(wipe, /while \(!g_touched_again && micros\(\) - started < us\)/, 'a finger that is back ends the waiting');

// Every pixel once, whatever the width: the strips join without a gap.
for (const w of [480, 800, 1024, 1280]) {
  let next = 0;
  for (let k = 0; k < 5; ++k) {
    const x1 = Math.trunc(w * k / 5), x2 = Math.trunc(w * (k + 1) / 5) - 1;
    assert.equal(x1, next);
    next = x2 + 1;
  }
  assert.equal(next, w);
}

const display = read('src/core/display/display_manager.cpp');
assert.match(display, /if \(page_wipe::take_release\(\)\) \{\s*data->state = LV_INDEV_STATE_RELEASED;\s*return;\s*\}/);
assert.match(read('src/ui/ui_manager.cpp'), /page_wipe::turn\(step\);\s*showPage\(page \+ step\);/, 'only a page turn; folders and taps switch as ever');
assert.match(read('src/devices/page_slide_select.h'), /#if defined\(DEVICE_GUITION_ESP32_4848S040\) \|\| defined\(HOMETILES_LAB_PAGE_WIPE\)\s*#define DEVICE_PAGE_WIPE/);
console.log('page wipe: ok');
