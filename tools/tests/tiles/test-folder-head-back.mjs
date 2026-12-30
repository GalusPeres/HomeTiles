// A place's head (user 2026-12-08, mockup
// build/design-mockups/notifications/interactive.html#fM): a folder and
// Settings have no X. Their name stands in the name font and under it the
// way back, a pill with the name of where it goes; the whole left side goes
// back on a tap, a swipe to the right leaves a folder. Only cards keep an X.
import assert from 'node:assert/strict';
import fs from 'node:fs';

const read = path => fs.readFileSync(new URL('../../../' + path, import.meta.url), 'utf8');
const slice = (text, start, end) => {
  const from = text.indexOf(start);
  assert.ok(from >= 0, 'missing ' + start);
  const to = text.indexOf(end, from + start.length);
  assert.ok(to > from, 'missing end ' + end);
  return text.slice(from, to);
};

// The shared parts: the two fonts of a popup head with a value on every
// layout (test-head-bar-time.mjs: their sizes and the time's).
const place = read('src/ui/shared/place_head.h');
assert.match(place, /inline const lv_font_t\* name_font\(\) \{ return popup_layout::headerValueFont\(\); \}/);
assert.match(place, /inline const lv_font_t\* back_font\(\) \{ return popup_layout::headerCompactTitleFont\(\); \}/);
// The pill ends on the circle's lower edge (b696 HW: sized from the fonts'
// line boxes it hung a pixel below), the name's baseline close above it, not
// up at the circle's top (user 2026-12-08), whatever the font's line box.
assert.match(place, /p\.back_h = LV_MAX\(popup_layout::scale\(30\), static_cast<int>\(lv_font_get_line_height\(back_font\(\)\)\)\);\s*p\.back_y = center_y \+ disc \/ 2 - p\.back_h;\s*p\.name_base = p\.back_y - popup_layout::scale\(10\);/);
assert.match(place, /return p\.name_base - \(static_cast<int>\(lv_font_get_line_height\(font\)\) - font->base_line\);/);
// The large panels' numbers: the 72 px circle from 28 to 100 holds the 30 px
// pill at 70, the name's baseline at 60.
{
  const scale = v => v;  // 1:1 on the 1280x800 panels
  const center = 64, disc = 72, lineBack = 27;
  const backH = Math.max(scale(30), lineBack);
  const backY = center + disc / 2 - backH;
  assert.equal(backY + backH, center + disc / 2, 'The pill ends on the lower edge of the circle');
  assert.equal(backY - scale(10), 60);
}
// The pill takes no touch of its own and never cuts into what follows.
const pill = slice(place, 'inline lv_obj_t* create_back(', '\n}\n');
assert.match(pill, /lv_obj_remove_flag\(pill, static_cast<lv_obj_flag_t>\(LV_OBJ_FLAG_SCROLLABLE \| LV_OBJ_FLAG_CLICKABLE\)\);/);
assert.match(pill, /const int room = max_right - x - text_x - pad_right;/);
assert.match(pill, /lv_label_set_long_mode\(label, LV_LABEL_LONG_DOT\);/);
assert.match(pill, /lv_line_create\(pill\)/, 'The chevron is drawn: the icon font is far larger');

