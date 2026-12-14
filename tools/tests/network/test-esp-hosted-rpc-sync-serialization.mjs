// ESP-Hosted 2.13.1 (arduino-esp32 4.0.0) still puts every synchronous RPC
// answer into one global FIFO: concurrent waiters can take each other's
// answer, and late answers fill it until the RPC RX task wedges. The 3.3.7
// fix is merged onto 2.13.1 (tools/esp-hosted-4.0.0-fixes/
// rpc-sync-serialization-2.13.1.patch) with 2.13.1's thread parking,
// millisecond semaphores and serial driver start.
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
const sha256 = (data) => crypto.createHash('sha256').update(data).digest('hex');

const marker = 'HomeTiles RPC sync serialization active (UID-routed responses)';
const patch = read(`${fixDir}/rpc-sync-serialization-2.13.1.patch`);
const readme = read(`${fixDir}/README.md`);
const added = patch.split('\n').filter((line) => line.startsWith('+')).join('\n');
const removed = patch.split('\n').filter((line) => line.startsWith('-')).join('\n');

// Answers go to their UID slot instead of the global FIFO.
assert.ok(added.includes('static int route_sync_response(ctrl_cmd_t *app_resp)'));
assert.match(removed, /_h_queue_item\(rpc_rx_q, &elem, HOSTED_BLOCK_MAX\)/, 'the FIFO enqueue is gone');
assert.ok(added.includes('Dropping late/orphan sync response uid'), 'late answers are dropped');
assert.ok(added.includes('static int acquire_sync_transaction(void)'), 'sync transactions are serialized');

// 2.13.1 specifics: millisecond waits, started serial driver, parked threads.
assert.ok(added.includes('ret = g_h.funcs->_h_get_semaphore(response_sem, SEC_TO_MILLISEC(timeout_sec));'),
  '2.13.1 semaphores take milliseconds');
// 2.13.1 refuses serial reads and writes until serial_drv_start(); the merge
// keeps its call in rpc_core_init() and its stop in stop_rpc_threads().
assert.ok(!/^-\s*serial_drv_start\(\);/m.test(patch), 'the 2.13.1 serial driver start stays');
assert.ok(!/^-\s*serial_drv_stop\(\);/m.test(patch), 'the 2.13.1 serial driver stop stays');
// stop_rpc_threads() (2.13.1) waits for each park with a bound.
assert.match(added, /_h_get_semaphore\(rpc_threads_parked,\n\+\t+RPC_THREAD_PARK_TIMEOUT_MS\) == SUCCESS\)/);
assert.ok(added.includes('#define RPC_THREAD_PARK_TIMEOUT_MS  5000'), 'the park wait is bounded');
assert.match(added, /static int lock_request_mutex\(void \*mutex\)\n\+\{\n\+\twhile \(g_h\.funcs->_h_lock_mutex\(mutex, RPC_LOCK_POLL_MS\) != SUCCESS\) \{\n\+\t\tif \(!is_rpc_lib_accepting_requests\(\)\)\n\+\t\t\treturn FAILURE;/,
  'a sender in an RPC thread gives up while the core stops');
assert.ok(!/^\+.*cancel_rpc_threads/m.test(patch), 'no hard thread cancel path is left');
// The failed-send log no longer reads the freed request.
assert.ok(added.includes('ESP_LOGE(TAG,"Failed to send control req 0x%x\\n", msGiD);'));

// Both P4 variants carry both objects; README lists every hash.
for (const variant of ['esp32p4-libs', 'esp32p4_es-libs']) {
  for (const name of ['rpc_core.c.obj', 'rpc_slave_if.c.obj']) {
    const object = `${fixDir}/${variant}/${name}`;
    assert.ok(readme.includes(`\`${variant}/${name}\`: \`${sha256(bytes(object))}\``), `README lists ${object}`);
  }
  assert.ok(bytes(`${fixDir}/${variant}/rpc_core.c.obj`).includes(Buffer.from(marker)), `${variant} rpc_core has the marker`);
}
assert.ok(readme.includes(`\`rpc-sync-serialization-2.13.1.patch\`: \`${sha256(patch)}\``), 'README lists the patch hash (LF text)');

// Both build paths inject five objects and require the marker.
const workflow = read('.github/workflows/firmware.yml');
assert.ok(workflow.includes('grep -a -F -q "HomeTiles RPC sync serialization active" "${firmware_bin}"'));
assert.match(workflow, /test "\$\{#fixed_objects\[@\]\}" -eq 5/);
const localBuild = read('tools/build-firmware-local.ps1');
assert.ok(localBuild.includes("Select-String -SimpleMatch 'HomeTiles RPC sync serialization active'"));
const installer = read('tools/apply-esp-hosted-fixes-local.ps1');
assert.match(installer, /if \(\$objects\.Count -ne 5\) \{/);

console.log('ESP-Hosted RPC: synchronous answers are routed by UID on 2.13.1');
