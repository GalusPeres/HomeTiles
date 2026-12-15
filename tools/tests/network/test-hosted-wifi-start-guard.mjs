// Issue #181 (JC1060P470C V3 boot loop): ESP-IDF's wifi_start() gave up when
// the C6's MAC answer was lost, the lwIP interface was never added, and
// WIFI_EVENT_STA_CONNECTED still brought it up. The first received ARP frame
// then jumped to its NULL input function in wlanif_input(). Every P4 build
// wraps esp_netif_action_connected() to finish or refuse that start.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (relativePath) =>
  fs.readFileSync(path.join(root, relativePath), 'utf8').replaceAll('\r\n', '\n');

const guard = read('src/network/hosted_wifi_start_guard.cpp');
const code = guard.replace(/\/\/[^\n]*/g, '');

// P4 (ESP-Hosted) only; the S3 links native Wi-Fi without the wrapper.
assert.match(code, /#if defined\(CONFIG_ESP_HOSTED_ENABLED\) && CONFIG_ESP_HOSTED_ENABLED/);
assert.match(code, /extern "C" void __wrap_esp_netif_action_connected\(void\* esp_netif,/);
assert.match(code, /extern "C" void __real_esp_netif_action_connected\(void\* esp_netif,/);

// "Never started" = the lwIP interface has no input function (netif_add sets it).
assert.match(code, /esp_netif_get_netif_impl\(netif\)/);
assert.match(code, /return lwip != nullptr && lwip->input != nullptr;/);
assert.match(code, /base == WIFI_EVENT &&\s+event_id == WIFI_EVENT_STA_CONNECTED && !stationInterfaceAdded\(netif\)/);

// Finish what wifi_start() skipped: MAC first, then the start that adds lwIP.
const body = code.slice(code.indexOf('__wrap_esp_netif_action_connected(void* esp_netif,\n                                                  esp_event_base_t base,\n                                                  int32_t event_id,\n                                                  void* data) {'));
const getMac = body.indexOf('esp_wifi_get_mac(WIFI_IF_STA, mac)');
const setMac = body.indexOf('esp_netif_set_mac(netif, mac)');
const start = body.indexOf('esp_netif_action_start(netif, base, WIFI_EVENT_STA_START, nullptr)');
const recheck = body.indexOf('if (!stationInterfaceAdded(netif)) {');
const disconnect = body.indexOf('esp_wifi_disconnect();');
const refuse = body.indexOf('return;', disconnect);
const real = body.indexOf('__real_esp_netif_action_connected(esp_netif, base, event_id, data);');
assert.ok(getMac > 0 && getMac < setMac && setMac < start && start < recheck, 'MAC, start, check');
assert.ok(recheck < disconnect && disconnect < refuse && refuse < real, 'without a MAC: down and reconnect');

// Both build paths link the wrapper into every P4 image and check the map;
// the native Wi-Fi S3 and S31 have no ESP-Hosted start to guard.
const workflow = read('.github/workflows/firmware.yml');
assert.match(workflow, /if \[ "\$\{\{ matrix\.rx_variant \}\}" = "native-s3" \]; then\n\s+elf_flags="\$\{elf_flags\} -Wl,-T,[^\n]+\n(?:[^\n]*\n)*?\s+elif \[ "\$\{\{ matrix\.rx_variant \}\}" != "native-s31" \]; then\n(?:\s+#[^\n]*\n)+\s+elf_flags="\$\{elf_flags\} -Wl,--wrap=esp_netif_action_connected"\n/);
assert.match(workflow, /grep -F -q "__wrap_esp_netif_action_connected" "\$\{firmware_map\}"/);
const localBuild = read('tools/build-firmware-local.ps1');
assert.match(localBuild, /\} elseif \(-not \$isNativeWifi\) \{\n(?:\s+#[^\n]*\n)+\s+\$elfFlags = \("\$elfFlags -Wl,--wrap=esp_netif_action_connected"\)\.Trim\(\)\n/);
assert.match(localBuild, /Contains\('__wrap_esp_netif_action_connected'\)/);

console.log('Wi-Fi start guard: a station that never started is finished or kept down');