// The folder's head: no X anywhere, the pill names its parent, the left
// side goes back.
const bar = read('src/ui/tabs/tiles/home_bar.cpp');
assert.doesNotMatch(bar, /window-close|g_button_marker|is_button/);
assert.doesNotMatch(read('src/ui/tabs/tiles/home_bar.h'), /is_button/);
const nav = slice(bar, 'Nav create_nav(', '\n}\n');
assert.match(nav, /\} else if \(page < 0 && folder_id != 0\) \{[\s\S]*?nav\.back = place_head::create_back\(parent, place_name\(tileConfig\.getFolderParent\(folder_id\)\), pill_x - ox,\s*places\.back_y - oy, title_end - ox, tone\.disc, ui_theme::text\(\)\);\s*title_y = two_line_y;/);
const build = slice(bar, 'void build(lv_obj_t* grid, uint16_t folder_id) {', '\n}\n');
assert.ok(build.includes('lv_obj_set_style_bg_color(press, lv_color_hex(head_card()), LV_STATE_PRESSED);') && build.includes('lv_obj_set_style_bg_opa(press, LV_OPA_COVER, LV_STATE_PRESSED);'), 'the folder head press pill is the cards color');
assert.match(build, /\} else if \(!home_level\) \{[\s\S]*?lv_obj_move_background\(press\);\s*lv_obj_add_flag\(press, LV_OBJ_FLAG_CLICKABLE\);\s*lv_obj_add_event_cb\(press, on_back, LV_EVENT_CLICKED,/);
assert.match(build, /lv_obj_set_size\(press, nav\.right \+ g\.close \/ 3 - left, g\.close\);/, 'Circle, name and pill are one touch area');
assert.match(bar, /const lv_font_t\* const fonts\[\] = \{place_head::name_font\(\), popup_layout::font24\(\), settings_style::small_font\(\),/);
assert.match(bar, /g\.line = lv_font_get_line_height\(place_head::name_font\(\)\);/);

// A swipe to the right leaves a folder for its parent; Home alone turns
// nothing.
const manager = read('src/ui/ui_manager.cpp');
const turn = slice(manager, 'void UIManager::turnPage(int step) {', '\n}\n');
assert.match(turn, /const uint16_t folder = tileConfig\.getActiveFolderId\(\);\s*if \(step < 0 && folder != tileConfig\.rootFolderId\(\)\) \{\s*Serial\.println\("\[Swipe\] folder -> parent"\);\s*switchToFolder\(tileConfig\.getFolderParent\(folder\)\);/);
assert.match(manager, /turnPage\(dx < 0 \? 1 : -1\);/, 'To the right is a step back');
// Settings too (b697 HW: its swipe back did nothing): only to the right,
// never from a slider (it drags itself), closing what is open.
assert.match(turn, /if \(active_tab_index == kSettingsTab\) \{\s*if \(step < 0\) \{\s*Serial\.println\("\[Swipe\] Settings -> back"\);\s*settings_screen::close_overlays\(\);\s*switchToTab\(0\);\s*\}\s*return;\s*\}/);
assert.match(manager, /const bool wrong_way = access_gesture_tab == kSettingsTab && dx < 0;\s*if \(!same_tab \|\| wrong_way \|\|/);
assert.match(read('src/ui/tabs/settings/settings_parts.cpp'), /lv_obj_remove_flag\(s, LV_OBJ_FLAG_GESTURE_BUBBLE\);/, 'A slider keeps its drag');

// The status card over a folder: the time where the head has it, no X.
const card = read('src/ui/status/status_menu.cpp');
assert.doesNotMatch(slice(card, 'void build_head(', '\n}\n'), /window-close|close_x/);

// Settings is a place too: the gear, its name, the pill with the place it
// goes back to, built again at every opening; no X.
const settings = read('src/ui/tabs/settings/settings_screen.cpp');
assert.doesNotMatch(settings, /g_close\b|window-close/);
const back = slice(settings, 'void build_back() {', '\n}\n');
assert.match(back, /g_back = place_head::create_back\(g_panel, settings_model::back_name\(\), pill_x - px, back\.back_y - py,\s*g_back_end - px, fill, ui_theme::text\(\)\);/);
assert.match(settings, /lv_obj_add_event_cb\(g_back_area, on_close_clicked, LV_EVENT_CLICKED, nullptr\);/);
assert.match(slice(settings, 'void prepare_show() {', '\n}\n'), /build_frame\(\);\s*\} else \{[\s\S]*?build_back\(\);\s*\}/);
assert.match(read('src/ui/tabs/settings/tab_settings.cpp'),
  /const char\* back_name\(\) \{ return home_bar::place_name\(tileConfig\.getActiveFolderId\(\)\); \}/);

// The Web Admin preview shows the same head: the pill with the parent's
// name in every folder's head, shown without the dots; no X.
const html = read('src/web/server/render/web_admin_html.cpp');
assert.doesNotMatch(slice(html, 'if (!screensaver_mode) {', 'if (screensaver_mode) {'), /window-close/);
assert.match(html, /if \(!home\) \{\s*const FolderEntry\* parent = folder\.parent_id \? tileConfig\.getFolder\(folder\.parent_id\) : nullptr;\s*html \+= "<span class=\\"head-back\\"><i class=\\"mdi mdi-chevron-left\\"><\/i><b>";\s*appendHtmlEscaped\(html,/);
const styles = read('src/web/server/render/web_admin_styles.cpp');
for (const name of ['head-back-y', 'head-back-h', 'head-name-y', 'head-back-x', 'head-back-text-x', 'head-back-pad', 'head-back-font']) {
  assert.ok(styles.includes('emit_scaled("' + name + '"'), name);
}
const css = read('src/web/assets/admin.css');
assert.match(css, /\.head-bar-preview:not\(\.has-dots\) \.head-back \{ display:flex; \}/);
assert.match(css, /\.head-bar-preview:not\(\.has-dots\):has\(\.head-back\) \.head-title \{\s*top:var\(--head-name-y\);/);
// A page's name on the same line as a folder's.
assert.match(css, /\.head-bar-preview\.has-dots \.head-title \{ top:var\(--head-name-y\); \}/);

console.log('folder head back: ok');

// A swipe down that starts in the head pulls its card open (user
// 2026-12-08): the pages' overview from the left half, the status card from
// the right, before the top edge's own action; sideways it still turns the
// page.
assert.match(bar, /bool in_head\(int y\) \{ return grid_layout::head_bar\(\) && y >= 0 && y < GRID_PAD_TOP; \}/);
assert.match(manager, /const bool head_pull = swipes_on\(\) && tab == 0 && !drags_itself && home_bar::in_head\(point\.y\);/);
assert.match(manager, /if \(head_pull && edge >= 2\) self->access_gesture_action = kHeadPull;/);
assert.match(manager, /if \(access_gesture_action == kHeadPull\) \{\s*processHeadPullMotion\(input, released\);\s*return;\s*\}/);
const pull = slice(manager, 'void UIManager::processHeadPullMotion(', '\n}\n');
assert.match(pull, /dy < kSettingsGestureThreshold \|\| dy <= abs_dx/, 'Down only, and more down than sideways');
// The same pull over the open card closes it again (user 2026-12-09).
assert.match(pull, /if \(access_gesture_start\.x < grid_layout::screen_w\(\) \/ 2\) \{[\s\S]*?if \(page_preview::is_open\(\)\) page_preview::close\(\);\s*else if \(configManager\.getConfig\(\)\.head_overview\) page_preview::open\(nullptr\);\s*\} else \{[\s\S]*?if \(status_menu::is_open\(\)\) status_menu::close\(\);\s*else status_menu::open\(status_menu::Tab::Status\);/);
// Over the status card only the head's pull counts, and from the bottom edge
// the swipe that goes one back: no other edge action, no page turn, nothing
// else below the head.
assert.match(manager, /const bool over_status = tab == 0 && status_menu::contains\(pressed_object\);\s*if \(!started_on_home && !over_preview && !over_status\) return;/);
assert.match(manager, /if \(over_status && !closes_status && !home_bar::in_head\(point\.y\)\) return;/);
assert.match(manager, /if \(over_status \|\| head_stack::contains\(pressed_object\)\) edge = closes_status \? swipe_gestures::kBottomEdge : swipe_gestures::kEdgeOff;/);
assert.match(pull, /if \(!released\) lv_indev_wait_release\(input\);/, 'No tap on what it started on');
console.log('head pull: ok');

// b700: the time stands in the middle of its pressed field, the pages card's
// circle is one step from the card, the open status card shows no press on
// the time, and the timer's length is set on rollers.
assert.match(bar, /const int time_x_field = grid_layout::screen_w\(\) - GRID_GAP - \(g\.close - g\.disc\) - g\.time_w;\s*if \(g\.time_x_alone < time_x_field\) g\.time_x_alone = time_x_field;/);
assert.match(bar, /void set_nav_base\(const Nav& nav, uint32_t base\) \{[\s\S]*?settings_style::tone\(base, settings_style::kGearColor\);[\s\S]*?lv_obj_get_parent\(nav\.icon\)/);
{
  const preview = read('src/ui/tabs/tiles/page_preview.cpp');
  assert.match(preview, /home_bar::set_nav_base\(g_state\.nav, card_color\(\)\);/);
  const menu = read('src/ui/status/status_menu.cpp');
  const head = menu.slice(menu.indexOf('void build_head('), menu.indexOf('// A slider row'));
  assert.doesNotMatch(head, /LV_STATE_PRESSED/, 'The time in the open card shows no press');
  assert.match(menu, /lv_roller_set_options\(roller, options, LV_ROLLER_MODE_INFINITE\);\s*lv_roller_set_visible_row_count\(roller, 1\);/);
  assert.match(menu, /lv_obj_add_event_cb\(roller, on_field, LV_EVENT_VALUE_CHANGED,/);
  assert.doesNotMatch(menu, /field_event|g_drag/);
}
