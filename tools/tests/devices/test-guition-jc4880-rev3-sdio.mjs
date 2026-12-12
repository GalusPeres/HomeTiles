// Issue #168: the Guition JC4880P443 with an ESP32-P4 v3.x froze when Wi-Fi
// connected and restarted in a loop at the core's 40 MHz SDIO clock.
// EspControl and Tessera run it at 20 MHz; this build does too. Only that
// build: the board before v3.0 shares the define, every other board keeps its
// transport.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { getBuildProfile, releaseProfiles } from '../../device-catalog.js';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

const wrapper = read('src/devices/guition_jc4880p443_portrait/guition_jc4880_sdio.cpp');
assert.match(wrapper, /#if defined\(DEVICE_GUITION_JC4880P443_PORTRAIT\) && CONFIG_ESP_REV_MIN_FULL >= 300/);
assert.match(wrapper, /__wrap_esp_hosted_get_default_sdio_config[\s\S]*config\.clock_freq_khz = 20000;/);
assert.doesNotMatch(wrapper, /bus_width/, 'the bus width stays the core default');
assert.doesNotMatch(wrapper, /esp_hosted_get_coprocessor_fwversion|esp_rom_software_reset_system/,
  'only the clock: the C6 on this board answers its version query (Tessera #336)');

// Linker flags: only the JC4880 rev3 build links the wrapper.
const flag = '-Wl,--wrap=esp_hosted_get_default_sdio_config';
assert.equal(getBuildProfile('guition_jc4880p443_portrait_rev3').elfFlags, flag);
assert.equal(getBuildProfile('guition_jc4880p443_portrait').elfFlags, '', 'the JC4880 before v3.0 keeps 40 MHz');
const withWrapper = releaseProfiles.filter((profile) => profile.elfFlags.includes('esp_hosted_get_default_sdio_config'))
  .map((profile) => profile.key).sort();
assert.deepEqual(withWrapper, ['guition_jc1060p470c_v3', 'guition_jc4880p443_portrait_rev3', 'guition_jc8012p4a1',
  'waveshare_touch_lcd_7b_rev3']);

// The release workflow and the local build link and check the same.
const workflow = read('.github/workflows/firmware.yml');
assert.match(workflow, /elif \[ "\$\{profile\}" = "guition_jc4880p443_portrait_rev3" \]; then\n[^\n]*\n\s+elf_flags="-Wl,--wrap=esp_hosted_get_default_sdio_config"\n/);
assert.match(workflow, /\|\| \[ "\$\{profile\}" = "guition_jc4880p443_portrait_rev3" \] \|\| \[ "\$\{profile\}" = "guition_jc1060p470c_v3" \]; then\n\s+grep -F -q "__wrap_esp_hosted_get_default_sdio_config"/);
const localBuild = read('tools/build-firmware-local.ps1');
assert.match(localBuild, /\$Profile -eq 'guition_jc4880p443_portrait_rev3' -and -not \$hasJc8012SdioWrapper/);
assert.match(localBuild, /-and \$Profile -ne 'guition_jc4880p443_portrait_rev3' -and [^\n]*\$hasJc8012SdioWrapper/);

console.log('Guition JC4880P443 rev3: SDIO 20 MHz, only this build');
