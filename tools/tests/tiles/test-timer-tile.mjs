// Timer tile (types/timer): the stable type ID and its registry entry, the
// policies it joins, its preset length (stored, saved, loaded; empty = a
// link tile), the loop wiring, the link and preset tiles, the central
// translations it shows in every language, the icon picked from a timer's
// name (timer_icons.h with each language's word list) and the preset logic
// (timer_preset.h), host-compiled, and the Web Admin preview.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {extractDeliveredFunction, readRepoFile, repoRoot} from '../../lib/admin-source.mjs';

const read = (file) => readRepoFile(file).replace(/\r\n?/g, '\n');

// --- Stable ID, registry, policies ------------------------------------------
const tileType = read('src/types/tile_type.h');
assert.match(tileType, /TILE_VACUUM = 29,\n(?:\s*\/\/.*\n)*\s*TILE_TIMER = 30\n\};/, 'TILE_TIMER is appended as 30');
const registry = read('src/types/types_registry.cpp');
assert.match(registry, /\{\s*TILE_TIMER,\s*"Timer",\s*"timer_tile",\s*"timer_tile",\s*"timer_tile",\s*nullptr,\s*"loadTimerFields",\s*"saveTimerFields",\s*"resetTimerFields",\s*0x2A2A2A,\s*false,\s*render_timer_wrapper,\s*apply_timer_wrapper,\s*append_timer_fields_wrapper,\s*append_timer_styles,\s*append_timer_scripts\s*\}/);
assert.match(registry, /case TILE_TIMER: return tr\.timer_default_name;/);
assert.match(registry, /if \(entry\.type == TILE_TIMER && !voice_timers::supported\(\)\) continue;/,
             'the type list offers the Timer tile on speaker boards only');
const policy = read('src/types/tile_type_policy.h');
assert.match(policy, /tileTypeHasFixedIconColorOnly\(int type\) \{[^}]*type == TILE_TIMER;/);
for (const name of ['entityTileStoresSensorEntity', 'tileTypeUsesCachedEntityState', 'tileTypeStoresPopupMode',
                    'tileTypeHasDynamicMqttRoute', 'tileTypeSubscribesDynamicState', 'tileTypeAllowedInScreensaver']) {
  const body = policy.match(new RegExp(`${name}\\([^)]*\\) \\{[^}]*\\}`))[0];
  assert.doesNotMatch(body, /TILE_TIMER/, `${name}: the Timer tile has no entity and no screensaver place`);
}
const handler = read('src/types/timer/web_handler.cpp');
assert.match(handler, /tile\.sensor_entity = "";/, 'an earlier type\'s entity goes');
assert.match(read('src/web/admin/tiles/icon-colors.js'), /const ICON_COLOR_FIXED_TYPES = \[[^\]]*'30'\];/);
assert.ok(JSON.parse(read('src/web/admin/bundle.json')).sources.includes('src/types/timer/admin.js'));

// --- The preset's length: stored, saved, loaded --------------------------------
assert.match(read('src/tiles/config/tile_config.cpp'),
  /static bool shouldNormalizeGaugeRange\(TileType type\) \{\n\s+return type != TILE_CLOCK && type != TILE_TIMER;\n\}/,
  'the Timer keeps its seconds in sensor_gauge_min, never a gauge range');
