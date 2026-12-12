// Issue #181: the Guition JC1060P470C V3 (ESP32-P4 v3.x) lost the C6's answers
// at the core's 40 MHz SDIO clock and restarted in a loop during setup. It now
// runs at 10 MHz like EspControl's and the ESP32-P4 Launcher's V3 builds (20 MHz
// streaks the New Panel's picture). Only that build: the V1 and V2 keep theirs.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { getBuildProfile } from '../../device-catalog.js';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

const wrapper = read('src/devices/guition_jc1060p470c_v3/guition_jc1060p470c_v3_sdio.cpp');
assert.match(wrapper, /#if defined\(DEVICE_GUITION_JC1060P470C_V3\) && CONFIG_ESP_REV_MIN_FULL >= 300/);
assert.match(wrapper, /__wrap_esp_hosted_get_default_sdio_config[\s\S]*config\.clock_freq_khz = 10000;/);
assert.doesNotMatch(wrapper, /bus_width/, 'the bus width stays the core default');
assert.doesNotMatch(wrapper, /esp_hosted_get_coprocessor_fwversion|esp_rom_software_reset_system/,
  'only the clock: the reporter log shows no version query timeout');

// The V1 and V2 folders never take a wrapper; only the V3 build links it.
for (const folder of ['guition_jc1060p470c', 'guition_jc1060p470c_v2']) {
  for (const file of fs.readdirSync(path.join(root, 'src/devices', folder))) {
    if (!/\.(c|cpp|h)$/.test(file)) continue;
    assert.doesNotMatch(read(`src/devices/${folder}/${file}`), /__wrap_esp_hosted_get_default_sdio_config/,
      `${folder}/${file} keeps the 40 MHz transport`);
  }
}
const flag = '-Wl,--wrap=esp_hosted_get_default_sdio_config';
assert.equal(getBuildProfile('guition_jc1060p470c_v3').elfFlags, flag);
assert.equal(getBuildProfile('guition_jc1060p470c').elfFlags, '', 'the V1 keeps 40 MHz');
assert.equal(getBuildProfile('guition_jc1060p470c_v2').elfFlags, '', 'the V2 keeps 40 MHz');

// The release workflow and the local build link and check the same.
const workflow = read('.github/workflows/firmware.yml');
assert.match(workflow, /elif \[ "\$\{profile\}" = "guition_jc1060p470c_v3" \]; then\n[^\n]*\n\s+elf_flags="-Wl,--wrap=esp_hosted_get_default_sdio_config"\n/);
assert.match(workflow, /\|\| \[ "\$\{profile\}" = "guition_jc1060p470c_v3" \]; then\n\s+grep -F -q "__wrap_esp_hosted_get_default_sdio_config"/);
const localBuild = read('tools/build-firmware-local.ps1');
assert.match(localBuild, /\$Profile -eq 'guition_jc1060p470c_v3' -and -not \$hasJc8012SdioWrapper/);
assert.match(localBuild, /-and \$Profile -ne 'guition_jc1060p470c_v3' -and \$hasJc8012SdioWrapper/);

console.log('Guition JC1060P470C V3: SDIO 10 MHz, only this build');
