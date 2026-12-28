// Power flow tile (28, types/power_flow, decided design picture 65, user
// 2026-10-24): wired into every list a tile type needs, its node sensors
// (grid and battery one signed or two, #150 and #186) and options travel
// through the Web Admin (fields, live binding, draft snapshot, copy/paste,
// import), the device redraws only from marked states, its dots move on one
// shared timer that rests without a flow and never runs behind a popup,
// while asleep or off screen, a node tap opens that sensor's normal popup,
// every label comes from the central translations in every language, and the
// real preview code draws the mockup's tile from made-up states.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n?/g, '\n');

// Stable ID, registry and its type module.
assert.match(read('src/types/tile_type.h'), /TILE_POWER_FLOW = 28,\n/);
const registry = read('src/types/types_registry.cpp');
assert.match(registry, /TILE_POWER_FLOW,\s*"Leistungsfluss",\s*"power-flow",\s*"power_flow",\s*"power_flow",\s*nullptr,\s*"loadPowerFlowFields",\s*"savePowerFlowFields",\s*"resetPowerFlowFields",\s*0x2A2A2A,\s*false,\s*render_power_flow_wrapper,\s*apply_power_flow_wrapper,\s*append_power_flow_fields_wrapper,\s*append_power_flow_styles,\s*append_power_flow_scripts/);
assert.ok(registry.includes('case TILE_POWER_FLOW: return i18n::power_flow_label(language, i18n::PowerFlowLabel::Type);'));
for (const file of ['renderer.cpp', 'renderer.h', 'web_handler.cpp', 'web_html.cpp', 'web_scripts.cpp', 'web_styles.cpp', 'admin.js',
  'flow_model.h', 'flow_geometry.h', 'flow_metrics.h']) {
  assert.ok(fs.existsSync(path.join(root, 'src/types/power_flow', file)), file);
}
assert.ok(JSON.parse(read('src/web/admin/bundle.json')).sources.includes('src/types/power_flow/admin.js'));

// Web Admin fields: one tab-prefixed entity picker per node in Home
// Assistant's order and the options; the card starts on, the header off.
// User 2026-10-26: the sensors at the top of the settings, "Invert sign"
// right under the grid and the battery, "Show title and icon" under Title
// and Icon, the card in Color; Auto names the type, not the solar sensor.
const html = read('src/types/power_flow/web_html.cpp');
assert.ok(html.includes('_power_flow_fields" class="type-fields" data-auto-title=")html";'));
assert.ok(html.includes('appendHtmlEscaped(html, i18n::power_flow_label(language, PowerFlowLabel::Type));'));
assert.ok(html.includes('data-auto-icon="lightning-bolt">'));
const placeAt = place => html.indexOf(`open_place(html, "${place}");`);
assert.ok(placeAt('head') > 0 && placeAt('head') < html.indexOf('"flow_header"') && html.indexOf('"flow_header"') < placeAt('top') &&
  placeAt('top') < html.indexOf('for (const auto& node : nodes)') && html.indexOf('for (const auto& node : nodes)') < placeAt('color') &&
  placeAt('color') < html.indexOf('"flow_card"'), 'header under the title, sensors on top, the card in Color');
// Grid and battery take two sensors as well (#150, #186): the checkbox and
// "Invert sign" right under the first picker, then the second picker, hidden
// until asked for; the first picker's two names for admin.js.
assert.match(html, /\{"flow_grid_entity", PowerFlowLabel::GridPower, "flow_grid", PowerFlowLabel::GridImport,\s*"flow_grid_export_entity", PowerFlowLabel::GridExport\}/);
assert.match(html, /\{"flow_battery_entity", PowerFlowLabel::BatteryPower, "flow_battery", PowerFlowLabel::DischargePower,\s*"flow_battery_charging_entity", PowerFlowLabel::ChargePower\}/);
const under = ['node.field, i18n::power_flow_label(language, node.label), "sensors");', 'data-flow-one=', 'data-flow-two=',
  '(two + "_two").c_str(), i18n::power_flow_label(language, PowerFlowLabel::TwoSensors), false);',
  '(two + "_invert").c_str(), i18n::power_flow_label(language, PowerFlowLabel::InvertSign), false);',
  'html += "_" + two + "_second\\" class=\\"flow-second-sensor hidden\\">";',
  'appendEntityPickerField(html, tab_id, node.second, i18n::power_flow_label(language, node.second_label), "sensors");']
  .map(marker => html.indexOf(marker));
