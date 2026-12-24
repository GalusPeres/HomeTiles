// While the panel asks GitHub for an update, the S3 boards whose panel reads
// the PSRAM directly run it at a lower pixel clock: the encrypted connection
// takes the memory's time and the picture slips. The T3E V2.4's driver has the
// guard, but the sketch's list named only the boards before it, so the V2.4
// went through every check without. The sketch and src/devices/device.cpp have
// to name every board whose driver brings the guard.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {repoRoot} from '../../lib/admin-source.mjs';

const read = (file) => fs.readFileSync(path.join(repoRoot, file), 'utf8').replaceAll('\r\n', '\n').replaceAll('\\\n', ' ');
const boards = [];
for (const name of fs.readdirSync(path.join(repoRoot, 'src/devices'))) {
  const file = path.join(repoRoot, 'src/devices', name, `device_${name}.cpp`);
  if (fs.existsSync(file) && /::displayUpdateCheckGuardBegin\(\)/.test(fs.readFileSync(file, 'utf8'))) boards.push(`DEVICE_${name.toUpperCase()}`);
}
boards.sort();
assert.ok(boards.length >= 4, boards.join(', '));

for (const [file, call] of [['HomeTiles.ino', 'Device::displayUpdateCheckGuard'], ['src/devices/device.cpp', 'DeviceImpl::displayUpdateCheckGuard']]) {
  const text = read(file);
  for (const step of ['Begin', 'End']) {
    const at = text.indexOf(`${call}${step}()`);
    assert.ok(at > 0, `${file} calls ${step}`);
    const list = text.slice(text.lastIndexOf('#if defined(', at), at).split('\n')[0];
    assert.deepEqual([...list.matchAll(/defined\((\w+)\)/g)].map((match) => match[1]).sort(), boards, `${file}: ${step}`);
  }
}

console.log(`Update check: ${boards.length} boards run it at the lower pixel clock.`);
