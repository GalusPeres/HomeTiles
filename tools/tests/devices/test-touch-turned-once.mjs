// A turned panel turns the touch point once: either its driver does, or
// DisplayManager::readTouch(). On the JC1060F570C (ESP32-S31) mounted upside
// down both did, so a tap landed where it would without the turn, on the other
// side of the picture. Every board is asked here what its driver does and, with
// the real device_select.h, whether the shared turn runs for it.
import assert from 'node:assert/strict';
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {findCompiler} from '../../lib/cpp-host.mjs';
import {repoRoot} from '../../lib/admin-source.mjs';

const read = (file) => fs.readFileSync(path.join(repoRoot, file), 'utf8').replaceAll('\r\n', '\n');
const manager = read('src/core/display/display_manager.cpp');
const at = manager.indexOf('bool IRAM_ATTR DisplayManager::readTouch(');
const condition = manager.slice(manager.indexOf('#if ', at), manager.indexOf('  switch (rotation & 0x03) {', at));
assert.ok(condition.length > 100 && condition.length < 900, 'the shared turn has its condition');

const walk = (dir) => fs.readdirSync(dir, {withFileTypes: true}).flatMap((entry) =>
  entry.isDirectory() ? walk(path.join(dir, entry.name)) : [path.join(dir, entry.name)]);
const devices = [...new Set([...read('src/devices/device_select.h').matchAll(/^\s*(?:\/\/ )?#define (DEVICE_\w+)$/gm)].map((match) => match[1]))]
  .filter((name) => {
    // A family's name has no folder, or an empty one left behind.
    const dir = path.join(repoRoot, 'src/devices', name.replace('DEVICE_', '').toLowerCase());
    return !name.includes('LAYOUT_TEST') && fs.existsSync(dir) && walk(dir).some((file) => file.endsWith('.cpp'));
  });
assert.ok(devices.length >= 25, devices.join(', '));

const compiler = findCompiler();
if (!compiler) {
  console.log('SKIP: touch turned once requires a C++ compiler');
  process.exit(0);
}
const shared = [];
for (const define of devices) {
  const code = walk(path.join(repoRoot, 'src/devices', define.replace('DEVICE_', '').toLowerCase()))
    .filter((file) => file.endsWith('.cpp')).map((file) => fs.readFileSync(file, 'utf8').replaceAll('\r\n', '\n')).join('\n');
  // What stands in getTouch() and in the helper it maps with.
  const bodies = ['getTouch', 'mapTouch'].flatMap((name) => [...code.matchAll(new RegExp(`^( *)(?:static )?(?:bool|void) (?:\\w+::)?${name}\\([^;{]*\\{\\n`, 'gm'))]
    .map((match) => code.slice(match.index, code.indexOf(`\n${match[1]}}\n`, match.index))));
  assert.ok(bodies.length, define);
  // The Tab5's library knows its display's rotation.
  const driver = bodies.some((body) => /g_rotation|effectiveRotation\(\)|M5\.(?:Touch|Display)/.test(body));
  const answer = spawnSync(compiler, ['-E', '-P', '-xc++', '-', '-I', repoRoot, '-DHOMETILES_CI_TARGET', `-D${define}`],
    {encoding: 'utf8', input: `#include "src/devices/device_select.h"\n${condition}\nSHARED_TURN\n#endif\n`});
  assert.equal(answer.status, 0, `${define}: ${answer.stderr}`);
  const turnedHere = answer.stdout.includes('SHARED_TURN');
  assert.notEqual(driver, turnedHere, `${define}: the point is turned ${driver ? 'twice' : 'by nobody'}`);
  if (turnedHere) shared.push(define);
}

console.log(`Touch point: ${devices.length} boards turn it once, ${shared.length} of them in the display manager (${shared.join(', ')}).`);