assert.ok(under.every((at, i) => at > (i ? under[i - 1] : 0)), `the two sensors' fields in order: ${under}`);
// What admin.js hides stays hidden: no display of theirs outweighs
// ".tile-settings .hidden" (a clock-toggle-row kept "Invert sign" visible).
const css = read('src/web/assets/admin.css');
assert.ok(html.includes('<div class=\\"flow-sensor-options\\" data-flow-one='));
assert.match(css, /\n    \.tile-settings \.hidden \{ display:none; \}/);
assert.match(css, /\n\.flow-second-sensor \{ display:contents; \}/);
assert.doesNotMatch(css, /\.flow-sensor-options \.inline-checkbox \{[^}]*display/);
for (const field of ['flow_pv_entity', 'flow_grid_entity', 'flow_battery_entity', 'flow_battery_charge_entity', 'flow_home_entity']) {
  assert.ok(html.includes(`{"${field}", PowerFlowLabel::`), field);
}
assert.ok(html.includes('appendEntityPickerField(html, tab_id, node.field, i18n::power_flow_label(language, node.label), "sensors");'));
assert.match(html, /append_checkbox\(html, tab_id, "flow_header", [^;]*, false\);/);
assert.match(html, /append_checkbox\(html, tab_id, "flow_card", [^;]*, true\);/);
const handler = read('src/types/power_flow/web_handler.cpp');
for (const marker of ['if (server.hasArg("flow_entities")) tile.flow_entities = server.arg("flow_entities");',
  ': flowLineAt(before, role);', 'normalizeFlowEntities(tile);', '{"flow_no_card", kFlowNoCardBit}',
  'tile.key_code &= kFlowOptionBits;', 'if (!server.hasArg(option.name)) continue;']) {
  assert.ok(handler.includes(marker), `web_handler: ${marker}`);
}
// One order of the record's lines: the model's roles, the handler's field
// names and the Web Admin's.
const roleOf = {kRolePv: 'flow_pv_entity', kRoleGrid: 'flow_grid_entity', kRoleBattery: 'flow_battery_entity',
  kRoleBatteryCharge: 'flow_battery_charge_entity', kRoleHome: 'flow_home_entity', kRoleGridExport: 'flow_grid_export_entity',
  kRoleBatteryCharging: 'flow_battery_charging_entity'};
