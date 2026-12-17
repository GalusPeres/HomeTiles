// The Web Admin's I/O page with switches, push buttons, rotary encoders,
// sensors (DS18B20, DHT22, DHT11) and LED strips: the real editor (src/web/admin/hardware/editor.js) with
// the real texts and styles in a browser. A pin is offered once, an encoder
// takes two or three pins, the saved values are what src/io/hardware_io.cpp
// reads (tools/tests/io/test-hardware-io-inputs.mjs), and no word is cut off
// in any language at any width.
import assert from 'node:assert/strict';

import {adminSource, inlineScriptSafe, readRepoFile} from '../../lib/admin-source.mjs';
import {adminTexts} from '../../lib/admin-texts.mjs';
import {runDomHarness} from '../../lib/headless-dom.mjs';

const editor = readRepoFile('src', 'web', 'admin', 'hardware', 'editor.js').replace(/\r\n/g, '\n');
assert.ok(adminSource.replace(/\r\n/g, '\n').includes(editor.trim()), 'the generated script has this editor');
const html = readRepoFile('src', 'web', 'server', 'render', 'web_admin_html.cpp').replace(/\r\n/g, '\n');
const scripts = readRepoFile('src', 'web', 'server', 'render', 'web_admin_scripts.cpp');

// The add buttons come from the server, in the same order as the editor's types.
const buttons = [...html.slice(html.indexOf('io_types[] = {')).split('};')[0].matchAll(/\{"(\w+)", tr\.(\w+)\}/g)].map(m => [m[1], m[2]]);
const types = [...editor.matchAll(/^ {4}(\w+): \{label: '(\w+)', id: '\w+', domain: '\w+\.', pins: \[/gm)].map(m => [m[1], m[2]]);
assert.deepEqual(buttons.map(([type]) => type), ['relay', 'button', 'encoder', 'temperature', 'led']);
// A DHT is chosen on a sensor's card, it has no button of its own.
assert.deepEqual(types.map(([type]) => type).filter(type => type !== 'dht'), buttons.map(([type]) => type));
for (const [type, member] of buttons) {
  const label = types.find(([name]) => name === type)[1];
  assert.ok(scripts.includes(`appendJsEntry("${label}", tr.${member});`), `${type}: one name on the button and the card`);
}
assert.ok(html.includes('data-hardware-io-add='));

// Every text the page uses exists in every language.
const texts = adminTexts('io');
if (texts) {
  const used = new Set([...editor.matchAll(/'(io[A-Z]\w*)'/g)].map(m => m[1]));
  for (const [language, list] of Object.entries(texts)) {
    for (const key of used) assert.ok(list[key]?.trim(), `${language}: ${key}`);
  }
  assert.equal(texts.de.ioButton, 'Taster');
  assert.equal(texts.de.ioNone, 'Ohne', 'an encoder without a push button');
  assert.equal(texts.de.ioPrecision, 'Nachkommastellen');
  assert.ok(!Object.keys(texts.de).some(key => key.startsWith('ioDecimal')), 'digits instead of four long words');
  assert.notEqual(texts.en.ioButton, texts.en.ioSwitch);
}

const harness = `<!doctype html><html lang="de"><head><meta charset="utf-8"><style>${readRepoFile('src', 'web', 'assets', 'admin.css')}</style></head><body>
<div id="frame" style="width:860px"><div class="hardware-io-content"><div class="settings-actions hardware-io-toolbar" id="toolbar"></div>
<div id="hardwareIoList" class="hardware-io-list"></div></div></div>
<div id="hardwareIoSaveState"></div><button id="hardwareIoSave"></button><button id="hardwareIoRestart"></button>
<script>
const TEXTS = ${JSON.stringify(texts ?? {})};
let language = 'de';
const t = key => TEXTS[language]?.[key] ?? key;
const tf = (key, values) => t(key).replace(/\\{(\\w+)\\}/g, (_, name) => values[name]);
const fetchEntityOptions = async () => {}, refreshEntityPickers = () => {}, fetchSensorMetaCache = () => {};
const posted = [];
let data;
window.confirm = () => true;
window.fetch = async (url, options) => {
  if (options?.method === 'POST') { posted.push(JSON.parse(options.body)); return {ok: true, json: async () => ({success: true})}; }
  return {ok: true, json: async () => structuredClone(data)};
};
${buttons.map(([type]) => `{ const b = document.createElement('button'); b.dataset.hardwareIoAdd = '${type}'; b.className = 'btn btn-secondary hardware-io-add-button'; document.getElementById('toolbar').append(b); }`).join('\n')}
${inlineScriptSafe(editor)}
const check = (value, what) => { if (!value) throw new Error(what); };
const same = (value, want, what) => check(JSON.stringify(value) === JSON.stringify(want), what + ': ' + JSON.stringify(value) + ' is not ' + JSON.stringify(want));
const cards = () => [...document.querySelectorAll('.hardware-io-card')];
const add = type => document.querySelector('[data-hardware-io-add="' + type + '"]');
const control = (card, label) => [...card.querySelectorAll('.hardware-io-field')].find(f => f.querySelector('label').textContent === label)?.querySelector('input, select, .hardware-io-toggle');
const choose = (card, label, text) => [...control(card, label).querySelectorAll('button')].find(b => b.textContent === text).click();
const pick = (card, label, value) => { const s = control(card, label); s.value = String(value); s.dispatchEvent(new Event('change')); };
const offered = (card, label) => [...control(card, label).options].map(o => Number(o.value));
const pins = (count, relays = []) => [...Array(count).keys()].map(i => ({gpio: i + 1, label: 'Header GPIO ' + (i + 1), relay: true, temperature: true, input: true, onboard: false}))
  .concat(relays.map(gpio => ({gpio, label: 'Relay', relay: true, temperature: false, input: false, onboard: true, fixed_output_logic: 'high'})));
const load = async (pin_options, channels = []) => {
  data = {success: true, max_channels: 8, max_encoders: 4, board_variant: 'standard', entity_prefix: 'test_panel', pin_options, channels};
  hardwareIoLoaded = false;
  await initHardwareIo();
};
const saved = async () => { posted.length = 0; check(await saveHardwareIoNow(), 'saved'); return posted[0].channels; };
(async () => {
  // 1. Adding: free header pins in their order, none twice, no relay pin.
  await load(pins(7, [40]));
  check(document.querySelector('.hardware-io-empty').textContent === t('ioEmpty'), 'an empty page');
  add('button').click(); add('encoder').click(); add('temperature').click(); add('relay').click();
  let [button, encoder, temperature, relay] = cards();
  same(cards().map(c => c.querySelector('.hardware-io-card-id').textContent),
    ['event.test_panel_taster_1', 'event.test_panel_drehgeber_1', 'sensor.test_panel_sensor_1', 'switch.test_panel_schalter_1'], 'entity IDs');
  same(await saved(), [
    {id: 'button_1', name: 'Taster 1', type: 'button', gpio: 1, inverted: true, boot_state: 'off', precision: 1},
    {id: 'encoder_1', name: 'Drehgeber 1', type: 'encoder', gpio: 2, inverted: false, boot_state: 'off', precision: 1, gpio_b: 3, gpio_key: 4, reversed: false, counts_per_click: 4},
    {id: 'temperature_1', name: 'Sensor 1', type: 'temperature', gpio: 5, inverted: false, boot_state: 'off', precision: 1},
    {id: 'switch_1', name: 'Schalter 1', type: 'relay', gpio: 6, inverted: false, boot_state: 'off', precision: 1}], 'new channels');
  same(offered(button, 'GPIO'), [1, 7], 'the button\\'s pins');
  same(offered(encoder, 'GPIO A'), [2, 7], 'pin A');
  same(offered(encoder, 'GPIO B'), [3, 7], 'pin B');
  same(offered(encoder, 'GPIO Taster'), [-1, 4, 7], 'the push button can stay unconnected');
  same(offered(relay, 'GPIO'), [6, 7, 40], 'only a switch is offered the relay');

  // 2. Every setting arrives in the saved values.
  choose(button, 'Schaltet gegen', '3,3 V');
  choose(encoder, 'Richtung', 'Umgekehrt');
  choose(encoder, 'Schritte je Raste', '2');
  pick(encoder, 'GPIO Taster', -1);
  [button, encoder] = cards();
  same(offered(button, 'GPIO'), [1, 4, 7], 'a pin given back is offered again');
  pick(encoder, 'GPIO B', 7);
  [button, encoder, temperature, relay] = cards();
  control(encoder, 'Name').value = 'Licht Küche';
  control(encoder, 'Name').dispatchEvent(new Event('input'));
  check(encoder.querySelector('.hardware-io-card-id').textContent === 'event.test_panel_licht_k_che', 'the ID follows the name');
  choose(relay, 'Nach Neustart', 'An');
  let list = await saved();
  same([list[0].inverted, list[1].gpio, list[1].gpio_b, list[1].gpio_key, list[1].reversed, list[1].counts_per_click, list[1].name, list[3].boot_state],
    [false, 2, 7, -1, true, 2, 'Licht Küche', 'on'], 'the changed values');
  check(!('gpio_b' in list[0]) && !('gpio_b' in list[2]), 'only an encoder has more pins');

  // 3. The same values come back from the panel.
  await load(pins(7, [40]), list);
  same(await (markHardwareIoDirty(), saved()), list, 'load and save change nothing');
  check(control(cards()[1], 'Richtung').querySelector('.active').textContent === 'Umgekehrt', 'reversed is shown');
  check(control(cards()[0], 'Schaltet gegen').querySelector('.active').textContent === '3,3 V', 'the side is shown');

  // 4. Sensors: a DHT is chosen on the card and takes two of the eight channels.
  await load(pins(8));
  add('temperature').click();
  pick(cards()[0], 'Sensor', '22');
  let sensor = cards()[0];
  same([hardwareIoModel.channels[0].type, hardwareIoModel.channels[0].id, sensor.querySelector('.hardware-io-card-id').textContent],
    ['dht', 'dht_1', 'sensor.test_panel_sensor_1_temperature \u00b7 \u2026_humidity'], 'a DHT22');
  choose(sensor, 'Nachkommastellen', '2');
  for (let i = 0; i < 6; ++i) add('relay').click();
  check(add('relay').disabled && add('led').disabled && cards().length === 7, 'the DHT counts twice');
  same((await saved())[0], {id: 'dht_1', name: 'Sensor 1', type: 'dht', gpio: 1, inverted: false, boot_state: 'off', precision: 2, model: 22}, 'saved DHT');
  hardwareIoModel.channels.pop(); renderHardwareIo();
  pick(cards()[0], 'Sensor', 'ds18b20');
  same([hardwareIoModel.channels[0].type, hardwareIoModel.channels[0].id], ['temperature', 'temperature_1'], 'back to a DS18B20');
  check(!control(cards()[0], 'Sensor').querySelector('option[value="22"]').disabled, 'a DHT fits into the eighth channel');
  add('relay').click(); add('relay').click();
  check(control(cards()[0], 'Sensor').querySelector('option[value="22"]').disabled, 'no DHT without a second free channel');

  // 5. LED strips: two at most, with their chip, LEDs and supply.
  await load(pins(4));
  add('led').click();
  let led = cards()[0];
  same(hardwareIoModel.channels[0], {id: 'led_1', name: 'LED-Streifen 1', type: 'led', gpio: 1, inverted: false, boot_state: 'off',
    precision: 1, model: 'ws2812b', count: 30, supply_ma: 500}, 'a new strip');
  pick(led, 'Typ', 'sk6812');
  control(led, 'LEDs').value = '144'; control(led, 'LEDs').dispatchEvent(new Event('input'));
  control(led, 'LEDs').value = '0'; control(led, 'LEDs').dispatchEvent(new Event('input'));
  pick(led, 'Netzteil', 5000);
  choose(led, 'Nach Neustart', 'An');
  same((await saved())[0], {id: 'led_1', name: 'LED-Streifen 1', type: 'led', gpio: 1, inverted: false, boot_state: 'on', precision: 1,
    model: 'sk6812', count: 144, supply_ma: 5000}, 'saved strip');
  add('led').click();
  check(add('led').disabled && !add('button').disabled, 'two strips');

  // 6. Limits: two pins are enough for an encoder, one is not; four encoders.
  await load(pins(2)); add('encoder').click();
  same([hardwareIoModel.channels[0].gpio, hardwareIoModel.channels[0].gpio_b, hardwareIoModel.channels[0].gpio_key], [1, 2, -1], 'two pins');
  check(add('button').disabled && add('encoder').disabled && add('temperature').disabled && add('relay').disabled, 'no pin left');
  await load(pins(1)); check(add('encoder').disabled && !add('button').disabled, 'one pin');
  await load(pins(20)); for (let i = 0; i < 4; ++i) add('encoder').click();
  check(add('encoder').disabled && !add('button').disabled, 'four encoders');
  for (let i = 0; i < 4; ++i) add('button').click();
  check(add('button').disabled && cards().length === 8, 'eight channels');
  await load(pins(0, [40])); check(add('button').disabled && add('encoder').disabled && !add('relay').disabled, 'a board with nothing but its relay');

  // 7. No word is cut off and nothing is wider than the page, in every language.
  const frame = document.getElementById('frame');
  for (language of Object.keys(TEXTS)) {
    add('relay').textContent = '+ ' + t('ioSwitch'); add('button').textContent = '+ ' + t('ioButton');
    add('encoder').textContent = '+ ' + t('ioEncoder'); add('temperature').textContent = '+ ' + t('ioSensor');
    add('led').textContent = '+ ' + t('ioLedStrip');
    await load(pins(8)); for (const type of ['button', 'encoder', 'temperature', 'led', 'relay']) add(type).click();
    pick(cards()[2], t('ioSensor'), '22');
    for (const width of [1100, 860, 620, 560, 440, 380, 277]) {
      frame.style.width = width + 'px';
      for (const e of frame.querySelectorAll('.hardware-io-field label, .hardware-io-toggle button, .hardware-io-add-button, .hardware-io-card-type')) {
        const range = document.createRange(); range.selectNodeContents(e);
        const text = range.getBoundingClientRect(), box = e.getBoundingClientRect();
        check(text.width <= box.width + 0.5 && text.height <= box.height + 1, language + ' ' + width + ' px: ' + e.textContent + ' is cut off');
      }
      for (const e of frame.querySelectorAll('.hardware-io-card, .hardware-io-delete, .hardware-io-field')) {
        check(e.getBoundingClientRect().right <= frame.getBoundingClientRect().right + 0.5, language + ' ' + width + ' px: wider than the page');
      }
    }
  }
  document.body.dataset.result = 'pass';
})().catch(error => { document.body.dataset.result = 'fail'; document.body.prepend(String(error.stack || error)); });
</script></body></html>`;
if (texts) {
  runDomHarness({label: 'Web Admin I/O page', html: harness, tmpPrefix: 'hometiles-io-', expect: /data-result="pass"/,
    extraArgs: ['--virtual-time-budget=20000', '--window-size=1280,900']});
}
