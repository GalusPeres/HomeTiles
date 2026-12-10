// A Light, Climate or Cover popup opened from a filled tile of the light
// theme (tile_surface::kJewel) takes that tile's card since b736 and must
// draw on it with that tile's rules (ui_theme::kDarkTintedSurface: white
// texts and icons, circle and controls one step above the card in the icon's
// hue, tone_color::jewel_fill). Under the theme's rules its buttons were
// black on the filled card and its fills computed for a white card (user
// 2026-12-10, build/analysis/2026-12-10-analyse.md). Every entry of these
// popups opens popup_surface::scope(); only their preloads build in the
// theme. A tile that gets or loses its fill while its popup is open (a light
// switched in the Light popup) moves the popup to that surface with the last
// step of its color.
import assert from 'node:assert/strict';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = (file) => readRepoFile(file).replace(/\r\n?/g, '\n');
const SCOPE = 'const ui_theme::SurfaceScope popup_scope = popup_surface::scope();';
const THEME = 'const ui_theme::SurfaceScope popup_scope = popup_surface::theme_scope();';

// The first statement of a function body.
function opensWith(source, head) {
  const at = source.indexOf(head);
  assert.ok(at >= 0, `missing: ${head}`);
  const body = source.slice(at + head.length).replace(/^\s+/, '');
  return body.slice(0, body.indexOf('\n'));
}

const popups = {
  'src/ui/popups/light/light_popup.cpp': {
    entries: ['void light_popup_follow_tile_color(uint32_t bg_color) {', 'void show_light_popup(const LightPopupInit& init) {',
              'void update_light_popup(const LightPopupInit& init) {'],
    preload: 'void preload_light_popup() {',
    callbacks: ['on_brightness_slider_draw', 'on_power_button_click', 'on_switch_slider_event', 'on_mode_brightness_click',
                'on_mode_color_click', 'on_mode_temperature_click', 'on_brightness_track_event', 'on_temp_track_event',
                'on_color_field_event', 'final_publish_timer_cb', 'live_publish_timer_cb', 'finish_light_popup_open'],
  },
  'src/ui/popups/climate/climate_popup.cpp': {
    entries: ['void climate_popup_follow_tile_color(uint32_t color) {', 'void show_climate_popup(const ClimatePopupInit& init) {',
              'void update_climate_popup(const ClimatePopupInit& init) {'],
    preload: 'void preload_climate_popup() {',
    callbacks: ['on_control_option_click', 'on_control_menu_current_click', 'on_popup_surface_pressed', 'on_arc_event',
                'on_target_toggle', 'on_control_event', 'on_minus', 'on_plus', 'remote_apply_timer_cb',
                'mode_publish_timer_cb', 'finish_climate_popup_open'],
  },
  'src/ui/popups/cover/cover_popup.cpp': {
    entries: ['void cover_popup_follow_tile_color(uint32_t color) {', 'void show_cover_popup(const CoverPopupInit& init) {',
              'void update_cover_popup(const CoverPopupInit& init) {'],
    preload: 'void preload_cover_popup() {',
    callbacks: ['on_preset', 'on_action', 'on_slider_track', 'on_position_slider_draw', 'on_mode', 'remote_apply_timer_cb',
                'finish_cover_popup_open'],
  },
};

for (const [file, {entries, preload, callbacks}] of Object.entries(popups)) {
  const source = read(file);
  for (const head of entries) assert.equal(opensWith(source, head), SCOPE, `${file}: ${head} draws with the open surface`);
  assert.equal(opensWith(source, preload), THEME, `${file}: the preload builds in the theme`);
  assert.equal(source.split('popup_surface::theme_scope()').length - 1, 1, `${file}: only the preload uses the theme`);
  for (const name of callbacks) {
    const head = source.match(new RegExp(`^(?:static )?void ${name}\\([^)]*\\) \\{`, 'm'));
    assert.ok(head, `${file}: ${name} exists`);
    assert.equal(opensWith(source, head[0]), SCOPE, `${file}: ${name} draws with the open surface`);
  }
}

// On the filled tile's surface the controls are the tile's (jewel_fill), and
// the Light popup's mode buttons take the surface's text color.
const shell = read('src/ui/popups/popup_shell.cpp');
assert.match(shell, /if \(tinted && ui_theme::g_surface == ui_theme::kDarkTintedSurface\) \{\n\s+return tone_color::jewel_fill\(/);
assert.match(read('src/ui/popups/light/light_popup.cpp'), /enabled \? lv_color_hex\(ui_theme::text\(\)\) : disabled_color/);

// The open surface follows the tile while its popup shows.
const source = read('src/tiles/runtime/tile_icon_source.cpp');
assert.match(source, /int8_t popup_surface_of\(lv_obj_t\* obj\) \{\n\s+return tile_surface::find\(obj\) == tile_surface::kJewel \? ui_theme::kDarkTintedSurface : ui_theme::kThemeSurface;/);
assert.match(source, /const uint32_t color = lv_color_to_u32\(lv_obj_get_style_bg_color\(card, LV_PART_MAIN\)\) & 0xFFFFFF;\n\s+g_popup_surface_to = popup_surface_of\(card\);/);
assert.match(source, /void paint_popup_color\(uint32_t color\) \{\n\s+g_popup_shown = color;\n(?:\s+\/\/.*\n)+\s+if \(!g_popup_fading && g_popup_surface_to != popup_surface::g_open_surface\) \{\n\s+popup_surface::g_open_surface = g_popup_surface_to;\n\s+popup_follow_open_surface\(\);\n\s+\}\n\s+climate_popup_follow_tile_color\(color\);/,
  'the surface lands with the last color step, before the popups recolor');
assert.match(source, /popup_surface::g_open_surface = popup_surface_of\(obj\);\n\s+g_popup_surface_to = popup_surface::g_open_surface;/);
assert.match(shell, /void popup_follow_open_surface\(\) \{\n\s+if \(shell\.active && shell\.active->body\) popup_follow_surface\(shell\.active->body\);\n\}/);
console.log('Popup filled tile surface ok');