const roles = [...read('src/types/power_flow/flow_model.h').matchAll(/^  (kRole(?!Count)\w+) = (\d+),/gm)].sort((a, b) => a[2] - b[2]).map(m => roleOf[m[1]]);
const quoted = (text, from, to) => [...text.slice(text.indexOf(from), text.indexOf(to, text.indexOf(from))).matchAll(/["'](flow_\w+)["']/g)].map(m => m[1]);
assert.equal(roles.length, 7);
assert.deepEqual(quoted(handler, 'kNodeFields[', '};'), roles, 'handler');
assert.deepEqual(quoted(read('src/types/power_flow/admin.js'), 'const POWER_FLOW_FIELDS', ']);'), roles, 'admin.js');

// Browser editor: live binding, draft snapshot, copy/paste and import keep
// the record and the options; a new tile grows to 2x2.
assert.match(read('src/web/admin/tiles/editor.js'), /for \(const field of \[\.\.\.POWER_FLOW_FIELDS, 'flow_header', 'flow_card', 'flow_grid_invert', 'flow_battery_invert',\s*'flow_grid_two', 'flow_battery_two'\]\) \{\s*bindLive\(document\.getElementById\(prefix \+ '_' \+ field\), 'change', field, \(\) => \{\s*if \(field === 'flow_header'\) powerFlowHeaderTitle\(prefix\);\s*powerFlowSyncTwo\(prefix\);\s*updateTilePreview\(tab\); updateDraft\(tab\); scheduleAutoSave\(tab\);/);
assert.match(read('src/web/admin/tiles/snapshots.js'), /if \(Number\(tile\.type\) === 28 && snapshot && Object\.prototype\.hasOwnProperty\.call\(snapshot, 'flow_header'\)\) \{\s*tile\.key_code = powerFlowOptionBits\(snapshot\);/);
assert.match(read('src/web/admin/tiles/import-export.js'), /\} else if \(safeType === 28\) \{\s*fd\.append\('flow_entities', powerFlowRecordToSend\(tile\.flow_entities\)\);/);
assert.ok(read('src/web/admin/tiles/layout.js').includes("if (Number(type) === 28) return [Math.min(2, placeCols()), Math.min(2, placeRows())];"));
assert.ok(read('src/web/admin/tiles/live-preview.js').includes("if (previewKind === 'power_flow' && typeof applyPowerFlowPreview === 'function') {"));
assert.ok(read('src/web/admin/tiles/grid-preview.js').includes('applyPowerFlowPreview(el, tile, sensorMeta);'));

// Runtime: a node state marks the tiles showing it (and feeds an open
// Sensor popup); the loop redraws each marked tile once.
const tiles = read('src/ui/tabs/tiles/tab_tiles_unified.cpp');
assert.match(tiles, /const bool changed = cache_entity_payload\(entity_id, value\);[\s\S]{0,300}if \(grid_type == GridType::TAB0 && power_flow_entity_changed\(entity_id\)\) \{\s*const String unit = haBridgeConfig\.findSensorUnit\(entity_id\);\s*queue_sensor_popup_value\(entity_id, value, unit\.length\(\) \? unit\.c_str\(\) : nullptr\);/);
assert.match(read('src/tiles/runtime/tile_update_service.h'), /process_media_update_queue\(drain_all \? 0 : 2\);\s*\/\/[^\n]*\n\s*process_power_flow_updates\(\);/);
const renderer = read('src/types/power_flow/renderer.cpp');
for (const marker of [
  // One step per display frame (60 fps, user 2026-10-24): the display's
  // refresh moves the dots, whole pixels counted, not elapsed time (b533's
  // 40 ms timer stuttered); without a shown dot LVGL's refresh rests.
  'for (const lv_event_code_t code : {LV_EVENT_REFR_START, LV_EVENT_RENDER_START, LV_EVENT_FLUSH_START,',
  'lv_display_add_event_cb(g_motion_display, motion_display_cb, code, nullptr);',
  'st.step[line] = dot_speed(watts[line], strongest);',
  'st->phase[line] = fmodf(st->phase[line] + st->step[line], length);',
  'if (moved || waiting) lv_timer_resume(lv_display_get_refr_timer(g_motion_display));',
  // Never behind a popup, asleep or off screen, and no frames asked for
  // there; only the dot's area, and only the part of a line's picture
  // inside it.
  'if (popup_shell_active()) {\n    still = kStillPopup;\n    return 0;\n  }',
  'if (powerManager.isInSleep()) {\n    still = kStillSleep;\n    return 0;\n  }',
  'if (image_screensaver_covers_ui()) {\n    still = kStillScreensaver;\n    return 0;\n  }',
  'if (!st || !any_live(*st)) continue;\n    if (lv_obj_t* hider = st->card ? hidden_by(st->card) : nullptr) {',
  'lv_obj_invalidate_area(st.canvas, &area);',
  // What the dots cost, one log line per 10 s while they move.
  'constexpr uint32_t kMotionLogMs = 10000;',
  'Serial.printf("[PowerFlow] Dots %lu s: frames=%lu',
  // State changes only mark; unchanged texts are not set again.
  'st->dirty = true;',
  'if (shown && text == shown) return;',
  // A line that switches redraws only itself (b539: the whole card, 42-49 ms).
  'if (changed && st.line_shown[line]) invalidate_line(st, line);',
  // The lines skip areas they do not touch.
  'if (!lv_area_is_on(&box, &layer->_clip_area)) continue;',
  // A node tap opens that sensor's normal popup; the battery charge its own.
  'show_sensor_popup(init);',
  'make_value_tappable(*st, st->charge, kRoleBatteryCharge, kNodeBattery);',
  // The state goes with the card.
  'lv_obj_add_event_cb(card, card_delete_cb, LV_EVENT_DELETE, st);',
  'st->~FlowTileState();',
  // Only MDI icons; the battery shows the charge Home Assistant's icon gives.
  'charging ? charging_icon(has_charge, charge) : haBridgeConfig.findEntityIcon(battery_icon_entity),',
  // Without a card the rings take the global frame line.
  'if (frame_lines) ui_surface_style::apply_global_tile_border(w.ring);',
  // Each line is one smoothed stroke with a true circle bend (b532's short
  // lines looked wavy, b533-b567's LVGL pieces kinked where they met).
  'render_stroke(pixels, width, height, box.x1, box.y1, st.layout.line[line], static_cast<float>(st.line_width));',
]) assert.ok(renderer.includes(marker), `renderer: ${marker}`);
// The decided node size on every layout: a 56 px disc in a 6 px ring
// (b532 took the device's smaller tile radius).
const metrics = read('src/types/power_flow/flow_metrics.h');
assert.ok(metrics.includes('return tile_icon_disc::header_diameter(icon) - 2 * tile_icon_disc::corner_shrink();'),
  'the disc of a 1x1 tile as drawn (b532 took the tile radius, b533 the mockup 56 px)');
assert.ok(metrics.includes('m.ring = m.disc + tile_icon_disc::inset() + tile_icon_disc::corner_shrink();'),
  'the ring as wide as the tile disc gap to the card edge');
// Their shapes are the tiles': the card corner and its corner disc, not
// full circles on the V2.
assert.ok(renderer.includes('ui_surface_style::apply_radius(ring, tile_layout::scale_480(22), 0);'));
assert.ok(renderer.includes('ui_surface_style::apply_radius(disc, tile_icon_disc::radius_baseline() - tile_icon_disc::corner_shrink(), 0);'));
assert.doesNotMatch(renderer, /set_style_radius\([^;]*(ring|disc)[^;]*LV_RADIUS_CIRCLE/);
assert.doesNotMatch(renderer.slice(renderer.indexOf('uint32_t step_dots('), renderer.indexOf('struct DrawProbe {')),
  /Serial\.|String |new |malloc/, 'no logs or allocations per step');
assert.doesNotMatch(renderer.slice(renderer.indexOf('void motion_display_cb('), renderer.indexOf('void wake_motion(')),
  /Serial\.|String |new |malloc/, 'no logs or allocations per frame outside the rate-limited line');

// Every language has the sixteen labels, none empty; the Web Admin shows
// them through power_flow_label only. The tile shows power, not energy (user
// 2026-10-26): "Leistungsfluss".
const header = read('src/core/i18n/i18n.h');
assert.ok(header.includes('const char* power_flow_labels[16];'));
assert.match(header, /ShowCard,\s*InvertSign,\s*(\/\/[^\n]*\s*)?TwoSensors,\s*GridImport,\s*GridExport,\s*DischargePower,\s*ChargePower,\s*(\/\/[^\n]*\s*)?Consumers,\s*AddConsumer,\s*Count,/);
const i18n = read('src/core/i18n/i18n.cpp');
const languages = [...i18n.matchAll(/^static const LocaleProfile kLocale(\w+) = \{/gm)].map(m => m[1]);
assert.ok(languages.length >= 9 && ['De', 'En', 'Ru', 'It'].every(lang => languages.includes(lang)), languages.join());
for (const lang of languages) {
  const start = i18n.indexOf(`static const LocaleProfile kLocale${lang} = {`);
  assert.ok(start >= 0, lang);
  const table = i18n.slice(start, i18n.indexOf('"};\n', start) + 3);
  // Right before the entity picker labels (LocaleProfile order).
  const labels = /\n    \{("[^"]+"(?:,\s+"[^"]+"){15})\},\n    \{"[^"]+", "[^"]+", "[^"]*\{query\}/.exec(table);
  assert.ok(labels, `${lang}: the sixteen power flow labels before the entity picker labels`);
  const words = JSON.parse(`[${labels[1]}]`);
  assert.equal(new Set(words).size, 16, `${lang}: every label its own words`);
  if (lang === 'De') assert.deepEqual([words[0], words[6], ...words.slice(8)], ['Leistungsfluss', 'Titel und Icon anzeigen',
    'Vorzeichen umkehren', 'Zwei Sensoren', 'Netzbezug', 'Netzeinspeisung', 'Entladeleistung', 'Ladeleistung', 'Verbraucher',
    'Verbraucher hinzufügen']);
  if (lang === 'En') assert.deepEqual([words[0], ...words.slice(9)], ['Power flow', 'Two sensors', 'Grid import', 'Grid export',
    'Discharge power', 'Charge power', 'Consumers', 'Add consumer']);
}
assert.doesNotMatch(i18n, /"(Energiefluss|Energy flow)"/, 'no energy in the name');
assert.doesNotMatch(html, /"(Solar|Grid|Battery|Home|Header|Card)[^"]*"/, 'no display text in the HTML generator');

// The real preview code on made-up states (user 2026-10-24: 200 W from the
// grid and 500 W from the battery): the home in the battery's color, the
// two flows in their sources' colors, the idle lines grey, the values.
const admin = read('src/types/power_flow/admin.js');
const nodeOf = () => ({classList: {add() {}, toggle() {}, contains: () => false}, style: {setProperty() {}},
  querySelectorAll: () => [], isConnected: true, offsetWidth: 202, offsetHeight: 160, closest: () => null,
  insertAdjacentHTML(where, markup) { this.html = markup; }});
const vars = {'--radius-preview-scale': '0.5', '--preview-cell-w': '97', '--preview-cell-h': '76', '--preview-gap': '8',
  '--tile-card': '#1A1A1A', '--icon-glow-pct': '25'};
const context = vm.createContext({
  Math, Number, String, Object, Array, JSON, parseFloat, parseInt,
  POWER_FLOW_LAYOUT: {ring: 36, disc: 30, ringCorner: 30, discCorner: 24, insetX: 24, insetY: 20, spacing: 18, lineWidth: 4, dotRadius: 5, iconPx: 48,
    valuePx: 20, valueLine: 24, valueBase: 5, valueGap: 12, valueBelow: 15, edge: 6, titleRight: 17, titleTop: 25},
  document: {documentElement: {}, addEventListener() {}},
  getComputedStyle: () => ({getPropertyValue: name => vars[name] || ''}),
  panelLight: () => false, panelVar: (name, fallback) => fallback, panelRoleHex: (name, fallback) => fallback,
  toneFill: (card, rgb) => ({disc: rgb.map(v => Math.round(v * 0.41))}),
  toneHex: rgb => '#' + rgb.map(v => v.toString(16).padStart(2, '0')).join('').toUpperCase(),
  toneBlend: (a) => a, toneReadableIcon: rgb => rgb,
  formatLocalizedNumber: (value, decimals) => Number(value).toFixed(decimals),
  escapeHtml: text => String(text).replace(/[&<>"']/g, c => ({'&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;', "'": '&#39;'})[c]),
  normalizeMdiIconName: name => String(name || '').replace(/^mdi:/, ''),
});
vm.runInContext(admin + '\nthis.applyPowerFlowPreview = applyPowerFlowPreview;', context);
const el = nodeOf();
const meta = {values: {'sensor.pv': '0', 'sensor.grid': '200', 'sensor.bat': '0.5', 'sensor.soc': '78'},
  units: {'sensor.pv': 'W', 'sensor.grid': 'W', 'sensor.bat': 'kW', 'sensor.soc': '%'}, icons: {'sensor.soc': 'mdi:battery-70'}};
context.applyPowerFlowPreview(el, {flow_entities: 'sensor.pv\nsensor.grid\nsensor.bat\nsensor.soc', key_code: 0, span_w: 2, span_h: 2,
  title: '<b>Energie</b>'}, meta);
const drawn = el.html;
assert.ok(drawn.includes('width="404.00" height="320.00"'), 'the V2 2x2 tile in display pixels');
assert.ok(drawn.includes('transform:scale(0.5)'), 'scaled like every preview');
assert.ok(drawn.includes('<path d="M90 160 L314 160" fill="none" stroke="#488FC2"'), 'grid -> home in the grid color');
assert.ok(/<path d="M220 80 [^"]*" fill="none" stroke="#3C3C3C"/.test(drawn), 'solar -> home idle grey');
// Like Home Assistant's card (user 2026-10-26): the discharging battery
// cyan, its flow and the home it mostly feeds too.
assert.ok(drawn.includes('<path d="M220 240 A62 62 0 0 1 282 178 L320 178" fill="none" stroke="#4DB6AC"'),
  'battery -> home in the battery color, its bend a circle arc');
assert.ok(drawn.includes('mdi-battery-70'), 'the battery shows Home Assistant\'s level icon');
assert.ok(drawn.includes('color:#4DB6AC"></i>') && /mdi-home-lightning-bolt" style="[^"]*color:#4DB6AC/.test(drawn), 'home takes the main source color');
assert.ok(/mdi-transmission-tower-export" style="[^"]*color:#488FC2/.test(drawn), 'the supplying grid blue');
// A battery at rest is cyan too, magenta only while it charges (user
// 2026-10-26).
const resting = nodeOf();
context.applyPowerFlowPreview(resting, {flow_entities: 'sensor.pv\nsensor.grid\nsensor.bat\nsensor.soc', key_code: 0, span_w: 2, span_h: 2},
  {values: {'sensor.pv': '0', 'sensor.grid': '200', 'sensor.bat': '0', 'sensor.soc': '78'}, units: {}, icons: {'sensor.soc': 'mdi:battery-70'}});
assert.ok(/mdi-battery-70" style="[^"]*color:#4DB6AC/.test(resting.html), 'resting battery cyan');
// Every value with its unit a step smaller after it (user 2026-10-26).
for (const [value, unit] of [['0', 'W'], ['200', 'W'], ['700', 'W'], ['500', 'W'], ['78', '%']]) {
  assert.ok(drawn.includes('>' + value + '<span class="tile-unit">' + unit + '</span></div>'), value + ' ' + unit);
}
assert.ok(!drawn.includes('Energie'), 'no header by default');
const headed = nodeOf();
context.applyPowerFlowPreview(headed, {flow_entities: 'sensor.pv', key_code: 1, span_w: 2, span_h: 2, title: '<b>Energie</b>',
  icon_name: ''}, meta);
assert.ok(headed.html.includes('&lt;b&gt;Energie&lt;/b&gt;'), 'the header title is escaped');
assert.ok(headed.html.includes('mdi-lightning-bolt'), 'the header icon');
assert.ok(!headed.html.includes('mdi-transmission-tower'), 'a node without its entity is left out');
// A new tile without any sensor shows no node, not a lone home (user
// 2026-10-26); the home joins with the first sensor.
const empty = nodeOf();
context.applyPowerFlowPreview(empty, {flow_entities: '', key_code: 0, span_w: 2, span_h: 2}, meta);
assert.ok(!empty.html.includes('<rect') && !empty.html.includes('mdi-') && !empty.html.includes('--'), 'empty tile: no node');
assert.ok(/mdi-home-lightning-bolt/.test(headed.html), 'the home with the first sensor');
assert.match(renderer, /const bool has_home = has_pv \|\| has_grid \|\| has_battery \|\| uses \|\| st->entities\[kRoleHome\]\.length\(\) > 0;\s*const bool node_shown\[kNodeCount\] = \{has_pv, has_grid, has_home, has_battery\};/,
             'the panel: no node without a sensor either');
// Every value shows its amount, the battery's too (user 2026-10-26: its
// icon shows charging; b541-b545 kept Home Assistant's minus), also with its
// direction inverted.
// While it charges its node shows Home Assistant's charging icon for its
// level; the grid's icon shows import and export; solar is solar-power.
// The grid's arrow follows the energy (user 2026-10-24): out of the mast
// while importing, into it while feeding in.
assert.ok(drawn.includes('mdi-solar-power"') && drawn.includes('mdi-transmission-tower-export"'),
          'solar-power, the grid importing: the arrow leaves the mast');
for (const key_code of [0, 8]) {
  const signed = nodeOf();
  context.applyPowerFlowPreview(signed, {flow_entities: 'sensor.pv\nsensor.grid\nsensor.bat\nsensor.soc', key_code,
    span_w: 2, span_h: 2}, {values: {'sensor.pv': '0', 'sensor.grid': '-200', 'sensor.bat': '-0.3', 'sensor.soc': '76'},
    units: {'sensor.bat': 'kW'}, icons: {'sensor.soc': 'mdi:battery-70'}});
  const shows = amount => signed.html.includes('>' + amount + '<span class="tile-unit">W</span></div>');
  assert.ok(shows('300') && !shows('-300'), 'the battery shows its amount');
  assert.ok(shows('200') && !shows('-200'), 'the grid shows its amount');
  assert.ok(/mdi-transmission-tower-import" style="[^"]*transform:scaleX\(-1\)"/.test(signed.html),
            'the grid feeding in: import mirrored, the arrow from the lines into the mast');
  // Inverted, the same value is a discharge: Home Assistant's own icon.
  assert.ok(signed.html.includes(key_code ? 'mdi-battery-70"' : 'mdi-battery-charging-80"'), 'charging icon ' + key_code);
  // The grid taking the feed-in purple; the battery magenta while it
  // charges, cyan while it discharges.
  assert.ok(/mdi-transmission-tower-import" style="[^"]*color:#8353D1/.test(signed.html), 'feeding grid purple');
  assert.ok(new RegExp('mdi-battery-[a-z0-9-]+" style="[^"]*color:' + (key_code ? '#4DB6AC' : '#F06292')).test(signed.html),
            'battery color ' + key_code);
}
assert.match(renderer, /String charging_icon\(bool has_level, float level\) \{\s*if \(!has_level\) return "battery-charging";\s*if \(level < 10\.0f\) return "battery-charging-outline";\s*const long tens = LV_MIN\(10L, lroundf\(level \/ 10\.0f\)\) \* 10L;/,
             'the panel picks the charging icon like the preview');
assert.match(renderer, /const bool charging = in\.has_battery && takes\(in\.battery\);/);
assert.ok(renderer.includes('show_grid_icon(st, in);'));
assert.match(renderer, /const bool mirrored = feeding && grid_feed_picture\(st\);[\s\S]*?supplying \? "transmission-tower-export" : feeding \? "transmission-tower-import" : "transmission-tower"/,
             'the panel: export while importing, import mirrored while feeding in');
assert.match(renderer, /const String glyph = getMdiChar\("transmission-tower-import"\);[\s\S]*?row\[a\] = row\[b\];/,
             'the feed-in picture is the import icon with its rows turned around');
assert.match(renderer, /if \(st->grid_feed\) lv_image_set_src\(st->grid_feed, nullptr\);\s*lv_image_cache_drop\(st->grid_feed_buf\);\s*lv_draw_buf_destroy\(st->grid_feed_buf\);/);
// The charging icons are built at runtime: they are built in, like the grid's.
const coreIcons = read('tools/icons/core-icons.txt').split('\n');
for (const name of ['battery-charging-outline', 'battery-charging-10', 'battery-charging-100', 'transmission-tower-export',
  'transmission-tower-import', 'solar-power']) assert.ok(coreIcons.includes(name), 'core icon ' + name);
assert.ok(renderer.includes('show_two_way(st, kNodeGrid, kRoleGrid, kRoleGridExport, in.has_grid, in.grid);') &&
  renderer.includes('show_two_way(st, kNodeBattery, kRoleBattery, kRoleBatteryCharging, in.has_battery, in.battery);') &&
  renderer.includes('show_power(w.value, w.unit, known, both ? power.out : LV_MAX(power.out, power.in));') &&
  !renderer.includes('signed_power_text'), 'the panel shows the amount of the grid and the battery');
assert.match(renderer, /const float magnitude = fabsf\(watts\);/, 'show_power drops the sign');
// The values' units the shared way (value_unit.h), the charge's too.
for (const call of ['show_power(st.node[kNodePv].value, st.node[kNodePv].unit, in.has_pv, in.pv);',
  'value_unit::show(label, unit, i18n::format_number(language, magnitude / 1000.0f, 1), "kW");',
  'value_unit::show(st.charge, st.charge_unit,']) assert.ok(renderer.includes(call), call);
// User 2026-10-26 (b545): the nodes 6 px further out, the values 4 px
// closer to them; the preview takes the same sizes (web_scripts.cpp).
assert.ok(metrics.includes('m.inset_x = tile_layout::scale(18);') && metrics.includes('m.inset_y = tile_layout::scale(14);'));
assert.ok(metrics.includes('inline int value_gap() { return tile_layout::scale(8); }'));
// Every value opens its sensor like its node, the charge its own.
assert.match(renderer, /st->node\[node\]\.value = create_value\(\*st, font\);\s*make_value_tappable\(\*st, st->node\[node\]\.value, kNodeRole\[node\], node\);/);
assert.ok(renderer.includes('make_value_tappable(*st, st->charge, kRoleBatteryCharge, kNodeBattery);'));
// With the header on the flow moves down under it (user 2026-10-26), on the
// panel and in the preview alike (test-power-flow-model.mjs: the numbers).
assert.ok(renderer.includes('build_layout(st->layout, width, height, metrics, powerFlowOption(tile, kFlowHeaderBit) ? header_top(metrics) : 0.0f, uses);'));
assert.ok(admin.includes('const l = powerFlowLayout(width, height, L, (bits & 1) ? powerFlowHeaderTop(L) : 0, wantedUses.length);'));
assert.match(read('src/types/power_flow/flow_geometry.h'), /inline float header_top\(const Metrics& m\) \{ return 2\.0f \* m\.ring - m\.inset_y; \}/);
// A node's popup shows whole numbers (user 2026-10-26: Home Assistant sends
// "9291.81" W, its card shows 9.292 W); kW and MW keep their digits.
assert.match(renderer, /String unit = init\.unit;\s*unit\.trim\(\);\s*unit\.toLowerCase\(\);\s*if \(unit != "kw" && unit != "mw" && unit != "gw"\) init\.decimals = 0;/);
// The panel colors grid and battery by direction like the preview, the
// mirrored feed-in picture included.
assert.match(renderer, /case kNodeBattery: return in\.has_battery && takes\(in\.battery\) \? kBatteryColor : kBatteryOutColor;\s*default: return in\.has_grid && takes\(in\.grid\) \? kGridReturnColor : kGridColor;/);
assert.ok(renderer.includes('color_node(st, st.node[kNodeGrid], node_color(kNodeGrid, in));') &&
  renderer.includes('color_node(st, st.node[kNodeBattery], node_color(kNodeBattery, in));'));
assert.ok(renderer.includes('lv_obj_set_style_image_recolor(st.grid_feed, lv_color_hex(tone_color::readable_icon(rgb)), 0);') &&
  renderer.includes('lv_obj_set_style_image_recolor_opa(st.grid_feed, LV_OPA_COVER, 0);'), 'the feed-in picture recolored');
assert.match(renderer, /void make_value_tappable\(FlowTileState& st, lv_obj_t\* label, uint8_t role, uint8_t node\) \{\s*if \(!label \|\| !has_sensor\(st, role\)\) return;\s*lv_obj_add_flag\(label, LV_OBJ_FLAG_CLICKABLE\);/,
             'a value without its own sensor stays plain text');

// Two sensors per node (#150, #186). A line keeps its source's color also
// while the grid's own turns purple; both sensors are known or none.
assert.match(renderer, /const uint32_t color = !live \? st\.idle_color\s*: line >= kLineCount\s*\? tone_color::readable_icon\(kUseColor\[line - kLineCount\]\)\s*: source_color\(line_source\(static_cast<Line>\(line\), flows\)\);/);
assert.match(renderer, /if \(st\.entities\[role\]\.length\(\) && !cached_watts\(st\.entities\[role\], first\)\) return false;\s*if \(!cached_watts\(st\.entities\[second_role\], second\)\) return false;\s*out = from_two\(first, second\);/);
// A tap opens the sensor whose value shows, its history fetched on the
// press; the node itself opens the stronger direction's.
assert.match(renderer, /if \(role != kRoleGrid && role != kRoleBattery\) return role;\s*const NodeWidgets& w = st\.node\[node\];\s*return w\.both && target == w\.value \? role : w\.role;/);
assert.equal(renderer.split('tapped_role(*st, ').length - 1, 2, 'the tap and the press before it take the same sensor');
// Both directions: the taken power at the value's place, the given one in the
// next line, beside the battery both level with its middle; as in the preview.
assert.ok(renderer.includes('int lines_lift(uint8_t node, int line) { return node == kNodeBattery ? line / 2 : 0; }') &&
  renderer.includes('const int down = line - lines_lift(node, line);') &&
  renderer.includes("lv_obj_get_style_y(n.value, LV_PART_MAIN) - lines_lift(node, lv_font_get_line_height(font)) - reach);"));
const flowTile = (record, values, key_code = 0) => {
  const tile = nodeOf();
  const ids = record.map(name => name ? 'sensor.' + name : '');
  context.applyPowerFlowPreview(tile, {flow_entities: ids.join('\n'), key_code, span_w: 2, span_h: 2}, {units: {}, icons: {},
    values: Object.fromEntries(Object.entries(values).map(([name, value]) => ['sensor.' + name, value]))});
  const rows = [...tile.html.matchAll(/<div style="([^"]*)">([^<]+)(?:<span class="tile-unit">([^<]+)<\/span>)?<\/div>/g)]
    .map(m => ({text: m[2] + (m[3] ? ' ' + m[3] : ''), color: /color:([^;]+)/.exec(m[1])[1], top: Number(/top:(-?[\d.]+)px/.exec(m[1])[1])}));
  const icon = name => (new RegExp('mdi-' + name + '" style="[^"]*color:([^;"]+)').exec(tile.html) || [])[1];
  const moving = [...tile.html.matchAll(/<path d="M([\d.]+) ([\d.]+)[^"]*" fill="none" stroke="(#(?!3C3C3C)[0-9A-F]{6})"/g)].map(m => m[3]);
  return {html: tile.html, rows, icon, moving, texts: rows.map(row => row.text)};
};
// Three phases: import and feed-in at the same time, each value in its
// direction's color, both lines running. The feed-in stands over the import
// and the charging over the discharging, the order of Home Assistant's own
// energy distribution card.
const phases = flowTile(['pv', 'imp', '', '', '', 'exp'], {pv: '3000', imp: '1500', exp: '2000'});
const plainText = phases.rows.find(row => row.text === '3.0 kW').color;
const imported = phases.rows.find(row => row.text === '1.5 kW'), exported = phases.rows.find(row => row.text === '2.0 kW');
assert.deepEqual([imported.color, exported.color, imported.top - exported.top], ['#488FC2', '#8353D1', 24]);
assert.notEqual(plainText, imported.color);
assert.equal(phases.icon('transmission-tower-import'), '#8353D1', 'the stronger direction: feeding in');
assert.deepEqual(phases.moving.sort(), ['#488FC2', '#FF9800', '#FF9800'], 'grid -> home blue, solar -> home and grid orange');
assert.ok(phases.texts.includes('2.5 kW'), 'the home: 1000 W solar and 1500 W grid');
// One direction at a time: one value like with a signed sensor.
const importing = flowTile(['pv', 'imp', '', '', '', 'exp'], {pv: '0', imp: '860', exp: '0'});
assert.deepEqual(importing.rows, flowTile(['pv', 'imp'], {pv: '0', imp: '860'}).rows);
const feeding = flowTile(['pv', 'imp', '', '', '', 'exp'], {pv: '5000', imp: '0', exp: '3200'});
assert.deepEqual(feeding.rows, flowTile(['pv', 'imp'], {pv: '5000', imp: '-3200'}).rows);
// The battery the same way; an inverted sign means nothing with two sensors.
for (const key_code of [0, 12]) {
  const charging = flowTile(['pv', '', 'dis', 'soc', '', '', 'chg'], {pv: '2000', dis: '0', chg: '1200', soc: '55'}, key_code);
  assert.ok(charging.texts.includes('1.2 kW') && charging.icon('battery-charging-60') === '#F06292', 'charging ' + key_code);
}
const batteryBoth = flowTile(['', '', 'dis', 'soc', 'home', '', 'chg'], {dis: '640', chg: '90', soc: '55', home: '700'});
const discharge = batteryBoth.rows.find(row => row.text === '640 W'), charge = batteryBoth.rows.find(row => row.text === '90 W');
assert.deepEqual([discharge.color, charge.color, discharge.top - charge.top], ['#4DB6AC', '#F06292', 24]);
// Without a number from one of the two nothing is made up (Home
// Assistant's own rule for a pair).
for (const missing of ['unavailable', 'unknown', '']) {
  const half = flowTile(['pv', 'imp', '', '', '', 'exp'], {pv: '3000', imp: missing, exp: '2000'});
  assert.ok(half.texts.includes('--') && !half.texts.includes('2.0 kW') && !half.moving.includes('#488FC2'), 'one sensor ' + missing);
}
// A node with its second sensor only.
assert.ok(flowTile(['pv', '', '', '', '', 'exp'], {pv: '3000', exp: '2000'}).icon('transmission-tower-import'), 'the export alone');

// The editor's fields on a small page: the record decides the checkboxes,
// they show the second pickers, name the first and hide the sign; without
// the checkbox no second sensor is stored. The consumers have a row each,
// its sensor and an icon of its own; an emptied row is gone, the button for
// the next one hides with five and while a row still waits for its sensor.
const page = {};
const field = id => page[id] ||= {id, value: '', checked: false, textContent: '', dataset: {}, hidden: false,
  classList: {toggle(name, on) { field(id).hidden = on; }}, closest(selector) { return field(selector === 'label' ? id + ' label' : id.replace(/_two$/, '') + ' row'); },
  // The rows of the consumers' list from its markup.
  querySelectorAll() {
    return [...String(field(id).innerHTML || '').matchAll(/data-flow-use-entity value="([^"]*)"[\s\S]*?data-flow-use-icon value="([^"]*)"/g)]
      .map(([, entity, icon]) => ({querySelector: selector => ({value: selector.includes('icon') ? icon : entity, dataset: {}})}));
  }};
const formContext = vm.createContext({Object, String, Number, Array, Math, escapeHtml: context.escapeHtml,
  normalizeMdiIconName: context.normalizeMdiIconName, document: {addEventListener() {}, getElementById: field,
  querySelector: selector => field(selector)}});
vm.runInContext(admin + '\nthis.api = {loadPowerFlowFields, savePowerFlowFields, resetPowerFlowFields, powerFlowSyncTwo, renderPowerFlowUses, powerFlowUses};', formContext);
const form = formContext.api;
Object.assign(field('t_flow_grid row').dataset, {flowOne: 'Grid power', flowTwo: 'Grid import'});
Object.assign(field('t_flow_battery row').dataset, {flowOne: 'Battery power', flowTwo: 'Discharge power'});
const stored = () => { const out = {}; form.savePowerFlowFields('t', {append(name, value) { out[name] = value; }}); return out.flow_entities.split('\n'); };
const state = node => [field(`t_${node}_two`).checked, !field(`t_${node}_second`).hidden, !field(`t_${node}_invert label`).hidden,
  field(`label[for="t_${node}_entity_picker"]`).textContent];
form.loadPowerFlowFields('t', {flow_entities: 'sensor.pv\nsensor.imp\nsensor.bat\n\n\nsensor.exp\n\nsensor.pump', key_code: 0});
assert.deepEqual(state('flow_grid'), [true, true, false, 'Grid import']);
assert.deepEqual(state('flow_battery'), [false, false, true, 'Battery power']);
assert.deepEqual(stored(), ['sensor.pv', 'sensor.imp', 'sensor.bat', '', '', 'sensor.exp', '', 'sensor.pump']);
field('t_flow_battery_two').checked = true; field('t_flow_battery_charging_entity').value = 'sensor.chg'; form.powerFlowSyncTwo('t');
assert.deepEqual(state('flow_battery'), [true, true, false, 'Discharge power']);
assert.equal(stored()[6], 'sensor.chg');
field('t_flow_grid_two').checked = false; form.powerFlowSyncTwo('t');
assert.deepEqual(state('flow_grid'), [false, false, true, 'Grid power']);
assert.deepEqual(stored(), ['sensor.pv', 'sensor.imp', 'sensor.bat', '', '', '', 'sensor.chg', 'sensor.pump'], 'one sensor again');
const uses = () => [JSON.parse(JSON.stringify(form.powerFlowUses('t'))), !field('t_flow_uses_label').hidden, !field('t_flow_use_add').hidden];
assert.deepEqual(uses(), [[{entity: 'sensor.pump', icon: ''}], true, true], 'the consumer has its row');
form.renderPowerFlowUses('t', [...form.powerFlowUses('t'), {entity: '', icon: ''}]);
assert.deepEqual([uses()[2], stored()[7], stored()[8]], [false, 'sensor.pump', undefined], 'a new row waits for its sensor, nothing is stored');
form.loadPowerFlowFields('t', {flow_entities: 'sensor.pv\n\n\n\n\n\n\nsensor.a\tev-station\n\nsensor.b'});
assert.deepEqual(uses()[0], [{entity: 'sensor.a', icon: 'ev-station'}, {entity: 'sensor.b', icon: ''}]);
assert.deepEqual(stored(), ['sensor.pv', '', '', '', '', '', '', 'sensor.a\tev-station', 'sensor.b'], 'stored without the gap');
form.renderPowerFlowUses('t', ['a', 'b', 'c', 'd', 'e'].map(id => ({entity: 'sensor.' + id, icon: ''})));
assert.deepEqual([uses()[0].length, uses()[2]], [5, false], 'five, no more');
form.resetPowerFlowFields('t');
assert.deepEqual([state('flow_grid')[0], state('flow_battery')[0], stored(), ...uses()], [false, false, [''], [], false, true], 'an empty tile');
form.loadPowerFlowFields('t', {flow_entities: 'sensor.pv\nsensor.grid'});
assert.deepEqual([state('flow_grid')[0], state('flow_battery')[0]], [false, false], 'a tile of v0.9.11 stays as it is');
console.log('Power flow tile: registry, Web Admin fields and editor, one or two sensors per node, runtime marks and timer, popups, translations and the real preview');
