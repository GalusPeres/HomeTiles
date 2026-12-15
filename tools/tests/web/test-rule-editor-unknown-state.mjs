// #192 (TomRom27, v0.9.10): a text sensor picked as the rules entity showed
// only "Icon color by value" when the panel had no state for it yet, so no
// state rule could be added until the editor was redrawn. An entity without a
// usable state is neither a number nor text: both sections stay open, and the
// open editor follows the next value refresh. Runs the delivered functions.
import assert from 'node:assert/strict';
import vm from 'node:vm';
import {extractDeliveredFunction} from '../../lib/admin-source.mjs';

const context = vm.createContext({
  String, Number, Math, Array, Object, JSON,
  sensorMetaCache: {values: {
    'sensor.task_status': 'completed',
    'sensor.power': '42.5 W',
    'sensor.gone': 'unavailable',
    'sensor.json_text': '{"state":"idle"}',
    'sensor.json_number': '{"state":"7"}',
  }},
  iconColorEl: () => null,
});
vm.runInContext(['iconColorTrim', 'iconColorParseDecimal', 'iconColorLeadingNumber', 'iconColorPayloadState',
  'iconColorStateKind', 'iconColorSensorKind'].map(extractDeliveredFunction).join('\n'), context);

const kind = entity => context.iconColorSensorKind('tab0', entity);
assert.equal(kind('sensor.task_status'), 'text');
assert.equal(kind('sensor.power'), 'number');
assert.equal(kind('sensor.json_text'), 'text');
assert.equal(kind('sensor.json_number'), 'number');
// No state yet or no usable one: undecided, never "number".
assert.equal(kind('sensor.not_on_the_panel_yet'), '');
assert.equal(kind('sensor.gone'), '');
for (const state of ['', 'unknown', 'None', 'null', '--', undefined, null]) {
  assert.equal(context.iconColorStateKind(state), '', 'undecided: ' + state);
}

// The editor hides a section only for a known kind.
const sync = extractDeliveredFunction('syncIconColorFields');
assert.match(sync, /showBar\s*=\s*stateKind\s*!==\s*["']text["']/);
assert.match(sync, /showRows\s*=\s*stateKind\s*!==\s*["']number["']/);

// A value refresh redraws the open tile's rule sections.
const refresh = extractDeliveredFunction('loadSensorValues');
assert.match(refresh, /restoreCurrentTileSelectionUi\(\);[\s\S]{0,200}syncIconColorFields\(currentTileTab\)/);

console.log('Rule editor unknown state test passed');
