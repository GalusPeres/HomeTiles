// Issue #168 (JC4880P443 rev3): after "Response not received for [0x11d]
// (Req_WifiGetConfig)" ESP-Hosted 2.11.6 copied the Wi-Fi configuration out
// of a NULL response (load access fault at 0x14). ESP-Hosted 2.13.1 of
// arduino-esp32 4.0.0 guards rpc_wifi_get_config and the parse failures
// itself (upstream 00985b1 and 6842af4d70), but rpc_wifi_get_ps and
// rpc_wifi_ap_get_sta_list still read from a missing answer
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
const sha256 = (data) => crypto.createHash('sha256').update(data).digest('hex');

const marker = 'HomeTiles RPC %s: no answer from the co-processor, nothing copied';
const patch = read(`${fixDir}/hometiles-rx-rpc-2.13.1.patch`);
const readme = read(`${fixDir}/README.md`);

// The two 2.13.1 wrappers that read from a NULL response are guarded.
assert.match(patch, /^-\t\*type = resp->u\.wifi_ps\.ps_mode;$/m);
assert.match(patch, /^-\tsta->num = resp->u\.wifi_ap_sta_list\.num;$/m);
const added = patch
  .split('\n')
  .filter((line) => line.startsWith('+'))
  .join('\n');
assert.ok(added.includes('if (resp && resp->resp_event_status == SUCCESS) {\n+\t\t*type = resp->u.wifi_ps.ps_mode;'));
assert.ok(added.includes('\t\tsta->num = resp->u.wifi_ap_sta_list.num;\n+\t} else {\n+\t\tsta->num = 0;'));
// rpc_wifi_get_config keeps the upstream guard and names a missing answer.
assert.match(patch, /^ \tif \(resp && resp->resp_event_status == SUCCESS\) \{\n \t\tg_h\.funcs->_h_memcpy\(conf, &resp->u\.wifi_config\.u, sizeof\(wifi_config_t\)\);\n\+\t\} else \{\n\+\t\thometiles_rpc_no_answer\(__func__, resp\);$/m);

// Only a missing answer logs; a failure status from the C6 stays quiet.
assert.ok(added.includes('\tif (!resp)\n+\t\tESP_LOGE(TAG, "HomeTiles RPC %s: no answer from the co-processor, "'));
assert.ok(readme.includes('`6842af4d70`'), 'the README names the upstream parse-failure fix');

// Both P4 variants carry the object; the release paths inject and require it.
for (const variant of ['esp32p4-libs', 'esp32p4_es-libs']) {
  const object = `${fixDir}/${variant}/rpc_wrap.c.obj`;
  assert.ok(readme.includes(sha256(bytes(object))), `README lists the SHA-256 of ${object}`);
  assert.ok(bytes(object).includes(Buffer.from(marker)));
}
assert.ok(readme.includes(sha256(patch)), 'README lists the patch hash (LF text)');

const workflow = read('.github/workflows/firmware.yml');
assert.ok(workflow.includes(`grep -a -F -q "${marker}" "\${firmware_bin}"`));
assert.match(workflow, /fixed_objects=\("\$\{fix_dir\}\/\$\{variant\}"\/\*\.obj\)\n\s+test "\$\{#fixed_objects\[@\]\}" -eq 5/);
const localBuild = read('tools/build-firmware-local.ps1');
assert.ok(localBuild.includes(`Select-String -SimpleMatch '${marker}'`));
const installer = read('tools/apply-esp-hosted-fixes-local.ps1');
assert.match(installer, /Get-ChildItem -LiteralPath \(Join-Path \$fixDirectory \$variant\) -Filter '\*\.obj'/);

console.log('ESP-Hosted RPC: a missing answer is never copied from');
