// Issues #168 and #181: the new boards ship their own C6 firmware, and the
// reporter's monitor shows only console (ESP_LOG) lines. The first Wi-Fi
// start logs the ESP-Hosted host and C6 versions once at ERROR level, from
// the values the core read at ESP-Hosted start (no extra RPC).
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const manager = fs
  .readFileSync(path.join(root, 'src/network/network_manager.cpp'), 'utf8')
  .replaceAll('\r\n', '\n');

const fn = manager.slice(manager.indexOf('static void logCoprocessorVersionOnce() {'));
const body = fn.slice(0, fn.indexOf('\n}\n'));
assert.ok(body.length > 0, 'logCoprocessorVersionOnce exists');
assert.match(body, /static bool logged = false;\n\s+if \(logged\) return;\n\s+logged = true;/);
assert.match(body, /hostedGetHostVersion\(&host\[0\], &host\[1\], &host\[2\]\);/);
assert.match(body, /hostedGetSlaveVersion\(&c6\[0\], &c6\[1\], &c6\[2\]\);/);
assert.doesNotMatch(body, /esp_hosted_get_coprocessor_fwversion|hostedHasUpdate/, 'no extra RPC');
assert.match(body, /ESP_LOGE\("HomeTiles", "ESP-Hosted host %lu\.%lu\.%lu, C6 firmware %lu\.%lu\.%lu%s"/);
assert.match(body, /reported \? "" : " \(not reported\)"/);

// Called after the first successful STA start, only on ESP-Hosted builds.
const start = manager.slice(manager.indexOf('bool HomeTilesNetworkManager::ensureWifiStationStarted() {'));
const startBody = start.slice(0, start.indexOf('\n}\n'));
assert.match(
  startBody,
  /logNetworkHeap\("after-WiFi\.mode"\);\n#if defined\(CONFIG_ESP_WIFI_REMOTE_ENABLED\) && CONFIG_ESP_WIFI_REMOTE_ENABLED\n\s+logCoprocessorVersionOnce\(\);\n#endif/,
);
assert.match(
  manager,
  /#if defined\(CONFIG_ESP_WIFI_REMOTE_ENABLED\) && CONFIG_ESP_WIFI_REMOTE_ENABLED\n\/\/ Once per boot: the ESP-Hosted host version/,
);

console.log('C6 firmware version: logged once per boot at the first Wi-Fi start');
