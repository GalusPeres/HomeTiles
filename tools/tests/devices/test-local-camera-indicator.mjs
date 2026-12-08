// Built-in camera privacy indicator: a gently pulsing red stripe in the top
// grid margin whose ends fade out, and a pill hanging from it that is laid out
// like a 2x0.5 tile with the popup shadow (the first user of a pill that later
// notifications can share), above every screen, popup and the screensaver.
// A tap on the pill only ends the running live stream: nothing is paused or
// stored, and Home Assistant can open the camera again right away. The pause
// is a Home Assistant switch only and is not persisted.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {cppFunctionDefinitions} from '../../lib/cpp-source.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = relative => fs.readFileSync(path.join(root, relative), 'utf8').replaceAll('\r\n', '\n');
const indicator = read('src/ui/shared/camera_indicator.h');
const service = read('src/video/local_camera/local_camera.cpp');
const api = read('src/video/local_camera/local_camera.h');
const contract = read('src/video/local_camera/local_camera_contract.h');
const request = read('src/video/local_camera/local_camera_request.h');
const ui = read('src/ui/ui_manager.cpp');
const i18nHeader = read('src/core/i18n/i18n.h');
const i18nTables = read('src/core/i18n/i18n.cpp');
const tileConfig = read('src/tiles/config/tile_config.h');
const compact = read('src/tiles/runtime/compact_sensor_layout.h');
const popupShell = read('src/ui/popups/popup_shell.cpp');

