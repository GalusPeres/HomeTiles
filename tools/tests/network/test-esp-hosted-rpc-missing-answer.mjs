// Issue #168 (JC4880P443 rev3): after "Response not received for [0x11d]
// (Req_WifiGetConfig)" ESP-Hosted 2.11.6 copied the Wi-Fi configuration out
// of a NULL response (load access fault at 0x14). The RPC wrappers now check
// every response before copying (tools/esp-hosted-3.3.7-rx-fix/
// rpc-missing-response-checks.patch, upstream 00985b1 and 6842af4d70).
import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const fixDir = 'tools/esp-hosted-3.3.7-rx-fix';
const read = (relativePath) =>
  fs.readFileSync(path.join(root, relativePath), 'utf8').replaceAll('\r\n', '\n');
const bytes = (relativePath) => fs.readFileSync(path.join(root, relativePath));
const sha256 = (data) => crypto.createHash('sha256').update(data).digest('hex');

const marker = 'HomeTiles RPC %s: no answer from the co-processor, nothing copied';
const patch = read(`${fixDir}/rpc-missing-response-checks.patch`);
const readme = read(`${fixDir}/README.md`);

// The three 2.11.6 wrappers that read from a NULL response are guarded.
assert.match(patch, /^-\tg_h\.funcs->_h_memcpy\(conf, &resp->u\.wifi_config\.u, sizeof\(wifi_config_t\)\);$/m);
assert.match(patch, /^-\t\*type = resp->u\.wifi_ps\.ps_mode;$/m);
assert.match(patch, /^-\tsta->num = resp->u\.wifi_ap_sta_list\.num;$/m);
const added = patch
  .split('\n')
  .filter((line) => line.startsWith('+'))
  .join('\n');
assert.ok(added.includes('if (resp && resp->resp_event_status == SUCCESS) {\n+\t\tg_h.funcs->_h_memcpy(conf, &resp->u.wifi_config.u, sizeof(wifi_config_t));'));
assert.ok(added.includes('if (resp && resp->resp_event_status == SUCCESS) {\n+\t\t*type = resp->u.wifi_ps.ps_mode;'));
assert.ok(added.includes('\t\tsta->num = resp->u.wifi_ap_sta_list.num;\n+\t} else {\n+\t\tsta->num = 0;'));

// Only a missing answer logs; a failure status from the C6 stays quiet.
assert.ok(added.includes('\tif (!resp)\n+\t\tESP_LOGE(TAG, "HomeTiles RPC %s: no answer from the co-processor, "'));

// Upstream 6842af4d70: parse failures are no longer reported as success.
assert.ok(added.includes('app_resp->resp_event_status = RPC_ERR_PROTOBUF_DECODE;'));
assert.ok(added.includes('app_resp->resp_event_status = RPC_ERR_MEMORY_FAILURE;'));
assert.ok(added.includes('if (got > requested)'));

// Both P4 variants carry the objects; the release paths inject and require them.
for (const variant of ['esp32p4-libs', 'esp32p4_es-libs']) {
  for (const name of ['rpc_wrap.c.obj', 'rpc_rsp.c.obj']) {
    const object = `${fixDir}/${variant}/${name}`;
    assert.ok(readme.includes(sha256(bytes(object))), `README lists the SHA-256 of ${object}`);
  }
  assert.ok(bytes(`${fixDir}/${variant}/rpc_wrap.c.obj`).includes(Buffer.from(marker)));
}
assert.ok(readme.includes(sha256(patch)), 'README lists the patch hash (LF text)');

const workflow = read('.github/workflows/firmware.yml');
assert.ok(workflow.includes(`grep -a -F -q "${marker}" "\${firmware_bin}"`));
assert.match(workflow, /for fixed_object in "\$GITHUB_WORKSPACE\/tools\/esp-hosted-3\.3\.7-rx-fix\/\$\{variant\}"\/\*\.obj; do/);
const localBuild = read('tools/build-firmware-local.ps1');
assert.ok(localBuild.includes(`Select-String -SimpleMatch '${marker}'`));
const installer = read('tools/apply-esp-hosted-3.3.7-fixes-local.ps1');
assert.match(installer, /Get-ChildItem -LiteralPath \(Join-Path \$rxFixDirectory \$variant\) -Filter '\*\.obj'/);

console.log('ESP-Hosted RPC: a missing answer is never copied from');
