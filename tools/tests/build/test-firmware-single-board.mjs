// A manual firmware run can build one board as a test artifact (for example
// the JC1060P470C V3 for issue #181) instead of every board. Every build step
// that compiles, packages or uploads runs only for that board; the release,
// tag and S3 repair paths stay as they were.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const workflow = fs.readFileSync(path.join(root, '.github/workflows/firmware.yml'), 'utf8').replace(/\r\n/g, '\n');

// The input: optional, empty builds all.
const dispatch = workflow.slice(workflow.indexOf('  workflow_dispatch:'), workflow.indexOf('\npermissions:'));
assert.match(dispatch, /\n      board:\n        description: '[^'\n]+'\n        type: string\n        required: false\n        default: ''\n/);

// The toolchain job refuses an unknown key and a combination with the S3 repair.
const toolchain = workflow.slice(workflow.indexOf('\n  toolchain:\n'), workflow.indexOf('\n  build:\n'));
const validate = toolchain.slice(toolchain.indexOf('- name: Validate requested single-board build'))
  .split(/\n      - name:/)[0];
assert.match(validate, /if: inputs\.board != ''/);
assert.match(validate, /BOARD: \$\{\{ inputs\.board \}\}/, 'the key reaches the shell as data, not as script text');
assert.doesNotMatch(validate.slice(validate.indexOf('run: |')), /\$\{\{/, 'no expression inside the script');
assert.match(validate, /if \[ -n "\$\{REPAIR_RELEASE\}" \]; then[\s\S]*?exit 1/);
assert.match(validate, /grep -Eq '\^\[a-z0-9_\]\+\$'/);
assert.match(validate, /grep -Eq "\^            key: \$\{BOARD\}\\\$" \.github\/workflows\/firmware\.yml/);

// Every matrix key has the indentation the check looks for, the V3 among them.
const matrix = workflow.slice(workflow.indexOf('# BEGIN GENERATED DEVICE MATRIX'), workflow.indexOf('# END GENERATED DEVICE MATRIX'));
const keys = [...matrix.matchAll(/^            key: ([a-z0-9_]+)$/gm)].map((match) => match[1]);
assert.equal(keys.length, [...matrix.matchAll(/^\s+- label: /gm)].length, 'one key per matrix entry');
assert.ok(keys.includes('guition_jc1060p470c_v3'));

// Every build step carries the board condition, except the release-tag check,
// which runs only for a tag or an S3 repair, and the private symbol archive,
// which also keeps the chosen board's ELF of a test run (issue #181).
const build = workflow.slice(workflow.indexOf('\n  build:\n'), workflow.indexOf('\n  repair-s3-release:\n'));
const steps = build.split(/\n      - name: /).slice(1);
assert.ok(steps.length >= 12);
for (const step of steps) {
  const name = step.split('\n')[0];
  const condition = (step.match(/\n        if: ([^\n]+)/) || [])[1];
  assert.ok(condition, `${name} has a condition`);
  if (name === 'Verify release tag matches firmware version') {
    assert.match(condition, /startsWith\(github\.ref, 'refs\/tags\/'\)/, name);
    assert.doesNotMatch(condition, /inputs\.board/, name);
    continue;
  }
  if (name === 'Archive private debug symbols') {
    assert.equal(
      condition,
      "((startsWith(github.ref, 'refs/tags/') || inputs.repair_s3_release) && matrix.publish && (!inputs.repair_s3_release || matrix.rx_variant == 'native-s3')) || (inputs.board != '' && inputs.board == matrix.key)",
    );
    // A test run files its symbols under its own run id, never under a tag.
    assert.match(step, /RELEASE_TAG: \$\{\{ inputs\.repair_s3_release \|\| \(inputs\.board != '' && format\('test-run-\{0\}', github\.run_id\)\) \|\| github\.ref_name \}\}/);
    continue;
  }
  assert.ok(condition.includes('(!inputs.board || inputs.board == matrix.key)'), `${name} runs only for the chosen board`);
}
// The public test artifact keeps carrying only the images.
assert.match(build, /- name: Upload firmware artifact\n[\s\S]*?path: build\/releases\/\*\.bin\n/);
// The release and repair jobs are unchanged: tags and the S3 repair only.
assert.match(workflow, /\n  release:\n[\s\S]*?\n    if: \$\{\{ !cancelled\(\) && startsWith\(github\.ref, 'refs\/tags\/'\) && needs\.build\.result == 'success' \}\}\n/);
assert.match(workflow, /\n  repair-s3-release:\n[\s\S]*?\n    if: github\.event_name == 'workflow_dispatch' && inputs\.repair_s3_release != ''\n/);

console.log('Firmware workflow: a manual run builds one board on request');
