// A slow swipe was not taken, and the finger had to go some way before the
// page went along (user 2026-12-23 on v0.9.12b27, "beim S3 noch viel
// schlimmer"; on b28 the S3 still "ein bisschen spaet"). page_pull.h goes by
// the touch chip's own points, page_slide.cpp starts the page with them.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const out = compileAndRun({
  label: 'page pull',
  harness: String.raw`
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
#include <vector>
#include "src/ui/navigation/page_pull.h"
#include "src/ui/navigation/page_slide_motion.h"
using page_slide::Pull;
using Way = Pull::Way;
#define CHECK(x) do { if (!(x)) { std::printf("line %d: %s\n", __LINE__, #x); return 1; } } while (0)
struct Panel { int tap, slow, step_ms; };
struct Seen { int ms, px; };
constexpr uint32_t kDown = 0xFFFFC000U;  // the clock wraps during the touch
int main() {
  for (const Panel& p : {Panel{20, 12, 10}, Panel{6, 5, 10}}) {
    // Steady fingers of every speed, both ways: taken with the first point at
    // the distance, in the right direction.
    for (int speed : {40, 60, 100, 150, 300, 1000}) for (int side : {-1, 1}) for (bool upright : {false, true}) {
      Pull pull;
      pull.begin(500, 300, kDown, p.tap, p.slow);
      int taken = -1;
      for (int ms = p.step_ms; ms < 1000 && taken < 0; ms += p.step_ms) {
        const int gone = side * speed * ms / 1000;
        pull.add(upright ? 501 : 500 + gone, upright ? 300 + gone : 300, kDown + ms * 1000U);
        if (pull.way() != Way::None) taken = ms;
      }
      const int reaches = 1000 * p.slow / speed;
      CHECK(taken > 0 && taken <= (reaches < 120 ? 120 : reaches) + 2 * p.step_ms);
      CHECK(pull.way() == (upright ? side < 0 ? Way::Up : Way::Down : side < 0 ? Way::Left : Way::Right));
    }
    // A finger that rests and trembles, over a long press: never.
    { Pull pull; pull.begin(100, 100, kDown, p.tap, p.slow);
      for (int ms = 10; ms < 2000; ms += 10) { pull.add(100 + ms / 10 % 5 - 2, 100 - ms / 10 % 5 + 2, kDown + ms * 1000U); CHECK(pull.way() == Way::None); } }
    // A quick tap that rolls short of a tap's distance: none.
    { Pull pull; pull.begin(100, 100, kDown, p.tap, p.slow);
      for (int ms = 10; ms < 120; ms += 10) { pull.add(100 + (p.tap - 1) * ms / 110, 100, kDown + ms * 1000U); CHECK(pull.way() == Way::None); } }
    // The chip's jump right before the lift: the point before was at rest.
    { Pull pull; pull.begin(100, 100, kDown, p.tap, p.slow); for (int ms = 10; ms < 200; ms += 10) pull.add(101, 100, kDown + ms * 1000U); pull.add(120, 104, kDown + 200000U); CHECK(pull.way() == Way::None); }
    // From one side to the other is no pull.
    { Pull pull; pull.begin(100, 100, kDown, p.tap, p.slow); pull.add(130, 100, kDown + 150000U); pull.add(70, 100, kDown + 160000U); CHECK(pull.way() == Way::None); pull.add(60, 100, kDown + 170000U); CHECK(pull.way() == Way::Left); }
    // Diagonal: neither sideways nor up and down (the head's card is pulled down).
    { Pull pull; pull.begin(100, 100, kDown, p.tap, p.slow); for (int i = 1; i < 60; ++i) { pull.add(100 + i, 100 + i, kDown + 150000U + i * 10000U); CHECK(pull.way() == Way::None); } }
    // The next touch starts anew.
    { Pull pull; pull.begin(0, 0, kDown, p.tap, p.slow); pull.add(50, 0, kDown + 10000U); pull.add(60, 0, kDown + 20000U); CHECK(pull.way() == Way::Right); pull.begin(60, 0, kDown + 90000U, p.tap, p.slow); CHECK(pull.way() == Way::None && pull.places() == 1); }
  }

  // The S3's own points (b28 log). Its chip starts them slowly; b28 took these
  // after 180, 176, 314, 288, 115, 98, 88 and 99 ms. Then the page: with the
  // way the finger came it is at the finger with its second picture, from
  // where it was taken alone it was still far behind.
  struct Swipe { int before; std::vector<Seen> seen; };
  const Swipe swipes[] = {
    {180, {{9, 0}, {134, -2}, {143, -3}, {152, -5}, {161, -6}, {170, -8}, {180, -10}}},
    {176, {{10, 0}, {108, -2}, {117, -3}, {125, -4}, {150, -6}, {158, -7}, {167, -9}, {176, -11}}},
    {314, {{10, 0}, {243, -2}, {260, -3}, {269, -4}, {278, -6}, {287, -7}, {296, -9}}},
    {288, {{10, 0}, {225, 2}, {234, 3}, {243, 4}, {261, 6}, {270, 7}, {279, 9}, {288, 10}}},
    {115, {{10, 0}, {63, 1}, {72, 2}, {80, 4}, {89, 7}, {98, 10}, {106, 15}, {115, 20}}},
    {98, {{10, 0}, {37, -1}, {53, -3}, {62, -5}, {71, -8}, {80, -11}, {89, -15}, {98, -19}}},
    {88, {{11, 0}, {30, -1}, {49, -4}, {60, -7}, {68, -11}, {79, -16}, {88, -22}}},
    {99, {{10, 0}, {54, -2}, {63, -3}, {72, -6}, {81, -9}, {90, -14}, {99, -20}}},
  };
  for (const Swipe& swipe : swipes) {
    Pull pull;
    pull.begin(240, 60, kDown, 6, 5);
    int taken = 0;
    size_t next = 0;
    for (; next < swipe.seen.size() && !taken; ++next) {
      pull.add(240 + swipe.seen[next].px, 60, kDown + swipe.seen[next].ms * 1000U);
      if (pull.way() != Way::None) taken = swipe.seen[next].ms;
    }
    std::fprintf(stderr, "taken after %d ms (b28: %d)\n", taken, swipe.before);
    CHECK(taken && taken <= swipe.before - 15);
    const int side = pull.way() == Way::Left ? -1 : 1;
    page_slide::Motion motion;
    motion.begin(480, 160);
    for (uint32_t i = 0; i < pull.places(); ++i) motion.follow(side * pull.place(i).dx, pull.place(i).us);
    const int at = side * swipe.seen[next - 1].px;
    const uint32_t now = kDown + taken * 1000U + 9000U;
    const int first = motion.next(now);
    CHECK(first >= at / 2 && first <= at * 3);
  }
  std::printf("ok\n");
}
`,
});
if (out === null) process.exit(0);
assert.equal(out.trim(), 'ok');

