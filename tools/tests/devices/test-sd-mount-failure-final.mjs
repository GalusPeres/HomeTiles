// A board without a microSD card tried to mount it again for every caller
// that asked for the card: Web Admin pages (/, /api/folders/tab through the
// Pixelanim file list), the file manager, the screensaver and diagnostics.
// Each attempt held the caller about one second (power reset plus mount
// attempts, issue #148 log on the Guition JC1060P470C), and on the P4 boards a
// failed mount's cleanup touches the SDMMC host the Wi-Fi link shares (#55).
// A failed mount is now final until restart on every board, in one place.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const device = read('src/devices/device.cpp');

const body = signature => {
  const start = device.indexOf(`${signature} {`);
  assert.ok(start >= 0, signature);
  return device.slice(start, device.indexOf('\n}\n', start));
};

// One flag, set only by a failed result, never cleared at runtime.
assert.equal((device.match(/bool g_sd_mount_failed = false;/g) || []).length, 1, 'one shared flag');
assert.equal((device.match(/g_sd_mount_failed = true;/g) || []).length, 1, 'set in one place');
assert.equal((device.match(/g_sd_mount_failed = false;/g) || []).length, 1,
             'only the initializer clears it');
const keep = body('bool keep_sd_result()');
assert.match(keep, /if \(!g_sd_ready_cached && !g_sd_mount_failed\) \{\s*g_sd_mount_failed = true;/,
             'only a failed result makes it final');
assert.match(keep, /SD card stays unavailable until restart/, 'logged once');

// Every path that can mount the card checks the flag before the device is
// asked, and hands the device's result to keep_sd_result().
for (const name of ['initSDCard', 'sdReady']) {
  const fn = body(`bool ${name}()`);
  const guard = fn.indexOf('if (g_sd_mount_failed) return false;');
  const call = fn.indexOf(`DeviceImpl::${name}()`);
  assert.ok(guard > 0 && call > guard, `${name} checks the flag before the device mounts`);
  assert.match(fn, new RegExp(`g_sd_ready_cached = DeviceImpl::${name}\\(\\);\\s*return keep_sd_result\\(\\);`),
               `${name} keeps a failed result`);
}
const writable = body('bool sdWritable()');
const writableGuard = writable.indexOf('if (g_sd_mount_failed) return false;');
assert.ok(writableGuard > 0 && writable.indexOf('DeviceImpl::sdWritable()') > writableGuard,
          'the JC1060 write check does not mount a failed card again');
assert.doesNotMatch(writable.slice(writable.indexOf('DeviceImpl::sdWritable()')), /keep_sd_result/,
                    'a read-only card is no failed mount');
assert.match(body('bool resumeSDCardAfterNetworkTransition()'), /return keep_sd_result\(\);/,
             'a failed remount after a network change is final too');
assert.doesNotMatch(body('bool suspendSDCardForNetworkTransition()'), /g_sd_mount_failed/,
                    'suspending a mounted card is no failure');

// Nothing outside the device layer reaches a board's SD functions directly.
const walk = dir => fs.readdirSync(path.join(root, dir), {withFileTypes: true}).flatMap(entry => {
  const rel = path.posix.join(dir, entry.name);
  if (entry.isDirectory()) return rel === 'src/devices' ? [] : walk(rel);
  return /\.(cpp|h|c)$/.test(entry.name) ? [rel] : [];
});
const bypass = [...walk('src'), 'HomeTiles.ino'].filter(file =>
  /DeviceImpl::(initSDCard|sdReady|sdWritable|resumeSDCardAfterNetworkTransition)\(/.test(read(file)));
assert.deepEqual(bypass, [], 'SD callers go through Device::');
assert.match(read('src/core/hardware/board_hal.cpp'), /return Device::initSDCard\(\);/, 'the boot attempt too');

console.log('SD: a failed mount is final until restart on every board, checked in device.cpp');
