// A build meant to be fast turned into a full one on its own: arduino-cli
// empties the warm cache first, and the build took over half an hour (V2 cache,
// 2026-12-22). With -FastOnly the local build script checks the cache before
// anything else and stops with an error instead.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const script = fs.readFileSync(path.join(root, 'tools/build-firmware-local.ps1'), 'utf8').replace(/\r\n?/g, '\n');

assert.match(script, /\[switch\]\$FastOnly,/);
assert.match(script, /if \(\$FastOnly\) \{\n {4}if \(\$Clean\) \{ throw [^\n]*\}\n {4}\$Fast = \$true\n\}/, '-FastOnly implies -Fast and refuses -Clean');
const check = script.indexOf("'fast-build-check.mjs')");
const checkFails = script.indexOf('throw "No fast build possible');
const fast = script.indexOf("'fast-build.mjs')");
const stop = script.indexOf('} elseif ($FastOnly) {\n            throw "Fast build stopped');
const fallback = script.indexOf("Write-Host 'Falling back to the full arduino-cli build.'");
const full = script.indexOf('& $arduinoCli compile @cleanArgs');
assert.ok(check > 0 && check < checkFails && checkFails < fast, 'the cache is checked before the fast build starts');
assert.ok(fast < stop && stop < fallback && fallback < full, 'every other end of the fast build stops before the full one');
// The full build only runs when the fast one is not done, and with -FastOnly
// a fast build is either done or has thrown.
assert.match(script, /if \(-not \$fastDone\) \{\n/);
assert.equal((script.match(/\$fastDone = \$true/g) ?? []).length, 1);
console.log('PASS: -FastOnly never reaches the full build');
