// Issues #181 (JC1060P470C V3) and #168 (JC4880P443 rev3): ESP-Hosted 2.11.6
// lost the C6's RPC answers about 430 ms after the SDIO link started, at 40,
// 20 and 10 MHz alike. The release SDIO object parks a finished read for the
// drain task and skips empty read windows, as ESP-Hosted 3.x does. ESP-Hosted
// 2.13.1 of arduino-esp32 4.0.0 still drops them, so the rule is ported
// (tools/esp-hosted-4.0.0-fixes/hometiles-rx-rpc-2.13.1.patch).
import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const fixDir = 'tools/esp-hosted-4.0.0-fixes';
const read = (relativePath) =>
  fs.readFileSync(path.join(root, relativePath), 'utf8').replaceAll('\r\n', '\n');
const bytes = (relativePath) => fs.readFileSync(path.join(root, relativePath));
const sha256 = (relativePath) =>
  crypto.createHash('sha256').update(bytes(relativePath)).digest('hex');

const marker =
  'HomeTiles SDIO RX parks reads for the drain task and skips empty windows (ESP-Hosted 3.x)';
const patch = read(`${fixDir}/hometiles-rx-rpc-2.13.1.patch`);
const readme = read(`${fixDir}/README.md`);

// The patch: wait up to 40 ms in 1 ms steps instead of discarding the read.
assert.match(patch, /^\+#define SDIO_RX_SLOT_WAIT_STEP_MS\s+1$/m);
assert.match(patch, /^\+#define SDIO_RX_SLOT_WAIT_MAX_MS\s+40$/m);
assert.match(patch, /^\+\t\tif \(sdio_rx_slot_busy\(\)\) \{$/m);
assert.match(patch, /^\+\t\t\t\tg_h\.funcs->_h_msleep\(SDIO_RX_SLOT_WAIT_STEP_MS\);$/m);
assert.match(patch, /^\+\t\t\t\t\twaited_ms < SDIO_RX_SLOT_WAIT_MAX_MS\);$/m);
assert.match(patch, /^-\t\tif \(double_buf\.read_index < 0\) \{$/m);
assert.match(patch, /^\+\t\tif \(!sdio_rx_slot_busy\(\)\) \{$/m);
assert.match(patch, /return \*\(volatile int \*\)&double_buf\.read_index >= 0;/);

// Empty window: zero length and zero offset return OK without the old line.
assert.match(patch, /^\+\t\t\tif \(!\(hdr\[2\] \| hdr\[3\] \| hdr\[4\] \| hdr\[5\]\)\) \{$/m);
assert.match(patch, /^\+\t\t\t\treturn ESP_OK;$/m);
assert.match(patch, /^-\t\t\tESP_LOGE\(TAG, "Dropping packet\(s\) from stream"\);$/m);
assert.match(patch, /^-\t\t\tESP_LOGE\(TAG, "task still writing Rx data to queue!"\);$/m);
assert.match(patch, /^-\t\t\tESP_LOGE\(TAG, "Failed to push data to rx queue"\);$/m);

// Every new ERROR line of the stream and slot rules is rate-limited; the
// markers are printed once at start.
const patchedBody = patch
  .split('\n')
  .filter((line) => line.startsWith('+'))
  .join('\n');
for (const text of ['HomeTiles SDIO RX empty window skipped: ', 'Dropping packet(s) from stream: remaining=',
  'Failed to push data to rx queue: count=', 'HomeTiles SDIO RX waited ', 'task still writing Rx data to queue! ']) {
  assert.ok(patchedBody.includes(text), `the patch logs "${text}"`);
}
// empty window, drop, push, wait, slot drop, and the two padding lines
assert.equal((patchedBody.match(/sdio_diag_should_log\(count\)/g) ?? []).length, 7);

// Both release objects carry the new marker; the patch and objects are documented.
for (const variant of ['esp32p4-libs', 'esp32p4_es-libs']) {
  const object = `${fixDir}/${variant}/sdio_drv.c.obj`;
  assert.ok(bytes(object).includes(Buffer.from(marker)), `${object} has the 3.x RX rules`);
  assert.ok(
    bytes(object).includes(Buffer.from('HomeTiles SDIO RX on ESP-Hosted 2.13.1 (raw PKT_LEN check and pending drain upstream)')),
    `${object} is the 2.13.1 object`,
  );
  assert.ok(readme.includes(sha256(object)), `README lists the SHA-256 of ${object}`);
}
// Hash the patch text with LF endings: a Windows checkout may rewrite it.
assert.ok(readme.includes(crypto.createHash('sha256').update(patch).digest('hex')));

// The release workflow and the local build refuse a P4 image without it.
const workflow = read('.github/workflows/firmware.yml');
assert.ok(workflow.includes(`grep -a -F -q "${marker}" "\${firmware_bin}"`));
const localBuild = read('tools/build-firmware-local.ps1');
assert.ok(localBuild.includes(`Select-String -SimpleMatch '${marker}'`));
assert.match(localBuild, /\$resolvedEspHostedRxVariant -ne 'repo-short-tail' -and\s+-not \$sdioRxSlotWaitMarker/);

console.log('ESP-Hosted RX: reads wait for the drain task, empty windows are skipped');
