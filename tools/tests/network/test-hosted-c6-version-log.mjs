// Issues #168 and #181: the new boards ship their own C6 firmware, and the
// reporter's monitor shows only console (ESP_LOG) lines. The first Wi-Fi
// start logs the ESP-Hosted host and C6 versions once at ERROR level, from
// the values the core read at ESP-Hosted start (no extra RPC).
//
// b825 put that line into network_manager.cpp, which includes WiFi.h:
// Arduino's esp32-hal-log.h turns ESP_LOGE into log_e there, and a
// DebugLevel=none build compiled it away. It now lives in the Wi-Fi start
// guard, which must stay free of Arduino's log macros, and both build paths
// refuse an image without the line.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (relativePath) =>
  fs.readFileSync(path.join(root, relativePath), 'utf8').replaceAll('\r\n', '\n');

const guard = read('src/network/hosted_wifi_start_guard.cpp');
const header = read('src/network/hosted_wifi_start_guard.h');
const manager = read('src/network/network_manager.cpp');
const format = 'ESP-Hosted host %lu.%lu.%lu, C6 firmware %lu.%lu.%lu%s';

// No Arduino header that pulls esp32-hal-log.h into the guard file.
for (const include of ['Arduino.h', 'WiFi.h', 'esp32-hal-log.h', 'esp32-hal.h', 'HardwareSerial.h']) {
  assert.ok(!guard.includes(`#include <${include}>`), `the guard file must not include ${include}`);
  assert.ok(!guard.includes(`#include "${include}"`), `the guard file must not include ${include}`);
}
// esp32-hal-hosted.h only brings sdkconfig.h, stdint.h and stdbool.h.
assert.match(guard, /#include <esp32-hal-hosted\.h>/);

const fn = guard.slice(guard.indexOf('void hometiles_log_coprocessor_version_once() {'));
const body = fn.slice(0, fn.indexOf('\n}\n'));
assert.ok(body.length > 0, 'hometiles_log_coprocessor_version_once exists in the guard file');
assert.match(body, /static bool logged = false;\n\s+if \(logged\) return;\n\s+logged = true;/);
assert.match(body, /hostedGetHostVersion\(&host\[0\], &host\[1\], &host\[2\]\);/);
assert.match(body, /hostedGetSlaveVersion\(&c6\[0\], &c6\[1\], &c6\[2\]\);/);
assert.doesNotMatch(body, /esp_hosted_get_coprocessor_fwversion|hostedHasUpdate/, 'no extra RPC');
assert.ok(body.includes(`ESP_LOGE(kTag, "${format}"`));
assert.match(body, /reported \? "" : " \(not reported\)"/);
assert.match(
  header,
  /#if defined\(CONFIG_ESP_WIFI_REMOTE_ENABLED\) && CONFIG_ESP_WIFI_REMOTE_ENABLED\n(?:\/\/[^\n]*\n)+void hometiles_log_coprocessor_version_once\(\);\n#endif/,
);

// The network manager only calls it, after the first successful STA start.
assert.ok(!manager.includes(format), 'no ESP_LOGE version line in network_manager.cpp (Arduino swallows it)');
assert.match(manager, /#include "src\/network\/hosted_wifi_start_guard\.h"/);
const start = manager.slice(manager.indexOf('bool HomeTilesNetworkManager::ensureWifiStationStarted() {'));
const startBody = start.slice(0, start.indexOf('\n}\n'));
assert.match(
  startBody,
  /logNetworkHeap\("after-WiFi\.mode"\);\n#if defined\(CONFIG_ESP_WIFI_REMOTE_ENABLED\) && CONFIG_ESP_WIFI_REMOTE_ENABLED\n\s+hometiles_log_coprocessor_version_once\(\);\n#endif/,
);

// Both build paths refuse a P4 image that lost the line again.
const workflow = read('.github/workflows/firmware.yml');
assert.ok(workflow.includes(`grep -a -F -q "ESP-Hosted host %lu.%lu.%lu, C6 firmware" "\${firmware_bin}"`));
const localBuild = read('tools/build-firmware-local.ps1');
assert.ok(localBuild.includes(`Select-String -SimpleMatch 'ESP-Hosted host %lu.%lu.%lu, C6 firmware'`));

console.log('C6 firmware version: logged once per boot, outside Arduino log macros');