// Stripe: the profile's own grid margin minus one pixel (V2 3 px; the grid's
// whole-gap margin since b300 made it 15 px thick, user 2026-10-11), fixed
// width, never clickable,
// static. The wings fade out towards their outer ends, the section along the
// pill stays solid. No animation: it would redraw and rotate part of the
// screen every frame while the camera shares the 2D-DMA with the display.
assert.match(indicator, /constexpr int kStripeHeight = Device::kProfile\.grid_pad > 1 \? Device::kProfile\.grid_pad - 1 : 1;/);
assert.match(indicator, /lv_obj_remove_flag\(part, static_cast<lv_obj_flag_t>\(LV_OBJ_FLAG_CLICKABLE/,
  'The stripe never takes touch input');
assert.doesNotMatch(indicator, /lv_obj_set_width\(/, 'The stripe no longer grows and shrinks');
assert.match(indicator, /setFadeGradient\(ui\.left, lv_color_hex\(kRed\), LV_OPA_TRANSP, LV_OPA_COVER, 0, kFadeStop\);/);
assert.match(indicator, /setFadeGradient\(ui\.right, lv_color_hex\(kRed\), LV_OPA_COVER, LV_OPA_TRANSP, 255 - kFadeStop, 255\);/);
assert.match(indicator, /lv_obj_set_style_bg_grad_dir\(obj, LV_GRAD_DIR_HOR, 0\);/);
assert.doesNotMatch(indicator, /lv_anim_/, 'No animation');
assert.match(indicator, /ui\.bar = createStripePart\(pill_x, pill_width\);/, 'Solid stripe along the pill');
assert.match(indicator, /ui\.left = createStripePart\(pill_x - wing_width, wing_width\);/);
assert.match(indicator, /ui\.right = createStripePart\(pill_x \+ pill_width, wing_width\);/);
{
  const stop = Number(indicator.match(/kFadeStop = (\d+);/)[1]);
  assert.ok(stop > 0 && stop < 255, 'The outer ends fade out');
}

// Pill: hangs from the stripe (top edge 0), a 2x0.5 tile with the shared
// half-height tile content, the tile radius, the webcam icon and the popup
// card shadow.
assert.match(indicator, /lv_obj_set_pos\(ui\.pill, pill_x, 0\);/);
assert.match(indicator, /constexpr float kPillSpan = 2\.0f;/);
assert.match(indicator, /tile_geometry::extent\(0\.0f, kPillSpan, GRID_CELL_W, GRID_GAP\)/);
// The pill reaches the bottom edge of the half tiles in the top row; its
// tile part sits exactly where such a half tile sits.
assert.match(indicator, /const int tile_height = tile_geometry::extent\(0\.0f, 0\.5f, GRID_CELL_H, GRID_GAP\);\s*const int pill_height = GRID_PAD_TOP \+ tile_height;/,
  'Same rounding as the half tiles (apply_fractional_tile_geometry)');
assert.match(indicator, /lv_obj_set_size\(ui\.pill, pill_width, pill_height\);/);
assert.match(indicator, /lv_obj_set_pos\(ui\.card, 0, GRID_PAD_TOP\);/);
assert.match(indicator, /lv_obj_set_size\(ui\.card, pill_width, tile_height\);/);
// Contour border (global tile border setting only): outline frame for the
// sides and bottom, clipped below the fillets, as bright as the icon disc;
// border ring in the fillets that fades out towards the stripe. No lines
// along the stripe.
assert.doesNotMatch(indicator, /apply_global_tile_border\(/, 'Own brighter outline, not the shared tile style');
assert.match(indicator, /constexpr lv_opa_t kBorderOpa = kDiscOpa;/);
assert.match(indicator, /lv_obj_set_style_outline_pad\(ui\.frame, -1, 0\);\s*lv_obj_set_style_outline_color\(ui\.frame, lv_color_white\(\), 0\);\s*lv_obj_set_style_outline_opa\(ui\.frame, kBorderOpa, 0\);/);
assert.match(indicator, /lv_obj_set_style_outline_width\(ui\.frame, border \? 1 : 0, 0\);/,
  'The outline follows the tile border setting');
assert.match(indicator, /ui\.frame = lv_obj_create\(ui\.frame_clip\);/);
assert.match(indicator, /const int frame_top = kStripeHeight \+ fillet;/);
assert.match(indicator, /lv_obj_set_pos\(ui\.frame_clip, ui\.pill_x, frame_top\);/);
assert.match(indicator, /lv_obj_set_pos\(ui\.frame, 0, -radius\);/);
assert.doesNotMatch(indicator, /line_left|line_right/, 'No border lines along the stripe');
assert.match(indicator, /if \(d2 >= radius2 && d2 < ring2\) ring \+= 1\.0f - std::atan2\(dy, dx\) \* kQuarterTurnInv;/);
assert.match(indicator, /inline bool bordersEnabled\(\) \{ return configManager\.getConfig\(\)\.tile_borders; \}/);
assert.doesNotMatch(indicator, /apply_global_tile_border\(ui\.pill\)/);
assert.match(indicator, /lv_obj_remove_flag\(ui\.card, static_cast<lv_obj_flag_t>\(LV_OBJ_FLAG_CLICKABLE/,
  'Taps on the tile part reach the pill');
assert.ok(indicator.indexOf('lv_obj_t* top = lv_obj_create(ui.pill)') < indicator.indexOf('ui.card = lv_obj_create(ui.pill)'),
  'The tile part (content, border) lies above the square-corner block');
assert.match(indicator, /ui_surface_style::apply_radius\(ui\.pill, tile_layout::scale_480\(22\), 0\);/);
assert.match(indicator, /compact_sensor_layout::apply_content\(ui\.card, ui\.icon, ui\.title, ui\.hint, pill_width\);/);
assert.match(indicator, /getMdiChar\("webcam"\)/);
// Darker red, and a stronger icon disc than on tiles (red background).
assert.match(read('src/ui/tabs/tiles/home_bar.h'), /constexpr uint32_t kCameraRed = 0xC62828;/);
assert.match(indicator, /constexpr lv_opa_t kDiscOpa = 64;/);
assert.match(indicator, /lv_obj_set_style_bg_opa\(disc, kDiscOpa, 0\);/);
// The popups' card shadow (popup_layout::apply_card_shadow), the pill too.
assert.ok(popupShell.includes('popup_layout::apply_card_shadow(parts.card);'), 'popup reference shadow');
assert.ok(indicator.includes('popup_layout::apply_card_shadow(ui.pill);'), 'pill shadow');
assert.match(indicator, /lv_label_set_text\(ui\.title, strings\.local_camera_indicator_active\);/);
assert.match(indicator, /lv_label_set_text\(ui\.hint, strings\.local_camera_indicator_end\);/);
assert.doesNotMatch(indicator, /lv_label_set_text\([^,]+, "[^"]/, 'No hard-coded UI text');
// Square top corners flowing into the stripe through concave fillets; no
// pressed colour, so the joined shape stays uniform.
assert.match(indicator, /lv_obj_set_size\(top, pill_width, pill_height \/ 2\);/);
// The fillets use the tile radius (same as the pill corners) and are redrawn
// while visible when the setting or the Web Admin preview changes it.
// Fillets: half the tile radius; buffers in PSRAM, not in internal RAM.
assert.match(indicator, /inline int filletRadius\(\) \{ return std::clamp\(tileRadius\(\) \/ 2, 1, kMaxFillet\); \}/);
assert.match(indicator, /constexpr int kMaxFillet = \(tile_radius::maximum\(Device::kGridCellH, GRID_GAP\) \+ 1\) \/ 2;/);
assert.match(indicator, /LV_CANVAS_BUF_SIZE\(kMaxFillet, kMaxFillet, 32, LV_DRAW_BUF_STRIDE_ALIGN\)/);
assert.match(indicator, /heap_caps_malloc\(kBufferBytes, MALLOC_CAP_SPIRAM \| MALLOC_CAP_8BIT\)/);
assert.doesNotMatch(indicator, /static uint8_t buffers/, 'No static fillet buffers in internal RAM');
assert.match(indicator, /drawFillet\(ui\.fillet_left, ui\.fillet_buffers\[0\], fillet, ui\.pill_x - fillet, true, border\);/);
assert.match(indicator, /drawFillet\(ui\.fillet_right, ui\.fillet_buffers\[1\], fillet, ui\.pill_x \+ ui\.pill_width, false,\s*border\);/);
assert.match(indicator, /if \(!visible\) return;[\s\S]{0,320}?\s*updateShape\(ui\);\s*keepOnTop\(ui\);/);
// Style (Web Admin, experimental): none hides everything, line keeps only the
// stripe, pill adds the pill, its fillets and border.
assert.match(indicator, /const local_camera::IndicatorStyle style = local_camera::indicatorStyle\(\);\s*const bool visible =\s*style != local_camera::IndicatorStyle::None && local_camera::indicatorActive\(\);/);
assert.match(indicator, /setVisible\(ui, visible, style == local_camera::IndicatorStyle::Pill && pillAllowed\(\)\);/);
assert.match(indicator, /for \(lv_obj_t\* part : \{ui\.bar, ui\.left, ui\.right\}\) setShown\(part, visible\);/);
assert.match(indicator, /for \(lv_obj_t\* part : \{ui\.pill, ui\.frame_clip, ui\.fillet_left, ui\.fillet_right\}\) \{\s*setShown\(part, with_pill\);/);
assert.match(indicator, /if \(radius == ui\.radius && fillet == ui\.fillet && border == ui\.border\) return;/);
assert.match(indicator, /lv_obj_set_pos\(canvas, x, kStripeHeight\);/);
assert.doesNotMatch(indicator, /constexpr int kFillet =/, 'No fixed fillet size');
// Square top block covers the largest radius; pill bottom = half-tile bottom:
// extent(0, 0.5) = lround(0.5 * 161) - 16 = 65, so rows 0..69 like the half
// tiles in the screenshot (one row more than header_height() gave).
{
  const extent = Math.round(0.5 * (145 + 16)) - 0 - 16;
  assert.equal(extent, 65);
  assert.equal(5 + extent, 70);
  assert.ok(Math.floor((5 + extent) / 2) >= Math.floor((145 - 16 + 2) / 4));
}
assert.doesNotMatch(indicator, /LV_STATE_PRESSED/);
{
  const stop = Number(indicator.match(/kFadeStop = (\d+);/)[1]);
  const maxFillet = (Math.floor((145 - 16 + 2) / 4) + 1) >> 1;
  assert.ok(208 * (1 - stop / 255) >= maxFillet, 'The wing is solid where the largest fillet meets it');
}
// Fillet coverage: the corner between stripe and pill is filled, the far
// corner is empty (same maths as createFillet, left side).
{
  const f = 12, n = 4;
  const coverage = (column, y) => {
    let covered = 0;
    for (let sy = 0; sy < n; ++sy) for (let sx = 0; sx < n; ++sx) {
      const dx = column + (sx + 0.5) / n, dy = f - (y + (sy + 0.5) / n);
      if (dx * dx + dy * dy >= f * f) ++covered;
    }
    return covered / (n * n);
  };
  assert.equal(coverage(f - 1, 0), 1, 'Joint of stripe and pill side');
  assert.equal(coverage(0, f - 1), 0, 'Outside the curve');
  // Border ring weight: full where the curve meets the pill side, zero at the
  // stripe (same formula as drawFillet).
  const weight = (dx, dy) => 1 - Math.atan2(dy, dx) * (2 / Math.PI);
  assert.equal(weight(f, 0), 1);
  assert.ok(Math.abs(weight(0, f)) < 1e-9);
  assert.ok(weight(f * 0.7, f * 0.7) > 0.4 && weight(f * 0.7, f * 0.7) < 0.6);
}
// Half-height tiles and the pill share one content layout.
// The pill passes no value size choice, so its hint keeps the title size.
assert.match(compact, /inline void apply_content\(lv_obj_t\* card, lv_obj_t\* icon, lv_obj_t\* title, lv_obj_t\* value, int width,\s*uint8_t value_choice = 0\)/);
assert.match(compact, /apply_fractional_tile_geometry\(card, tile\);\s*apply_content\(card, icon, title, value,/);

// A tap ends the stream, it never pauses or disables the camera.
assert.match(indicator, /local_camera::endStream\(\);/);
assert.doesNotMatch(indicator, /setPaused\(|setEnabled\(/);

// Stacking: pill below the stripe (its shadow never darkens the stripe), all
// of them above later popups and the screensaver.
assert.match(indicator, /lv_obj_t\* parts\[\] = \{ui\.pill, ui\.frame_clip, ui\.bar, ui\.left, ui\.right,\s*ui\.fillet_left, ui\.fillet_right\};/);
assert.match(indicator, /if \(part\) order\[count\+\+\] = part;/, 'Only the parts that exist (the circle has no fillets)');
const pillBranch = indicator.slice(indicator.indexOf('  // Pill first:'));
assert.ok(pillBranch.indexOf('ui.pill = lv_button_create') < pillBranch.indexOf('ui.bar = createStripePart'),
  'The stripe is created above the pill');

// The head bar layout (user 2026-10-08): the pill would cover the head and
// the first tile row; a circle with the webcam icon in every head takes its
// place, part of the head like the time so popups lie over it (user
// 2026-10-14: on the top layer it stood above popups and their shadow), under
// the same stripe, and a tap ends the stream the same way.
const headBranch = indicator.slice(indicator.indexOf('  if (grid_layout::head_bar()) {'), indicator.indexOf('  // Pill first:'));
assert.match(headBranch, /ui\.head = true;\s*ui\.bar = createStripePart\(pill_x, pill_width\);/);
assert.doesNotMatch(headBranch, /ui\.pill =/, 'No circle on the top layer');
assert.match(headBranch, /return;\s*\}\s*$/, 'No pill parts with the circle');
assert.match(indicator, /if \(ui\.head\) return;  \/\/ The circle has no fillets or border\./);
assert.match(indicator, /if \(with_pill && !ui\.head\) \{/, 'No pill texts on the circle');
// The heads are built again when the circle comes or goes.
assert.match(indicator, /const bool circle = ui\.head && visible && style == local_camera::IndicatorStyle::Pill;\s*if \(circle != ui\.head_circle\) \{\s*ui\.head_circle = circle;\s*tiles_rebuild_heads\(false\);/);
const bar = read('src/ui/tabs/tiles/home_bar.cpp');
const circle = bar.slice(bar.indexOf('static void add_camera_circle(lv_obj_t* bar, const Geometry& g, int right) {'));
// Before the time, or before a voice timer's pill (timer_ui.h) or the
// messages' bell (message_ui.h) when one shows.
assert.match(bar, /const int status_left =\s*pill \? pill_left : bell \? bell_left : config\.head_clock \? time_left : time_left \+ g\.time_w;\s*g_status_left = status_left;\s*add_camera_circle\(bar, g, status_left - g\.disc \/ 5\);/,
  'Every head builds it');
assert.match(circle, /if \(local_camera::indicatorStyle\(\) != local_camera::IndicatorStyle::Pill \|\|\s*!local_camera::indicatorActive\(\)\)\s*return;/);
assert.match(circle, /lv_obj_t\* circle = lv_button_create\(bar\);/, 'A child of the head');
// In the middle of the screen; with pages the dots hold the middle and the
// circle sits before the time (user 2026-10-12).
assert.match(circle, /const int x = tile_layouts::pages\(pages\) \? right - g\.disc : \(grid_layout::screen_w\(\) - g\.disc\) \/ 2;/);
assert.match(circle, /lv_obj_set_pos\(circle, x, g\.center_y - g\.disc \/ 2\);\s*lv_obj_set_size\(circle, g\.disc, g\.disc\);/,
  'The page circle\'s size on the head\'s centre line');
assert.match(circle, /lv_label_set_text\(icon, getMdiChar\("webcam"\)\.c_str\(\)\);/);
// The page circle's grey with the red icon (user 2026-10-11: the full red
// circle was too loud, "Grauer Kreis"): one tone for the Home circle and the
// camera circle; the heads are built again when the theme changes.
assert.match(circle, /lv_obj_set_style_bg_color\(circle, lv_color_hex\(page_circle_tone\(\)\.disc\), 0\);/);
assert.match(circle, /lv_obj_set_style_text_color\(icon, lv_color_hex\(settings_style::tone\(head_base\(\), kCameraRed\)\.icon\), 0\);/);
assert.ok(bar.includes('settings_style::Tone page_circle_tone() { return settings_style::tone(head_base(), settings_style::kGearColor); }') &&
  bar.includes('const settings_style::Tone tone = page_circle_tone();'), 'Home and camera circle share one tone');
assert.doesNotMatch(circle, /lv_color_white\(\)/, 'No white icon on a red circle any more');
assert.match(circle, /lv_obj_add_event_cb\(circle, camera_circle_event, LV_EVENT_CLICKED, nullptr\);/);
assert.match(bar, /static void camera_circle_event\(lv_event_t\*\) \{ local_camera::endStream\(\); \}/);
assert.match(read('src/ui/tabs/tiles/home_bar.h'), /constexpr uint32_t kCameraRed = 0xC62828;/);
assert.match(indicator, /constexpr uint32_t kRed = home_bar::kCameraRed;/);
assert.match(indicator, /constexpr uint32_t kPollMs = 100;/);
assert.match(indicator, /if \(started \|\| !local_camera::supported\(\)\) return;/,
  'Devices without a camera never create the timer');
assert.match(ui, /#include "src\/ui\/shared\/camera_indicator\.h"/);
assert.match(ui, /camera_indicator::init\(\);\s*\n\s*Serial\.println\("\[UI\] UI built"\);/);

// Translations: every language has the title and the hint.
assert.match(i18nHeader, /const char\* local_camera_indicator_active;\s*const char\* local_camera_indicator_end;/);
assert.doesNotMatch(i18nHeader, /local_camera_indicator_paused/);
for (const [title, hint] of [['Kamera aktiv', 'Tippen zum Beenden'], ['Camera active', 'Tap to end'],
                             ['Caméra active', 'Toucher pour arrêter']]) {
  assert.ok(i18nTables.includes(`"${title}",\n    "${hint}",`), `${title} / ${hint}`);
}

// Activity: set right before the sensor starts streaming, cleared by the
// standby every stop path runs, held briefly after.
assert.match(api, /bool indicatorActive\(\);/);
const fns = cppFunctionDefinitions(service);
const body = name => {
  const found = fns.find(item => item.name === name);
  assert.ok(found, `${name} must exist`);
  return found.body;
};
assert.match(body('sensorStandby'), /if \(g_sensor_capturing\.exchange\(false\)\) \{\s*const bool skip_hold = g_indicator_skip_hold\.exchange\(false\);\s*g_indicator_hold_until_ms\.store\(millis\(\) \+ \(skip_hold \? 0 : kIndicatorHoldMs\)\);/);
assert.equal((service.match(/g_sensor_capturing\.store\(true\);\s*(?:err = )?g_sensor\.setStream\(true\);/g) || []).length, 1,
  'Only the live stream marks the capture (no pill for thumbnail snapshots)');
assert.match(service, /No indicator for single still images[\s\S]*?\n  err = g_sensor\.setStream\(true\);/);
assert.match(body('indicatorActive'), /if \(g_sensor_capturing\.load\(\)\) return true;/);

// endStream(): ends the current session and ignores its keepalives; other
// sessions start normally. Nothing is stored.
assert.match(api, /bool endStream\(\);/);
const endStream = body('endStream');
assert.match(endStream, /if \(!g_session\.valid\) return false;/);
assert.match(endStream, /snprintf\(g_ended_session, sizeof\(g_ended_session\), "%s", g_session\.session\);/);
assert.match(endStream, /endStreamSession\(StopReason::StreamStop\);/);
assert.doesNotMatch(endStream, /prefs|g_paused|g_enabled/);
assert.match(endStream, /if \(g_stream_running\.load\(\)\) g_indicator_skip_hold\.store\(true\);/,
  'The pill disappears right after the tap');
assert.match(body('handleStreamCommand'),
  /if \(g_ended_session\[0\] != '\\0' && strcmp\(g_ended_session, command\.session\) == 0\) \{[\s\S]*?return;\s*\}\s*const bool new_session =/);
// The retained status names the ended session so the Bridge closes its
// viewers and gives the next viewer a new session; still images stay allowed.
assert.match(endStream, /endStreamSession\(StopReason::StreamStop\);[\s\S]*?publishStatus\(\);/);
assert.match(body('currentStatusFields'), /if \(g_ended_session\[0\] != '\\0'\) fields\.ended_session = g_ended_session;/);
assert.match(contract, /if \(isProtocolToken\(fields\.ended_session\) && !append\("ended", fields\.ended_session\)\)/);
assert.doesNotMatch(service, /endedViewerActive|g_ended_seen_ms/);

// The stripe stays above popups and the screensaver; the pill belongs to the
// tile grids and hides on Settings and under every open top-layer overlay.
assert.match(indicator, /lv_obj_add_event_cb\(lv_layer_top\(\), detail::onTopLayerChanged, LV_EVENT_CHILD_CREATED, nullptr\);/);
assert.match(indicator, /lv_obj_add_event_cb\(lv_layer_top\(\), detail::onTopLayerChanged, LV_EVENT_CHILD_CHANGED, nullptr\);/);
// The stripe exists in both layouts (the head bar has no pill).
assert.match(indicator, /if \(busy \|\| !ui\.bar \|\| !ui\.visible\) return;\s*busy = true;\s*refresh\(ui\);\s*busy = false;/);
assert.match(indicator, /if \(!ui\.bar\) \{\s*if \(!visible\) return;\s*create\(ui\);\s*\}/);
assert.match(indicator, /inline void poll\(lv_timer_t\*\) \{ refresh\(objects\(\)\); \}/);
// Tab switches set the pill before the switch is drawn (b27 hid it one poll
// later, visibly over the Settings page). The Settings refresh marks the whole
// page, so the stripe on the top layer is drawn in the same full-width bands
// from the top (b27 kept only pieces after a framebuffer clear; b28 drew the
// faded ends after the controls; the clear and the per-control areas went in
// b589, user 2026-10-28).
{
  const ui = read('src/ui/ui_manager.cpp');
  const partial = ui.slice(ui.indexOf('if (partial_settings_switch) {\n    lv_display_enable_invalidation(disp, true);'));
  assert.match(partial, /^if \(partial_settings_switch\) \{\s*lv_display_enable_invalidation\(disp, true\);\s*\/\/[^\n]*\n\s*camera_indicator::refreshNow\(\);/);
  const refresh = partial.slice(0, partial.indexOf('lv_refr_now(disp);'));
  assert.ok(refresh.includes('lv_obj_invalidate(tab_panels[index]);'), 'the whole Settings page is marked');
  assert.doesNotMatch(refresh, /displayFillScreen|lv_obj_invalidate\(child\)/, 'no framebuffer clear, no area per control');
  assert.match(ui, /camera_indicator::refreshNow\(\);\s*lv_obj_invalidate\(lv_scr_act\(\)\);/);
  assert.match(indicator, /inline void invalidateVisible\(\) \{[\s\S]*?for \(lv_obj_t\* part : \{ui\.bar, ui\.left, ui\.right\}\) lv_obj_invalidate\(part\);/);
}
assert.match(indicator, /constexpr uint8_t kSettingsTab = 3;/);
// Closed popups stay parked but visible on the top layer (b26 hid the pill for
// good on the 8-inch and the V2): the shell and the screensaver decide.
assert.match(indicator, /return tab != UINT8_MAX && tab != kSettingsTab && !popup_shell_active\(\) &&\s*!image_screensaver_covers_ui\(\);/);
// The shell moves its objects with the display's invalidation off
// (SceneChange). A pill shown then marked no area: after a popup closed it
// came back cut to the popup's area (Tab5, 2026-10-14). It follows in the next
// timer pass instead, with invalidation on again.
assert.match(popupShell, /SceneChange\(\) : display_\(lv_obj_get_display\(shell\.overlay\)\) \{\s*lv_display_enable_invalidation\(display_, false\);/);
assert.match(indicator, /inline void onTopLayerChanged\(lv_event_t\*\) \{\s*if \(!lv_display_is_invalidation_enabled\(lv_display_get_default\(\)\)\) \{\s*lv_async_call_cancel\(refreshLater, nullptr\);\s*lv_async_call\(refreshLater, nullptr\);\s*return;\s*\}\s*refreshGuarded\(\);/);
assert.match(indicator, /inline void refreshLater\(void\*\) \{\s*if \(lv_display_is_invalidation_enabled\(lv_display_get_default\(\)\)\) refreshGuarded\(\);/);
// The screensaver covers the UI from its overlay's creation on, not only after
// its ~0.5 s setup (b28 showed the pill over the opening screensaver).
{
  const saver = read('src/ui/screensaver/image_screensaver.cpp');
  assert.match(saver, /bool image_screensaver_covers_ui\(\) \{\s*return g_opening \|\| g_state != nullptr;/);
  const show = saver.slice(saver.indexOf('void show_image_screensaver() {'), saver.indexOf('void hide_image_screensaver() {'));
  assert.ok(show.indexOf('g_opening = true;') < show.indexOf('st->overlay = lv_obj_create(lv_layer_top());'));
  assert.match(show, /g_state = st;\s*g_opening = false;/);
  assert.doesNotMatch(show.slice(show.indexOf('g_opening = true;'), show.indexOf('g_opening = false;')), /return;/,
    'No early return leaves the flag set');
}
assert.doesNotMatch(indicator, /overlayOpen|lv_obj_get_child_count\(layer\);[\s\S]*LV_OBJ_FLAG_HIDDEN\)\) \{\s*return true;/,
  'No guess from the top-layer children');
const shellSource = read('src/ui/popups/popup_shell.cpp');
assert.match(shellSource, /bool popup_shell_active\(\) \{ return shell\.active != nullptr; \}/);
assert.match(shellSource, /shell\.active = binding;\s*lv_obj_set_parent\(owner, lv_layer_top\(\)\);[\s\S]*?lv_obj_set_parent\(shell\.overlay, g_screensaver_open \? lv_layer_top\(\) : lv_screen_active\(\)\);/,
  'The shell is active before it leaves the top layer, whose change event refreshes the pill');
assert.match(shellSource, /void hide_popup_shell\(lv_obj_t\* body\) \{[\s\S]*?detach\(\);\s*lv_obj_add_flag\(shell\.overlay, LV_OBJ_FLAG_HIDDEN\);\s*lv_obj_set_parent\(shell\.overlay, lv_layer_top\(\)\);/);
for (const popup of ['camera', 'climate', 'cover', 'energy', 'light', 'media', 'pin', 'sensor', 'weather']) {
  assert.match(read(`src/ui/popups/${popup}/${popup}_popup.cpp`), /show_popup_shell\(/, ` ${popup} opens through the shell`);
}

// Encode only frames the sender can take: a pending frame is waited for (at
// most one frame interval) instead of being replaced by a fresh encode.
const upload = read('src/video/local_camera/local_camera_upload.cpp');
assert.match(upload, /bool framePending\(\) \{[\s\S]*?slot\.state == SlotState::Ready/);
const capture = body('streamCaptureFrame');
assert.ok(capture.indexOf('local_camera_upload::framePending()') < capture.indexOf('Dma2dArbiterGuard'),
  'The pending check comes before the encoder takes the 2D-DMA');
assert.match(capture, /if \(local_camera_upload::framePending\(\)\) \{\s*noteUploadBusy\(run\);\s*return;\s*\}/);
assert.match(body('noteUploadBusy'), /\+\+run\.window\.busy;[\s\S]*?reducedQuality/);

// Pause (Home Assistant switch only): RAM-only, refuses snapshots and streams,
// stops a running stream and a snapshot in progress, keeps the Bridge
// capability. The persisted pause of b17 is removed on boot.
assert.match(api, /bool paused\(\);\s*\/\/[^\n]*\n\s*bool setPaused\(bool paused\);/);
assert.doesNotMatch(body('setPaused'), /prefs|putBool/, 'The pause is not persisted');
assert.match(body('setPaused'), /g_paused\.store\(paused\);[\s\S]*?publishStatus\(\);/);
assert.match(service, /constexpr char kPrefsLegacyPausedKey\[\] = "lcam_pause";/);
assert.match(body('begin'), /legacy_pause = prefs\.isKey\(kPrefsLegacyPausedKey\);/);
assert.match(body('begin'), /if \(legacy_pause\) \{[\s\S]*?writable\.remove\(kPrefsLegacyPausedKey\);/);
assert.doesNotMatch(service, /g_paused\.store\(prefs\./, 'A stored pause is never loaded');
assert.match(body('currentGate'), /in\.enabled = g_enabled\.load\(\) && !g_paused\.load\(\);/);
assert.match(body('streamStopCondition'), /if \(!g_enabled\.load\(\) \|\| g_paused\.load\(\)\) return StopReason::Disabled;/);
assert.match(body('abortRequested'), /g_paused\.load\(\)/);
assert.match(body('handleCommandPayload'), /if \(!g_enabled\.load\(\) \|\| g_paused\.load\(\)\) \{\s*code = ErrorCode::Disabled;/);
assert.doesNotMatch(body('bridgeCapability'), /g_paused/, 'A pause keeps the camera in Home Assistant');
assert.match(body('currentStatusFields'), /if \(g_paused\.load\(\)\) \{\s*fields\.state = PublicState::Disabled;\s*fields\.paused = true;/);
assert.match(contract, /if \(fields\.paused\) \{[\s\S]*?",\\"paused\\":true"/);
// Home Assistant pause/resume commands on the camera command topic.
assert.match(request, /enum class CommandKind : uint8_t \{ Snapshot, Stream, StreamStop, Pause, Resume \};/);
assert.match(body('handleCommandPayload'), /command\.kind == CommandKind::Pause \|\| command\.kind == CommandKind::Resume[\s\S]*?setPaused\(pause\);/);

// Grid margins: leftover pixels are split between both sides (1280x800: top
// 5, bottom 6) for the tiles, the screensaver tiles and the settings grid.
// The margins come from the shown grid (grid_layout.h): the profile's split
// them like this; the head bar layout has its own.
const gridLayout = read('src/tiles/config/grid_layout.h');
assert.match(gridLayout, /Device::kGridPad \+ extra_y \/ 2,\s*Device::kGridPad \+ extra_y - extra_y \/ 2,/);
assert.match(tileConfig, /static const int& GRID_PAD_TOP = grid_layout::g_shown\.pad_top;/);
assert.match(tileConfig, /static const int& GRID_PAD_BOTTOM = grid_layout::g_shown\.pad_bottom;/);
assert.match(tileConfig, /static_assert\(grid_layout::profile_grid\(\)\.pad_left >= Device::kGridPad/);
for (const [file, obj] of [['src/ui/tabs/tiles/tab_tiles_unified.cpp', 'grid'],
                           ['src/ui/screensaver/image_screensaver.cpp', 'st->slot_grid']]) {
  const source = read(file);
  for (const side of ['left', 'right', 'top', 'bottom']) {
    assert.ok(source.includes(`lv_obj_set_style_pad_${side}(${obj}, GRID_PAD_${side.toUpperCase()}, 0);`),
      `${file} ${side}`);
  }
}
// Settings keeps the profile grid's margins whatever the tiles show.
{
  const source = read('src/ui/tabs/settings/tab_settings.cpp');
  for (const side of ['left', 'right', 'top', 'bottom']) {
    assert.ok(source.includes(`lv_obj_set_style_pad_${side}(tab, grid_layout::profile_grid().pad_${side}, 0);`),
      `tab_settings.cpp ${side}`);
  }
}
// Exact numbers for the 1280x800 profiles: 7x5 cells of 168x145, gap 16, pad 4.
{
  const extraY = 800 - (5 * 145 + 4 * 16 + 2 * 4);
  assert.equal(extraY, 3);
  assert.equal(4 + Math.floor(extraY / 2), 5);
  assert.equal(4 + extraY - Math.floor(extraY / 2), 6);
  // Pill 2x0.5 tile: 352 x 65 (top-row half tile); stripe 60 % of 1280 =
  // 768, wings 208 each.
  assert.equal(2 * 168 + 16, 352);
  assert.equal(Math.round(0.5 * (145 + 16)) - 16, 65);
  assert.equal((1280 * 600 / 1000 - 352) / 2, 208);
}

console.log('Local camera indicator, stream end, pause and grid margin contract OK');
