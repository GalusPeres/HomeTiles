// An open popup follows its tile's color, not only when it opens: when a
// rules tint changes (Climate mode, Battery level, ...), refresh_card hands
// the card's new background to the open popup of that card. Every opener
// goes through popup_background(), which remembers the opener chain without
// dereferencing it later; each popup restyles its derived surfaces.
import assert from 'node:assert/strict';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n?/g, '\n');
const source = read('src/tiles/runtime/tile_icon_source.cpp');
for (const marker of [
  'lv_obj_t* g_popup_source[kPopupSourceDepth] = {};',
  'void remember_popup_source(lv_obj_t* obj) {',
  'for (lv_obj_t* source : g_popup_source) opened_here = opened_here || source == card;',
  'if (!card || !popup_shell_active()) return;',
  'remember_popup_source(obj);',
  'follow_open_popup(card);',
]) assert.ok(source.includes(marker), `tile_icon_source: ${marker}`);
for (const call of ['climate_popup_follow_tile_color(color);', 'light_popup_follow_tile_color(color);',
  'cover_popup_follow_tile_color(color);', 'sensor_popup_follow_tile_color(color);',
  'energy_popup_follow_tile_color(color);', 'weather_popup_follow_tile_color(color);',
  'popup_shell_follow_tile_color(color);']) assert.ok(source.includes(call), call);

// A color that changes under a finger waits for the release: recoloring the
// card redraws the whole popup, which stalled a slider dragged in the Light
// popup on every step (810b5752). The newest color is sent once, afterwards.
const follow = source.slice(source.indexOf('void follow_open_popup(lv_obj_t* card) {'), source.indexOf('void send_popup_color(uint32_t color) {'));
assert.match(follow,
  /if \(pointer_down\(\) \|\| preview_held\(\)\) \{\s*g_popup_color_waits = true;\s*g_popup_color_waiting = color;[^}]*?return;\s*\}\s*g_popup_color_waits = false;\s*send_popup_color\(color\);/,
  'a pressed pointer defers the popup recolor');
assert.ok(!/_popup_follow_tile_color\(/.test(follow), 'follow_open_popup recolors only through send_popup_color');
assert.match(source,
  /void send_waiting_popup_color\(lv_timer_t\* timer\) \{\s*if \(pointer_down\(\) \|\| preview_held\(\)\) return;\s*lv_timer_pause\(timer\);\s*if \(!g_popup_color_waits\) return;\s*g_popup_color_waits = false;\s*if \(!popup_shell_active\(\)\) return;[^}]*?send_popup_color\(g_popup_color_waiting\);/);
// A color change of an open popup goes in clock-driven steps, not one jump
// (user 2026-12-09: the full-screen recolor showed as a wipe). A finger stops
// the steps; the target waits for the release like any other color.
const fade = source.slice(source.indexOf('void step_popup_fade(lv_timer_t* timer) {'), source.indexOf('void paint_popup_color(uint32_t color) {'));
assert.ok(fade.includes('if (pointer_down()) {') && fade.includes('g_popup_color_waiting = g_popup_fade_to;'), 'a finger stops the fade and keeps its target');
assert.ok(fade.includes('g_popup_fade_step >= kPopupFadeSteps') && fade.includes('lv_color_mix(to, from, part)'), 'a fixed number of steps');
assert.ok(fade.includes('show_popup_color_step(g_popup_fade_to);'), 'the fade ends on the exact color');
const step = source.slice(source.indexOf('void show_popup_color_step(uint32_t color) {'), source.indexOf('void step_popup_fade(lv_timer_t* timer) {'));
assert.ok(step.includes('#if defined(DEVICE_ESP32_S3_RGB_480)') && step.includes('hidden_frame = DeviceImpl::displayBeginAtomicFrame("popup-color");') && step.includes('if (hidden_frame) lv_obj_invalidate(lv_screen_active());'), 'S3 RGB panels show a step as one hidden frame');
assert.ok(step.indexOf('paint_popup_color(color);') < step.indexOf('lv_refr_now(nullptr);'), 'a step is drawn before the next');
assert.ok(!fade.includes('_popup_follow_tile_color('), 'only paint_popup_color reaches the popups');
assert.ok(source.includes('return popup_opens_with(lv_color_to_u32(value.color) & 0xFFFFFF);'), 'a fade starts from the color the popup opened with');
assert.ok(source.includes('constexpr uint8_t kPopupFadeSteps = 1;'), 'one step: two were too long on the S3');
assert.ok(source.includes('if (nearly_same_color(color, g_popup_fading ? g_popup_fade_to : g_popup_shown)) return;') && source.includes('if (!a || !b) return false;'), 'a color one count off does not redraw the popup; the neutral card is not black');
const paint = source.slice(source.indexOf('void paint_popup_color(uint32_t color) {'));
assert.ok(paint.slice(0, 400).includes('g_popup_shown = color;') && paint.slice(0, 900).includes('popup_shell_follow_tile_color(color);'));
assert.match(source, /void remember_popup_source\(lv_obj_t\* obj\) \{\s*g_popup_color_waits = false;/,
  'a new opener drops a color still waiting for the previous popup');
// The Light popup shows its own choice at a release without waiting for Home
// Assistant: the opening tile's icon takes it (the hook retints tile and
// popup), and the states that still report the steps of the drag wait, so the
// card is not recolored once per step (user 2026-12-09).
assert.match(source,
  /void preview_popup_tile_icon\(uint32_t rgb\) \{[^}]*?g_popup_preview_held = false;\s*tile_icon_disc::set_icon_color\(icon, lv_color_hex\(rgb & 0xFFFFFF\)\);[^}]*?if \(g_popup_color_waits && !pointer_down\(\)\) \{\s*g_popup_color_waits = false;[^}]*?send_popup_color\(g_popup_color_waiting\);\s*\}\s*g_popup_preview_ms = lv_tick_get\(\);\s*g_popup_preview_held = true;/);
