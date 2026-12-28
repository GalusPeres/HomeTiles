// No tracked file names a folder of the PC it was made on (user 2026-12-28:
// the prebuilt P4 objects and the headers of the fonts carried the Windows
// user name into the repository, the objects also into the firmware files).
// Objects get neutral paths of the same length: tools/neutral-build-paths.mjs.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';
import {neutralPaths} from '../../neutral-build-paths.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const listed = spawnSync('git', ['ls-files', '-z'], {cwd: root, encoding: 'utf8', maxBuffer: 1 << 26});
assert.equal(listed.status, 0, listed.stderr);
const files = listed.stdout.split('\0').filter(Boolean);
assert.ok(files.length > 1000, `only ${files.length} tracked files`);

// A Windows, macOS or Linux user folder; GitHub's own runner is nobody's, a
// name in angle brackets or a variable is an example.
const FOLDER = /(?:[A-Za-z]:[\\/]{1,2}Users[\\/]{1,2}|(?<![\w.-])\/Users\/|(?<![\w.-])\/home\/)(?!runner\b)[A-Za-z0-9_.-]+/;
const found = [];
for (const file of files) {
  if (file === 'tools/tests/build/test-no-private-paths.mjs') continue;
  const full = path.join(root, file);
  if (!fs.existsSync(full) || !fs.statSync(full).isFile()) continue;
  const hit = fs.readFileSync(full).toString('latin1').match(FOLDER);
  if (hit) found.push(`${file}: ${hit[0]}`);
}
assert.deepEqual(found, [], 'run tools/neutral-build-paths.mjs on a new object, or write the path without the folder');

// The replacement keeps every length and nothing of the name.
for (const [before, after] of [
  ['x C:/Users/someone/Documents/Arduino/core/a.h\0y', 'x C:/build/_________________________/core/a.h\0y'],
  ['C:\\Users\\someone\\AppData\\Local\\Temp\\t\\1\\scratchpad\\b.c', null],
  ['/C:/Users/x/src/c.c', '/C:/build/__/src/c.c'.replace('__', '_')],
]) {
  const {count, data} = neutralPaths(Buffer.from(before, 'latin1'));
  const text = data.toString('latin1');
  assert.equal(count, 1);
  assert.equal(text.length, before.length);
  assert.doesNotMatch(text, /Users|someone|AppData|scratchpad/);
  if (after) assert.equal(text, after);
}
assert.equal(neutralPaths(Buffer.from('/home/runner/work/a.c')).count, 0);
console.log(`ok - no private path in ${files.length} tracked files`);
