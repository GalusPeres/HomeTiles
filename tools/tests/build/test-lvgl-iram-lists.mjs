// The LVGL functions kept in internal RAM (tools/s3-lvgl-iram,
// tools/p4-lvgl-iram) were whole files until v0.9.12b4: 41 KB on the S3, a
// sixth of it never run and half of it for 1 % of the work (counted on the
// Linux build, 2026-12-23). The lists name single functions now. A name LVGL
// does not have any more is no link error, the function just stays in flash:
// every name must be a function of its file, once, and no pattern may take a
// whole file again.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {lvglHost} from '../../lib/lvgl-host.mjs';

const root = path.resolve(import.meta.dirname, '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n?/g, '\n');
const lists = {
  s3: read('tools/s3-lvgl-iram/lvgl-iram.ld'),
  p4: read('tools/p4-lvgl-iram/lvgl-iram.ld'),
};
const functions = {};
for (const [chip, text] of Object.entries(lists)) {
  assert.doesNotMatch(text, /\.text \.text\.\*|\(\.text\)|\.text\.\*[ )]/, `${chip}: no whole files`);
  functions[chip] = [...text.matchAll(/\n {4}\*(\w+\.c)\.o\(\n([\s\S]*?)\)(?=\n)/g)].flatMap(([, file, patterns]) =>
    patterns.split('\n').map(line => {
      const names = line.trim().split(' ');
      const name = names.at(-2).replace(/^\.text\./, '');
      // The xtensa compiler writes name$isra$0, the RISC-V one name.isra.0.
      assert.deepEqual(names, chip === 's3'
        ? [`.literal.${name}`, `.literal.${name}$*`, `.text.${name}`, `.text.${name}$*`]
        : [`.text.${name}`, `.text.${name}.*`], `${chip}: ${line.trim()}`);
      return {file, name};
    }));
  const names = functions[chip].map(f => `${f.file} ${f.name}`);
  assert.equal(new Set(names).size, names.length, `${chip}: each function once`);
  assert.equal((text.match(/\.text\.\w+(?= )/g) ?? []).length, names.length, `${chip}: every line was read`);
}
assert.ok(functions.s3.length > 120 && functions.p4.length > 100);

const host = await lvglHost(root);
if (!host) {
  console.log('SKIP: the names need the LVGL sources (list checks passed)');
  process.exit(0);
}
const sources = {};
const walk = dir => {
  for (const entry of fs.readdirSync(dir, {withFileTypes: true})) {
    const file = path.join(dir, entry.name);
    if (entry.isDirectory()) walk(file);
    else if (entry.name.endsWith('.c')) (sources[entry.name] ??= []).push(file);
  }
};
walk(path.join(host.flags[host.flags.indexOf('-I') + 1], 'src'));
walk(path.join(root, 'src'));
const missing = [];
for (const [chip, list] of Object.entries(functions)) {
  for (const {file, name} of list) {
    const found = (sources[file] ?? []).some(source =>
      // Written there, or made by one of its macros or included headers.
      new RegExp(`\\b${name}\\s*\\(`).test(fs.readFileSync(source, 'utf8')) ||
      fs.readdirSync(path.dirname(source)).filter(f => f.endsWith('.h')).some(h =>
        new RegExp(`\\b${name}\\s*\\(`).test(fs.readFileSync(path.join(path.dirname(source), h), 'utf8'))));
    if (!found) missing.push(`${chip}: ${file} ${name}`);
  }
}
assert.deepEqual(missing, [], 'functions LVGL does not have (any more)');
console.log(`PASS: ${functions.s3.length} functions in the S3's list and ${functions.p4.length} in the P4's, all of them LVGL's`);