assert.match(read('src/ui/popups/light/light_popup.cpp'),
  /if \(ctx->user_dragging\) \{[^}]*?\} else \{[^}]*?tile_icon_source::preview_popup_tile_icon\(icon_rgb\);/,
  'the Light popup previews its choice only at a release');
assert.match(source, /lv_indev_get_type\(indev\) == LV_INDEV_TYPE_POINTER && lv_indev_get_state\(indev\) == LV_INDEV_STATE_PRESSED/);

// Each popup exports its follow function and ignores hidden popups.
for (const [file, header, fn] of [
  ['src/ui/popups/climate/climate_popup.cpp', 'src/ui/popups/climate/climate_popup.h', 'climate_popup_follow_tile_color'],
  ['src/ui/popups/light/light_popup.cpp', 'src/ui/popups/light/light_popup.h', 'light_popup_follow_tile_color'],
  ['src/ui/popups/cover/cover_popup.cpp', 'src/ui/popups/cover/cover_popup.h', 'cover_popup_follow_tile_color'],
  ['src/ui/popups/sensor/sensor_popup.cpp', 'src/ui/popups/sensor/sensor_popup.h', 'sensor_popup_follow_tile_color'],
  ['src/ui/popups/energy/energy_popup.cpp', 'src/ui/popups/energy/energy_popup.h', 'energy_popup_follow_tile_color'],
  ['src/ui/popups/weather/weather_popup.cpp', 'src/ui/popups/weather/weather_popup.h', 'weather_popup_follow_tile_color'],
]) {
  assert.ok(read(header).includes(`void ${fn}(uint32_t color);`), `${header} declares ${fn}`);
  const body = read(file);
  const start = body.indexOf(`void ${fn}(uint32_t`);
  assert.ok(start >= 0, `${file} defines ${fn}`);
  assert.ok(body.slice(start, start + 400).includes('lv_obj_has_flag(ctx->card, LV_OBJ_FLAG_HIDDEN)'), `${fn} skips hidden popups`);
}
// Climate keeps an open control menu while following; Light re-derives its
// card-based visuals from the current state.
assert.ok(read('src/ui/popups/climate/climate_popup.cpp').includes('apply_card_color(ctx, color, false);'));
assert.match(read('src/ui/popups/light/light_popup.cpp'),
  /apply_card_cutouts\(ctx\);\s*apply_mode_visibility\(ctx\);\s*update_preview\(ctx\);/);
// Editable controls restyle when their card color changed.
assert.match(read('src/types/value/value_control.cpp'),
  /void editable_control_refresh\(EditableControl\* c\) \{\s*if \(!c \|\| !c->active\) return;\s*\/\/[^\n]*\s*apply_control_colors\(c\);/);
// The shell body setter for the other popups.
assert.ok(read('src/ui/popups/popup_shell.cpp').includes('void popup_shell_follow_tile_color(uint32_t color) {'));
console.log('Open popups follow their tile color');

// The shell frame takes the color in the same call as the body; one loop later
// (sync_popup_shell) the whole popup was drawn a second time (S3 b742).
{
  const shellSource = read('src/ui/popups/popup_shell.cpp');
  const follow = shellSource.slice(shellSource.indexOf('void popup_shell_follow_tile_color'), shellSource.indexOf('void popup_shell_delete_popups'));
  assert.ok(follow.includes('lv_obj_set_style_bg_color(shell.active->body, value, 0);') &&
    follow.includes('lv_obj_set_style_bg_color(shell.frame, value, 0);'), 'body and frame change color together');
  // A popup that colored its own body first must not end the call before
  // the frame: that return kept the second redraw alive (S3 b743).
  assert.ok(!/lv_color_eq\(lv_obj_get_style_bg_color\(shell\.active->body, LV_PART_MAIN\), value\)\) return;/.test(follow),
    'no return on the body color alone');
  assert.ok(follow.includes('if (lv_color_eq(lv_obj_get_style_bg_color(shell.frame, LV_PART_MAIN), value)) return;'),
    'the frame is checked on its own');
}