const read = (file) => fs.readFileSync(new URL(`../../../${file}`, import.meta.url), 'utf8').replace(/\r\n/g, '\n');
const manager = read('src/ui/ui_manager.cpp');
const slide = read('src/ui/navigation/page_slide.cpp');
const body = (text, name) => { const at = text.indexOf(name); assert.ok(at >= 0, name); return text.slice(at, text.indexOf('\n}\n', at)); };
// Everywhere a page swipe can start, in the head too.
assert.match(body(manager, 'void UIManager::processHeadPullMotion('), /if \(access_page_swipe && \(pulledSideways\(released\) \|\|/);
assert.match(body(manager, 'void UIManager::processPageSwipeMotion('), /if \(same_tab && \(pulled \|\|/);
assert.match(body(manager, 'bool UIManager::slideFromEdge('), /if \(released \|\| touch_pull\.way\(\) != pull\) \{/);
// Only the chip's new points count, and only of a touch that is watched.
assert.match(body(manager, 'void UIManager::noteTouchPull('), /if \(!touch_pulls \|\| !touch_sample::recent\(sample, micros\(\), 60000\) \|\| sample\.us == touch_pull_us\) return;/);
assert.match(read('src/ui/shared/touch_rules.h'), /constexpr int kPullTapSlop = kTapSlop;\s*constexpr int kPullSlop = popup_layout::scale\(12\);\s*#if defined\(DEVICE_GUITION_ESP32_4848S040\)[\s\S]*?constexpr int kHeldPullTapSlop = 6;\s*constexpr int kHeldPullSlop = 5;\s*#else/);
// The page starts with the way the finger came, from where it came down.
assert.match(body(slide, 'bool start(PageWay way,'), /for \(uint32_t i = 0; i < pull\.places\(\); \+\+i\) \{[\s\S]*?display_slide::follow\(place_of\(along\(way, place\.dx, place\.dy\)\), place\.us\);[\s\S]*?touch_sample::take\(sample\);/);
assert.doesNotMatch(slide, /begin_at|raw_at/);

// Settings fills the screen like a page: up from below brings Home, to the
// right brings back the page it was opened from (user 2026-12-23 on b29). It is
// only out of sight until the finger lets go, left when the page stays and
// there again when it does not. An open popup does not move ("wirkt ueberall
// falsch", b29).
const start = body(manager, 'bool UIManager::startSlide(');
assert.match(start, /const bool from_settings = active_tab_index == kSettingsTab && !settings_screen::overlay_open\(\);\s*if \(\(active_tab_index != 0 && !from_settings\) \|\| access_over_popup \|\|/);
assert.match(start, /if \(slides && from_settings\) \{[\s\S]*?lv_obj_add_flag\(tab_panels\[kSettingsTab\], LV_OBJ_FLAG_HIDDEN\);[\s\S]*?lv_obj_clear_flag\(tab_panels\[0\], LV_OBJ_FLAG_HIDDEN\);[\s\S]*?tiles_switch_to_folder\(target\);\s*\} else if/);
assert.doesNotMatch(start, /settings_did_hide|switchToTab/, 'Settings keeps its page until the finger let go');
const decided = body(manager, 'void UIManager::settingsSlideDecided(');
assert.match(decided, /if \(!left\) \{[\s\S]*?lv_obj_add_flag\(tab_panels\[0\], LV_OBJ_FLAG_HIDDEN\);[\s\S]*?lv_obj_clear_flag\(tab_panels\[kSettingsTab\], LV_OBJ_FLAG_HIDDEN\);\s*return;\s*\}\s*settings_did_hide\(\);[\s\S]*?active_tab_index = 0;\s*camera_indicator::refreshNow\(\);/);
assert.doesNotMatch(decided, /lv_refr_now/, 'the page is drawn already');
assert.match(body(manager, 'bool UIManager::slidePage('), /if \(active_tab_index == kSettingsTab\) \{\s*return step < 0 && startSlide\(input, PageWay::FromLeft, tileConfig\.getActiveFolderId\(\), released\);/);
assert.match(body(manager, 'bool UIManager::slideFromEdge('), /if \(active_tab_index != kSettingsTab && \(active == target \|\| active == tileConfig\.rootFolderId\(\)\)\) return false;/);
assert.match(body(slide, 'void finish('), /if \(forward\) \{\s*tell\(true\);\s*return;\s*\}[\s\S]*tiles_switch_to_folder\(g_slide\.from_folder\);\s*tell\(false\);\s*redraw_all\(\);/);
// Never from a flush, where the finger may be read too: in the loop's own pass.
assert.doesNotMatch(body(slide, 'void release('), /tell\(/);
assert.match(body(slide, 'void service('), /if \(!display_slide::active\(\)\) \{\s*g_slide\.active = false;\s*tell\(true\);[\s\S]*if \(g_slide\.settling && g_slide\.forward\) tell\(true\);/);
assert.match(slide, /bool holds_touch\(\) \{[^}]*if \(g_slide\.pulled\) return g_slide\.active && !g_slide\.released;\s*return g_slide\.active && \(g_slide\.decided \|\| !\(g_slide\.settling && g_slide\.forward\)\);\s*\}/);
assert.match(slide, /const int32_t head = grid_layout::head_bar\(\) && !head_goes \? GRID_PAD_TOP : 0;/, 'Settings has a head of its own');
// A folder is a place like Settings (user 2026-12-23: its swipe back did not
// move with the finger): to the right back to its parent, its head with it,
// also out of a folder in a folder. Its parent is prepared as soon as it is
// open; one with a PIN is not asked again on the way back, only on the way in.
const page = body(manager, 'bool UIManager::slidePage(');
assert.match(page, /if \(page < 0\) \{\s*return step < 0 && folder != tileConfig\.rootFolderId\(\) &&\s*startSlide\(input, PageWay::FromLeft, tileConfig\.getFolderParent\(folder\), released\);/);
assert.match(start, /const bool head_goes = from_settings \|\| tile_layouts::page_number\(active\) < 0 \|\| tile_layouts::page_number\(target\) < 0;/);
assert.match(start, /const bool back = target == active \|\| target == tileConfig\.getFolderParent\(active\);\s*if \(!back && tileConfig\.isFolderPinEnabled\(target\)\) return false;/);
// Both lie over the pages: swiped back they are pushed off to the side like a
// curtain, and the page under them lies still, as Home does under a page that
// is pushed up (user 2026-12-26). Side by side is for the pages.
assert.match(start, /if \(from_settings \|\| tile_layouts::page_number\(active\) < 0\) way = way_off_the_pages\(way\);[\s\S]*page_slide::possible\(way, target\)[\s\S]*page_slide::begin\(way,/);
// An edge set to Back moves the same page from its own edge.
assert.match(manager, /if \(access_gesture_action == swipe_gestures::kBack &&\s*slideFromEdge\(input, active_tab_index == kSettingsTab \? tileConfig\.getActiveFolderId\(\)\s*: tileConfig\.getFolderParent\(tileConfig\.getActiveFolderId\(\)\), released\)\) \{\s*return;/);
assert.match(read('src/ui/tabs/tiles/tab_tiles_unified.cpp'), /bool goes_back = grid_layout::head_bar\(\) && page < 0 && source_folder_id != TileConfig::rootFolderId\(\);[\s\S]{0,260}?if \(goes_back\) navigation_preload_add_target\(source_folder_id, tileConfig\.getFolderParent\(source_folder_id\), true\);/);
console.log('a finger pulls the page along from the start, Settings too');
