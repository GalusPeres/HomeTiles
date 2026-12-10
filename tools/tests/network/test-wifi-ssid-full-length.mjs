// A 32-byte SSID, the longest Wi-Fi allows, was saved as 31 bytes:
// the panel then searched for a network that does not exist (reason 201,
// NO_AP_FOUND) and the entry showed "Could not connect. Check the password."
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

const kMaxSsidBytes = 32;
const config = read('src/core/config/config_manager.h');
const ssid_max = Number(config.match(/#define CONFIG_WIFI_SSID_MAX\s+(\d+)/)?.[1]);
assert.ok(ssid_max >= kMaxSsidBytes + 1, 'the stored SSID holds 32 bytes and the terminator');
assert.match(config, /char wifi_ssid\[CONFIG_WIFI_SSID_MAX\];/);

const settings = read('src/ui/tabs/settings/tab_settings.cpp');
assert.match(settings, /strncpy\(cfg\.wifi_ssid, ssid, CONFIG_WIFI_SSID_MAX - 1\);/,
  'the panel saves as many bytes as the buffer holds');
const connect_ssid = Number(settings.match(/static char g_connect_ssid\[(\d+)\]/)?.[1]);
assert.ok(connect_ssid >= kMaxSsidBytes + 1, 'the name the entry waits for is not cut either');
const scan_ssid = Number(settings.match(/struct WifiScanEntry \{ char ssid\[(\d+)\];/)?.[1]);
assert.ok(scan_ssid >= kMaxSsidBytes + 1, 'a found network keeps its whole name');

const entry = read('src/ui/tabs/settings/settings_entry.cpp');
for (const match of entry.matchAll(/settings_network_name, false, (\d+)\)/g)) {
  assert.ok(Number(match[1]) <= ssid_max - 1, 'the name field accepts no more than is saved');
}

assert.match(read('src/web/setup/web_config.cpp'), /strncpy\(cfg\.wifi_ssid, ssid\.c_str\(\), CONFIG_WIFI_SSID_MAX - 1\);/);

console.log('wifi ssid full length: ok');