assert.match(handler, /server\.hasArg\("timer_length"\) \? server\.arg\("timer_length"\)\.toInt\(\) : 0/);
assert.match(handler, /tile\.sensor_gauge_min = static_cast<int32_t>\(\n\s+timer_preset::seconds_of\(/);
assert.match(read('src/web/admin/tiles/snapshots.js'),
  /Number\(tile\.type\) === 30 && snapshot && Object\.prototype\.hasOwnProperty\.call\(snapshot, 'timer_length'\)/);
assert.match(read('src/web/admin/tiles/import-export.js'), /\} else if \(safeType === 30\) \{\n[^\n]*\n\s+fd\.append\('timer_length', /);
assert.match(read('src/web/admin/tiles/editor.js'),
  /for \(const \[field, key\] of \[\['_timer_hours', 'timerHours'\], \['_timer_minutes', 'timerMinutes'\],\n\s+\['_timer_seconds', 'timerSeconds'\]\]\) \{\n\s+bindLive\(document\.getElementById\(prefix \+ field\), 'input', key, \(\) => \{\n\s+updateTilePreview\(tab\); updateDraft\(tab\); scheduleAutoSave\(tab\);/);
const html = read('src/types/timer/web_html.cpp');
assert.match(html, /appendHtmlEscaped\(html, tr\.timer_length\);/, 'the field is "Length:"');
// Hours, minutes, seconds like the panel's Timer tab, each with its unit
// above it (user 2026-12-10: "which number is which").
assert.match(html, /append_length_field\(html, tab_id, "timer_hours", tr\.timer_field_hours\);\n\s+html \+= "<b>:<\/b>";\n\s+append_length_field\(html, tab_id, "timer_minutes", tr\.timer_field_minutes\);\n\s+html \+= "<b>:<\/b>";\n\s+append_length_field\(html, tab_id, "timer_seconds", tr\.timer_field_seconds\);/);
assert.match(html, /<div class="timer-length-field"><label for="\)html";[\s\S]*?appendHtmlEscaped\(html, unit\);[\s\S]*?inputmode="numeric" maxlength="2"/);
assert.doesNotMatch(html, /settings-note/, 'no explanation note (user 2026-12-10)');

// --- Loop wiring and lifecycle -----------------------------------------------
const ui = read('src/ui/timers/timer_ui.cpp');
assert.match(ui, /g_tick_ms = now;\n\s+timer_tile::refresh\(\);/, 'the tiles count down on the timer tick');
const renderer = read('src/types/timer/renderer.cpp');
assert.match(renderer, /lv_obj_add_event_cb\(card, forget_view, LV_EVENT_DELETE, view\);/, 'a view goes with its card');
assert.match(renderer, /delete view;/);
// Without a length a link tile, with one a preset tile.
assert.match(renderer, /const uint32_t preset_s = timer_preset::seconds_of\(tile\.sensor_gauge_min\);\n\s+lv_obj_t\* card = preset_s \? render_preset\(/);
assert.match(renderer, /void on_link\(lv_event_t\*\) \{ open_status_card\(voice_timers::count\(\) > 0\); \}/);
assert.match(renderer, /status_menu::open\(running \? status_menu::Tab::Status : status_menu::Tab::Timer\);/);
// A tap on the card outside the Start bar opens the Timer tab; only the bar
// starts (user, 14.12.: a tap on the tile started the timer at once).
assert.match(renderer, /if \(view->running\) \{\n\s+open_status_card\(true\);\n\s+return;\n\s+\}\n\s+if \(!released_on_bar\(\*view\)\) \{\n\s+open_status_card\(false\);\n\s+return;\n\s+\}\n\s+if \(!voice_timers::requestStart\(view->preset_s, view->name\[0\] \? view->name : nullptr\)\)/);
assert.match(renderer, /bool released_on_bar\(const View& view\) \{\n\s+if \(!view\.bar\) return true;[\s\S]*?lv_indev_get_point\(indev, &point\);[\s\S]*?lv_obj_get_coords\(view\.bar, &bar\);\n\s+return lv_area_is_point_on\(&bar, &point, 0\);/);
// The Light tile's header and bar; the bar draws ready and running.
assert.match(renderer, /tile_header::create\(card, shown, false, box\.top\)/);
assert.match(renderer, /tile_icon_disc::icon_title_offsets\(FONT_MDI_ICONS, tile_layout::header_title_font\(\)\)/, 'the link tile is the Folder layout');
assert.match(renderer, /const tone_color::Fill fill = tile_icon_source::control_fill\(view->card, pressed\);/);
assert.match(renderer, /const lv_color_t accent = lv_color_hex\(jewel \? fill\.raised_color : fill\.control_color\);/);
assert.match(renderer, /dsc\.border_color = ui_surface_style::frame_line_for\(card\);/, 'a filled dark card shows its frame line as the track');
assert.match(renderer, /tone_color::lifted\(card, card, false, 0\.06f\)/);
assert.match(renderer, /snprintf\(line, sizeof\(line\), tr\(\)\.timer_of_length, length\);/);
assert.match(renderer, /draw_text\(layer, \{x, area\.y1, x \+ label_w - 1, area\.y2\}, tr\(\)\.timer_start, font, mark\);/);
assert.match(renderer, /tile_icon_disc::set_icon_color\(icon, lv_color_hex\(fixed \? own : timer_ui::kAmber\)\);/,
             'the icon is the timer amber without an own color');
assert.match(renderer, /tile_surface::scope\(view->card\)/, 'later updates draw on the card\'s surface');
assert.match(read('src/tiles/runtime/tile_icon_source.cpp'),
  /surface_pressed = control_fill\(card, true\)\.control_color;/, 'the tile controls and the Timer bar share one fill rule');
// Unnamed timers show their length, never the tile's title (alert, rows).
assert.match(read('src/ui/timers/timer_ui.cpp'), /snprintf\(out, size, tr\(\)\.timer_unnamed, length\);/);
// Voice names arrive in lower case: the first letter is capitalized.
assert.match(read('src/ui/timers/timer_ui.cpp'), /if \(out\[0\] >= 'a' && out\[0\] <= 'z'\) out\[0\] = /);
assert.match(read('src/ui/timers/timer_ui.cpp'), /first\.name\[0\] \? TimerName\(first\)\.text : tr\(\)\.timer_done_title/);
// Visible text only from the central translations: literals hold no words.
for (const call of renderer.matchAll(/(?:set_text|lv_label_set_text|draw_text)\([^,]+,\s*(?:[^,]+,\s*)?"([^"]*)"/g)) {
  assert.doesNotMatch(call[1], /[A-Za-z]/, `literal display text in timer/renderer.cpp: "${call[1]}"`);
}
for (const field of ['timer_default_name', 'timer_start', 'timer_of_length']) {
  assert.match(renderer, new RegExp(`tr\\(\\)\\.${field}`), `the tile shows ${field}`);
}
const scripts = read('src/types/timer/web_scripts.cpp');
for (const key of ['defaultName', 'start']) {
  assert.match(scripts, new RegExp(`append_i18n\\("${key}", tr\\.`), `TIMER_I18N.${key} comes from Strings`);
}

// --- Translations in every language ------------------------------------------
const header = read('src/core/i18n/i18n.h');
const fields = [...header.slice(header.indexOf('struct Strings {'), header.indexOf('const char* code;'))
  .matchAll(/const char\* (\w+);/g)].map((m) => m[1]);
assert.deepEqual(fields.slice(9, 14), ['timer_of_length', 'timer_minutes', 'timer_length', 'timer_unnamed', 'timer_icon_words']);
assert.ok(!fields.includes('timer_tile_note') && !fields.includes('timer_tap_start'), 'the old tile texts are gone');
const i18n = read('src/core/i18n/i18n.cpp');
const tables = new Map([...i18n.matchAll(/static const Strings kStrings(\w+) = \{\n((?:\s+".*",\n){14})/g)]
  .map(([, lang, block]) => [lang, [...block.matchAll(/^\s+"(.*)",$/gm)].map((m) => JSON.parse(`"${m[1]}"`))]));
assert.deepEqual([...tables.keys()].sort(), ['Cs', 'De', 'En', 'Es', 'Fr', 'It', 'Pl', 'Ru', 'Sk']);
const ICONS = new Set(read('src/tiles/icons/mdi_icons.cpp').match(/\{"[a-z0-9-]+", 0x/g).map((m) => m.slice(2, -5)));
for (const [lang, values] of tables) {
  const [ofLength, , length, unnamed, words] = values.slice(9);
  assert.equal((ofLength.match(/%s/g) || []).length, 1, `${lang} timer_of_length keeps one %s`);
  assert.ok(/:$/.test(length) && length.length > 2, `${lang} timer_length is a label with a colon`);
  if (lang === 'Fr') assert.ok(length.endsWith(' :'), 'French puts a no-break space before the colon');
  assert.equal((values[3].match(/%s/g) || []).length, 1, `${lang} timer_set_for keeps one %s`);
  assert.equal((unnamed.match(/%s/g) || []).length, 1, `${lang} timer_unnamed keeps one %s`);
  for (const group of words.split('; ')) {
    const [icon, list] = group.split('=');
    assert.ok(ICONS.has(icon), `${lang}: ${icon} is an MDI icon`);
    for (const word of list.split(', ')) {
      assert.ok(word.length > 0 && word === word.toLowerCase(), `${lang}: "${word}" is a lower-case word`);
    }
  }
}
assert.equal(tables.get('De')[9], 'von %s');
assert.equal(tables.get('De')[11], 'Länge:');
assert.equal(tables.get('De')[3], 'Abgelaufen, gestellt auf %s');
// The bar says only the word (user 2026-12-10: not "Start a timer").
assert.equal(tables.get('De')[8], 'Start');
assert.equal(tables.get('En')[8], 'Start');
for (const [lang, values] of tables) assert.ok(!values[8].includes(' '), `${lang} timer_start is one word`);

// --- The status card's Timer tab and the alert card (user 2026-12-10) -------
const menu = read('src/ui/status/status_menu.cpp');
assert.match(menu, /settings_style::tone\(c\.card, tab == Tab::Timer \? timer_ui::kAmber : settings_style::kGearColor\)/,
             'the Timer tab\'s circle in the timer family');
assert.match(menu, /const uint32_t surface = settings_style::from_icon_card\(c\.card, timer_ui::kAmber\);/);
assert.match(menu, /lv_obj_set_style_bg_color\(go, lv_color_hex\(timer_ui::kAmber\), 0\);/, 'Start filled in the amber');
assert.match(menu, /const int edge = s\(28\);\n\s+const int gap = s\(16\);/, 'the presets 28 from the edges, 16 apart');
assert.match(menu, /lv_obj_set_pos\(pill, edge \+ \(index % kPresetColumns\) \* \(pill_w \+ gap\),/);
const alert = ui.slice(ui.indexOf('void show_ringing() {'), ui.indexOf('// A finished timer: the card'));
assert.match(ui, /uint32_t alert_surface\(\) \{ return settings_style::from_icon_card\(tileDefaultBgColor\(\), kAmber\); \}/,
             'the alert card in the head pill\'s colors');
assert.doesNotMatch(ui, /lv_obj_set_style_border_color\(g_alert\.card, lv_color_hex\(kAmber\)/, 'no amber frame');
assert.match(alert, /g_alert\.bell = icon_label\(disc, "bell-ring", tone\.icon\);/);
// The bell hangs from its top and swings at most 18 degrees: LVGL turns in
// 0.1 degrees, and the table taken times ten once more swung it up to 180
// degrees out of its circle (user 2026-12-10).
assert.match(alert, /lv_obj_set_style_transform_pivot_x\(g_alert\.bell, LV_PCT\(50\), 0\);\n\s+lv_obj_set_style_transform_pivot_y\(g_alert\.bell, LV_PCT\(12\), 0\);/);
const bell = ui.slice(ui.indexOf('int32_t bell_angle('), ui.indexOf('void bell_anim('));
assert.match(bell, /return kAngle\[i - 1\] \+ \(kAngle\[i\] - kAngle\[i - 1\]\) \* \(t_ms - kAt\[i - 1\]\) \/ span;/);
const angles = bell.match(/kAngle\[\] = \{([^}]*)\}/)[1].split(',').map(Number);
assert.ok(Math.max(...angles.map(Math.abs)) <= 180, 'at most 18 degrees (0.1 degree units)');
assert.match(alert, /lv_obj_set_size\(disc, head\.disc, head\.disc\);[\s\S]*?lv_obj_center\(g_alert\.bell\);/, 'the bell centered in its circle');
assert.match(alert, /lv_label_set_text_fmt\(label, tr\(\)\.timer_done_too, TimerName\(g_ring\.timers\[i\]\)\.text\);/,
             'every other finished timer as a row');
assert.match(alert, /name_icon\(g_ring\.timers\[i\], icon, sizeof\(icon\)\);\n\s+lv_obj_center\(icon_label\(round, icon, tone\.icon\)\);/,
             'its icon from its name, at the icon size');
assert.match(alert, /pill_button\(card, button_w, row_h, kAmber,/);
assert.match(alert, /lv_obj_set_size\(card, card_w, y\);/, 'as high as its content');
assert.match(ui, /snprintf\(text, sizeof\(text\), "\+%s", clock\);/, 'the time since it finished');
assert.match(ui, /if \(!g_ring\.count\) g_ring\.done_ms = millis\(\);/);

// --- Icons from the name (host program) --------------------------------------
function findCompiler() {
  for (const candidate of [process.env.CXX, 'clang++', 'g++', 'c++'].filter(Boolean)) {
    const check = spawnSync(candidate, ['--version'], {encoding: 'utf8'});
    if (!check.error && check.status === 0) return candidate;
  }
  return null;
}
const compiler = findCompiler();
if (compiler) {
  const words = (lang) => JSON.stringify(tables.get(lang)[13]);
  // [language, name, icon or "" for no match]; English is the second chance.
  const cases = [
    ['En', 'Pasta', 'pot-steam'], ['En', 'eggs', 'egg'], ['En', 'Steak', 'grill'],
    ['En', 'Laundry', 'washing-machine'], ['En', 'dishwasher', 'dishwasher'], ['En', 'pizza oven', 'pizza'],
    ['En', 'Unicorn', ''], ['En', '', ''], ['En', 'Tea', 'tea'],
    ['De', 'Nudeln', 'pot-steam'], ['De', 'Eier', 'egg'], ['De', 'Ei', 'egg'], ['De', 'Eis', ''],
    ['De', 'Wäsche', 'washing-machine'], ['De', 'Spülmaschine', 'dishwasher'], ['De', 'Bad', 'shower'],
    ['De', 'Badminton', ''], ['De', 'pasta', 'pot-steam'], ['De', 'laundry', 'washing-machine'],
    ['Fr', 'thé', 'tea'], ['Fr', 'Œufs', ''], ['Fr', 'oeufs', 'egg'], ['Fr', 'linge', 'washing-machine'],
    ['Es', 'té', 'tea'], ['Es', 'Huevos', 'egg'], ['Es', 'pan', 'bread-slice'], ['Es', 'pantalla', ''],
    ['Pl', 'jajka', 'egg'], ['Pl', 'lekcja', 'book-open-variant'], ['Pl', 'leki', 'pill'],
    ['Cs', 'vejce', 'egg'], ['Cs', 'prádlo', 'washing-machine'],
    ['Sk', 'vajcia', 'egg'], ['Sk', 'polievka', 'pot-steam'], ['Sk', 'polievanie', 'sprout'],
    ['Ru', 'Паста', 'pot-steam'], ['Ru', 'яйца', 'egg'], ['Ru', 'ЯИЧНИЦА', 'egg'], ['Ru', 'Чай', 'tea'],
    ['Ru', 'Ёлка', ''], ['Ru', 'бегемот', ''], ['Ru', 'бег', 'run'], ['Ru', 'Рис', 'pot-steam'], ['Ru', 'рисование', ''],
    ['It', 'Pasta', 'pot-steam'], ['It', 'uova', 'egg'], ['It', 'tè', 'tea'], ['It', 'tetto', ''],
    ['It', 'Lavatrice', 'washing-machine'], ['It', 'biscotti', 'cookie'], ['It', 'autobus', ''], ['It', 'pillola', 'pill'],
  ];
  const lines = cases.map(([lang, name, icon]) =>
    `  check(${words(lang)}, ${JSON.stringify(name)}, ${JSON.stringify(icon)});`).join('\n');
  const source = String.raw`
#include "src/types/timer/timer_icons.h"
#include "src/types/timer/timer_preset.h"
#include <cstdio>
#include <cstring>
static int failures = 0;
static const char* kEnglish = ${words('En')};
static void check(const char* words, const char* name, const char* want) {
  char icon[timer_icons::kMaxIconChars + 1] = "";
  const bool found = timer_icons::match_any(name, words, kEnglish, icon, sizeof(icon));
  if (found != (want[0] != 0) || (found && strcmp(icon, want) != 0)) {
    printf("'%s': got %s, want %s\n", name, found ? icon : "(none)", want[0] ? want : "(none)");
    ++failures;
  }
}
int main() {
${lines}
  char tiny[4];
  if (timer_icons::match("Pasta", "pot-steam=pasta", tiny, sizeof(tiny))) { puts("icon longer than the buffer"); ++failures; }
  if (timer_icons::match("Pasta", nullptr, tiny, sizeof(tiny))) ++failures;
  // The preset (timer_preset.h): the stored seconds, the name, the match.
  if (timer_preset::seconds_of(0) != 0 || timer_preset::seconds_of(-5) != 0 || timer_preset::seconds_of(420) != 420 ||
      timer_preset::seconds_of(200000) != 86400) { puts("seconds_of"); ++failures; }
  char name[voice_timer::kMaxNameBytes + 1];
  timer_preset::name_of("  Eier\nkochen ", name, sizeof(name));
  if (strcmp(name, "Eier kochen") != 0) { printf("name_of: '%s'\n", name); ++failures; }
  // 47 ASCII bytes and a two-byte character: the character does not fit.
  timer_preset::name_of("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\xC3\xA4x", name, sizeof(name));
  if (strlen(name) != 47) { printf("name_of cut: %u\n", static_cast<unsigned>(strlen(name))); ++failures; }
  timer_preset::name_of(nullptr, name, sizeof(name));
  if (name[0]) ++failures;
  if (!timer_preset::same_name("eier", "Eier") || !timer_preset::same_name(" Eier ", "Eier") ||
      timer_preset::same_name("Eier2", "Eier") || timer_preset::same_name("Eier", "") ||
      timer_preset::same_name(nullptr, "Eier")) { puts("same_name"); ++failures; }
  if (timer_preset::fill_width(100, 30, 60) != 50 || timer_preset::fill_width(100, 90, 60) != 100 ||
      timer_preset::fill_width(100, 5, 0) != 0) { puts("fill_width"); ++failures; }
  return failures ? 1 : 0;
}
`;
  const out = path.join(repoRoot, 'build/tests/timer-tile');
  fs.mkdirSync(out, {recursive: true});
  const cpp = path.join(out, 'timer_icons.cpp');
  const exe = path.join(out, process.platform === 'win32' ? 'timer_icons.exe' : 'timer_icons');
  fs.writeFileSync(cpp, source);
  const build = spawnSync(compiler, ['-std=c++17', '-Wall', '-Wextra', '-Werror', '-I', repoRoot, cpp, '-o', exe],
                          {encoding: 'utf8'});
  assert.equal(build.status, 0, `timer_icons did not compile:\n${build.stdout}${build.stderr}`);
  const run = spawnSync(exe, [], {encoding: 'utf8'});
  assert.equal(run.status, 0, `timer icons:\n${run.stdout}${run.stderr}`);
} else {
  console.log('SKIP: timer icon program needs a host C++ compiler (the other checks ran)');
}

// --- Web Admin preview ---------------------------------------------------------
const escapeHtml = (value) => String(value).replace(/[&<>"']/g, (c) => `&#${c.charCodeAt(0)};`);
const preview = new Function('escapeHtml', 'isExplicitlyDisabledValue', 'TIMER_I18N', `
  const TIMER_MAX_SECONDS = 24 * 3600;
  ${['timerLengthFromParts', 'timerLengthParts', 'timerLengthText', 'timerPreviewText', 'timerPreviewIcon',
     'timerPreviewHtml', 'applyTimerPreviewLayout'].map(extractDeliveredFunction).join('\n')}
  return {timerLengthFromParts, timerLengthParts, timerLengthText, timerPreviewIcon, timerPreviewHtml,
          applyTimerPreviewLayout};`)(
  escapeHtml, (value) => ['none', '-'].includes(String(value)), {defaultName: 'Minuteur', start: 'Démarrer'});
assert.equal(preview.timerLengthFromParts('', '', ''), 0, 'all empty is a link tile');
assert.equal(preview.timerLengthFromParts('', '7', ''), 420, 'empty fields count 0');
assert.equal(preview.timerLengthFromParts('0', '07', '00'), 420);
assert.equal(preview.timerLengthFromParts(' 1', '30', '0 '), 5400);
assert.equal(preview.timerLengthFromParts('', '90', ''), 5400, 'minutes past 59 add up');
assert.equal(preview.timerLengthFromParts('99', '', ''), 86400, 'at most a day');
assert.ok(Number.isNaN(preview.timerLengthFromParts('', 'x', '')), 'letters are no length');
assert.ok(Number.isNaN(preview.timerLengthFromParts('', '123', '')), 'two digits a field');
assert.deepEqual(preview.timerLengthParts(0), ['', '', '']);
assert.deepEqual(preview.timerLengthParts(420), ['0', '07', '00']);
assert.deepEqual(preview.timerLengthParts(5405), ['1', '30', '05']);
assert.equal(preview.timerLengthText(0), '');
assert.equal(preview.timerLengthText(420), '7:00');
assert.equal(preview.timerLengthText(5405), '1:30:05');
assert.equal(preview.timerPreviewIcon('', ''), 'timer-outline');
assert.equal(preview.timerPreviewIcon('none', ''), '');
assert.equal(preview.timerPreviewIcon('egg', 'egg'), 'egg');
assert.equal(preview.timerPreviewHtml('', 0), '<div class="tile-title">Minuteur</div>', 'a link tile: the name only');
const presetHtml = preview.timerPreviewHtml('Eier', 420, 't-title');
assert.match(presetHtml, /^<div class="tile-title" id="t-title">Eier<\/div><div class="tile-value tile-switch-state">7:00<\/div>/);
assert.match(presetHtml, /<div class="tile-switch"><i class="mdi mdi-play"><\/i><span>Démarrer<\/span><\/div>$/);
assert.match(preview.timerPreviewHtml('<b>', 60), /&#60;b&#62;/, 'the title is escaped');
const classes = new Set();
const fakeTile = {classList: {toggle: (name, on) => (on ? classes.add(name) : classes.delete(name))}};
preview.applyTimerPreviewLayout(fakeTile, 420);
assert.deepEqual([...classes].sort(), ['switch-bar', 'timer-preset']);
preview.applyTimerPreviewLayout(fakeTile, 0);
assert.deepEqual([...classes], ['timer-link']);
const live = read('src/web/admin/tiles/live-preview.js');
const grid = read('src/web/admin/tiles/grid-preview.js');
for (const [name, source] of [['live', live], ['grid', grid]]) {
  assert.match(source, /if \(previewKind === 'timer_tile'\) iconName = timerPreviewIcon\(rawIcon, iconName\);/, `${name} preview icon`);
  assert.match(source, /&& previewKind !== 'timer_tile'\) \{\n\s+html \+= '<div class="tile-title"/, `${name} preview: timerPreviewHtml writes the name`);
  assert.match(source, /previewKind === 'timer_tile' \? TIMER_PREVIEW_AMBER : ''/, `${name} preview: the amber icon`);
  assert.match(source, /timerPreviewHtml\([^)]*\)/, `${name} preview body`);
}
assert.match(live, /applyTimerPreviewLayout\(tileElem, timerSeconds\)/);
assert.match(grid, /if \(typeValue === '30'\) applyTimerPreviewLayout\(el, tile\.sensor_gauge_min\);/);
const css = read('src/web/assets/admin.css');
assert.match(css, /\.tile\.timer_tile\.switch-bar\.timer-preset > \.tile-switch \{/);
assert.match(css, /\.tile\.timer_tile\.timer-link \{ display:flex;/);
assert.match(css, /\.type-fields\.show > \.timer-length-fields \{ grid-column:auto; display:flex;/);
console.log('Timer tile ok');
