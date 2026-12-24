// The ESP32-S31's linker script gives ROM functions fixed addresses under their
// plain names, and a name with a fixed address wins over a function of the same
// name that the build compiles. LVGL's JPEG decoder has two of them: the ROM's
// older one was called with LVGL's data and every cover crashed ("Load address
// misaligned", discussion #193). Both builds rename LVGL's for the S31. With
// the toolchain at hand this looks for further ones on every chip.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

const root = path.resolve(import.meta.dirname, '..', '..', '..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replaceAll('\r\n', '\n');
const renamed = ['jd_prepare', 'jd_decomp'];
const flags = renamed.map((name) => `-D${name}=lv_${name}`).join(' ');

const workflow = read('.github/workflows/firmware.yml');
const s31 = workflow.match(/if \[ "\$\{\{ matrix\.rx_variant \}\}" = "native-s31" \]; then\n([\s\S]*?)\n {10}fi\n/);
assert.ok(s31, 'the workflow has a step for the S31');
assert.ok(s31[1].includes(`common_flags="\${common_flags} ${flags}"`), 'the GitHub build renames both for the S31');
assert.equal(workflow.split(flags).length, 2, 'and for no other chip');
assert.ok(workflow.indexOf(flags) < workflow.indexOf('compiler.c.extra_flags=-DHOMETILES_CI_TARGET'), 'before the flags are used');
for (const name of renamed) assert.ok(workflow.includes(`grep -F -q ".text.lv_${name}" "build/ci/\${{ matrix.key }}/HomeTiles.ino.map"`), 'the finished image is checked');

const local = read('tools/build-firmware-local.ps1');
const block = local.match(/if \(\$buildProfile\.chipFamily -eq 'ESP32-S31'\) \{\n([^}]*)\}/);
assert.ok(block && block[1].includes(`$commonFlags += ' ${flags}'`), 'the local build does the same');
assert.ok(local.indexOf(flags) < local.indexOf('$cppFlags = "-DHOMETILES_CI_TARGET'), 'before the flags are used');

const arduino = path.join(os.homedir(), 'Documents', 'Arduino');
const libs = path.join(arduino, 'esp32-core-4.0.0', 'packages', 'esp32', 'tools');
const lvgl = path.join(arduino, 'libraries', 'lvgl', 'src');
if (!fs.existsSync(lvgl) || !fs.existsSync(path.join(libs, 'esp32s31-libs'))) {
  console.log('SKIP: looking for further fixed names needs the ESP32 core and LVGL');
} else {
  const sources = [];
  const walk = (dir) => {
    for (const entry of fs.readdirSync(dir, {withFileTypes: true})) {
      const file = path.join(dir, entry.name);
      if (entry.isDirectory()) walk(file);
      else if (/\.(c|cpp)$/.test(entry.name)) sources.push(file);
    }
  };
  walk(lvgl);
  walk(path.join(root, 'src'));
  // Functions as LVGL and this project write them: at the start of a line, no
  // static, a body behind the arguments.
  const own = new Map();
  for (const file of sources) {
    const text = fs.readFileSync(file, 'utf8').replaceAll('\r\n', '\n');
    for (const match of text.matchAll(/^(?!static\b|typedef\b|return\b|else\b)[A-Za-z_][\w \t*]*?[ *](\w+)\s*\([^;{}()]*(?:\([^;{}()]*\)[^;{}()]*)*\)\s*\{/gm)) {
      if (!own.has(match[1])) own.set(match[1], path.relative(lvgl, file));
    }
  }
  assert.ok(own.has('jd_prepare') && own.has('jd_decomp') && own.has('lv_obj_create'), 'the functions are found');
  for (const chip of ['esp32s31', 'esp32s3', 'esp32p4', 'esp32p4_es']) {
    const scripts = path.join(libs, `${chip}-libs`, '4.0.0', 'ld');
    if (!fs.existsSync(scripts)) continue;
    const linked = fs.readFileSync(path.join(libs, `${chip}-libs`, '4.0.0', 'flags', 'ld_scripts'), 'utf8');
    const hit = new Set();
    for (const name of fs.readdirSync(scripts)) {
      if (!linked.includes(name)) continue;
      const text = fs.readFileSync(path.join(scripts, name), 'utf8').replace(/\/\*[\s\S]*?\*\//g, '');
      // PROVIDE(name = address) gives way to a function of the build.
      for (const match of text.matchAll(/^\s*(\w+)\s*=\s*0x[0-9a-fA-F]+\s*;/gm)) if (own.has(match[1])) hit.add(match[1]);
    }
    const expected = chip === 'esp32s31' ? [...renamed].sort() : [];
    assert.deepEqual([...hit].sort(), expected, `${chip}: ${[...hit].map((name) => `${name} (${own.get(name)})`).join(', ')}`);
  }
}

console.log('LVGL\'s JPEG decoder does not end up in the ROM\'s on the S31.');
