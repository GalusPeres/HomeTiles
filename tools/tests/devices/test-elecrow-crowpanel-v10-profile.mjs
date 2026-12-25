// Elecrow CrowPanel Advanced 10.1 board version V1.0 (issue #197). Elecrow
// turned the four SDIO data lines to the ESP32-C6 around with V1.1, so the
// image for V1.1 and newer finds no Wi-Fi on a V1.0. The V1.0 has its own
// folder, a copy of the CrowPanel driver: the copy must stay that driver apart
// from its names, the SDIO pins and the one-line SDIO bus. Every shared list
// that names the CrowPanel names the V1.0 too, and nothing of the CrowPanel
// itself changes.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

import {getBuildProfile, releaseProfiles, releaseAssetNames} from '../../device-catalog.js';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = file => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const walk = dir => fs.readdirSync(path.join(root, dir), {withFileTypes: true}).flatMap(entry =>
  entry.isDirectory() ? walk(`${dir}/${entry.name}`) : [`${dir}/${entry.name}`]);

const BASE = 'DEVICE_ELECROW_CROWPANEL_10_1';
const V10 = 'DEVICE_ELECROW_CROWPANEL_10_1_V10';
const baseDir = 'src/devices/elecrow_crowpanel_10_1';
const v10Dir = 'src/devices/elecrow_crowpanel_10_1_v10';

// ---- The driver is the CrowPanel driver ----------------------------------------
// Names, the define and comments aside, every line but the SDIO pins is the same.
const code = text => text
  .replace(/\/\/[^\n]*/g, '')
  .replace(/elecrow_crowpanel_10_1(_v10)?/g, 'crowpanel')
  .replace(/ELECROW_CROWPANEL_10_1(_V10)?/g, 'CROWPANEL')
  .replace(/ElecrowCrowPanel10(V10)?/g, 'CrowPanel')
  .replace(/ELECROW-CROWPANEL-10\.1(-V1\.0)?-/g, 'CROWPANEL-')
  .replace(/Elecrow CrowPanel( Advanced)? 10\.1( V1\.0)?/g, 'CrowPanel')
  .split('\n').map(line => line.trimEnd()).filter(Boolean).join('\n');
const sources = dir => walk(dir).filter(file => /\.(cpp|c|h)$/.test(file)).map(file => file.slice(dir.length + 1));
const sdio = 'elecrow_crowpanel_10_1_v10_sdio.cpp';
const inV10 = file => file.replace('device_elecrow_crowpanel_10_1.', 'device_elecrow_crowpanel_10_1_v10.');
assert.deepEqual(sources(v10Dir).sort(), [...sources(baseDir).map(inV10), sdio].sort(),
  'the same files, and one more for the SDIO bus');
const PINS = 'WiFi.setPins(18, 19, 17, 16, 15, 14, 32);';
const V10_PINS = 'WiFi.setPins(18, 19, 14, 15, 16, 17, 32);';
for (const file of sources(baseDir)) {
  let base = code(read(`${baseDir}/${file}`));
  if (file.startsWith('device_') && file.endsWith('.cpp')) {
    assert.equal(base.split(PINS).length, 2, 'V1.1 and newer keep their SDIO pins');
    base = base.replace(PINS, V10_PINS);
  }
  assert.equal(code(read(`${v10Dir}/${inV10(file)}`)), base, `${inV10(file)} is the CrowPanel file apart from its names`);
}
// The names themselves: no file of the copy still belongs to the CrowPanel.
for (const file of sources(v10Dir)) {
  assert.doesNotMatch(read(`${v10Dir}/${file}`),
    /DEVICE_ELECROW_CROWPANEL_10_1(?!_V10)|DeviceElecrowCrowPanel10(?!V10)|elecrow_crowpanel_10_1(?!_v10)/, file);
}

// ---- One SDIO data line at 40 MHz (Elecrow's V1.0 projects) -----------------------
const wrapper = read(`${v10Dir}/${sdio}`);
assert.match(wrapper, new RegExp(`#if defined\\(${V10}\\)\\n`));
assert.match(wrapper, /__wrap_esp_hosted_get_default_sdio_config[\s\S]*config\.clock_freq_khz = 40000;[\s\S]*config\.bus_width = 1;/);
const flag = '-Wl,--wrap=esp_hosted_get_default_sdio_config';
assert.equal(getBuildProfile('elecrow_crowpanel_10_1_v10').elfFlags, flag);
for (const name of ['elecrow_crowpanel_10_1', 'elecrow_crowpanel_10_1_rev3']) {
  assert.equal(getBuildProfile(name).elfFlags, '', `${name} keeps its four data lines`);
}
const workflow = read('.github/workflows/firmware.yml');
assert.match(workflow, /elif \[ "\$\{profile\}" = "elecrow_crowpanel_10_1_v10" \]; then\n[^\n]*\n\s+elf_flags="-Wl,--wrap=esp_hosted_get_default_sdio_config"\n/);
assert.match(workflow, /\|\| \[ "\$\{profile\}" = "elecrow_crowpanel_10_1_v10" \] \|\|[^\n]*then\n\s+grep -F -q "__wrap_esp_hosted_get_default_sdio_config"/);
const localBuild = read('tools/build-firmware-local.ps1');
assert.match(localBuild, /\$Profile -eq 'elecrow_crowpanel_10_1_v10' -and -not \$hasJc8012SdioWrapper/);
assert.match(localBuild, /-and \$Profile -ne 'elecrow_crowpanel_10_1_v10' -and [^\n]*\$hasJc8012SdioWrapper/);

// ---- Identity, catalog and build profile -----------------------------------------
const header = read(`${v10Dir}/profile.h`) + read(`${v10Dir}/device_elecrow_crowpanel_10_1_v10.h`);
assert.match(header, /"elecrow_crowpanel_10_1_v10",\s*"Elecrow CrowPanel 10\.1 V1\.0",/);
const profile = getBuildProfile('elecrow_crowpanel_10_1_v10');
const base = getBuildProfile('elecrow_crowpanel_10_1');
assert.deepEqual([profile.key, profile.metadataDeviceKey, profile.define],
  ['elecrow_crowpanel_10_1_v10', 'elecrow_crowpanel_10_1_v10', V10], 'an image of its own: neither takes the other\'s update');
for (const field of ['chipFamily', 'flashSize', 'siliconVariant', 'minimumRevision', 'maximumRevision', 'rxVariant', 'publish']) {
  assert.equal(profile[field], base[field], field);
}
assert.equal(profile.installer.status, 'supported', 'an owner confirmed it (#197, 2026-12-24)');
assert.match(profile.installer.hardwareCheck, /ESP32 P4-Advance HMI Display 10\.1 V1\.0/, 'the print on the board tells the versions apart');
assert.match(base.installer.hardwareCheck, /board version V1\.2/);
assert.ok(releaseAssetNames('v1.2.3').includes('hometiles_v1.2.3_elecrow_crowpanel_10_1_v10.bin'));
assert.ok(releaseProfiles.every(other => other === profile || other.define !== V10));
const sketch = read('sketch.yaml');
const fqbn = name => sketch.match(new RegExp(`\\n  ${name}:\\n    fqbn: (\\S+)`))?.[1];
assert.equal(fqbn('elecrow_crowpanel_10_1_v10'), fqbn('elecrow_crowpanel_10_1'), 'the same board settings');
const metadata = read('src/core/firmware/firmware_metadata.cpp');
assert.match(metadata, /#elif defined\(DEVICE_ELECROW_CROWPANEL_10_1_V10\)\n#define FW_META_TARGET_DEVICE_KEY "elecrow_crowpanel_10_1_v10"\n#define FW_META_TARGET_DISPLAY_NAME "Elecrow CrowPanel 10\.1 V1\.0"/);
// The descriptor in every image holds a name of 31 characters; the full
// "Elecrow CrowPanel Advanced 10.1 V1.0" did not compile.
const nameSize = Number(/kDisplayNameMaxLen = (\d+);/.exec(read('src/core/firmware/firmware_metadata.h'))[1]);
const names = [...metadata.matchAll(/#define FW_META_TARGET_DISPLAY_NAME "([^"]*)"/g)].map(match => match[1]);
assert.ok(names.length >= 25, `only ${names.length} board names found`);
for (const name of names) assert.ok(Buffer.byteLength(name) < nameSize, `${name} fits the firmware descriptor`);
assert.match(read('src/web/setup/web_config.cpp'), /return "CrowPanel_10_1_V1_0_Config";/);

// ---- Every shared list that names the CrowPanel names the V1.0 --------------------
// Only the two places that deal with ESP32-P4 v3 silicon leave it out: the V1.0
// was built with the earlier chip only.
const V3_ONLY = {'src/core/firmware/firmware_metadata.cpp': 1, 'src/core/firmware/github_update.cpp': 1};
const count = (text, define) => (text.match(new RegExp(`\\b${define}\\b`, 'g')) ?? []).length;
const shared = ['HomeTiles.ino', ...walk('src').filter(file => /\.(cpp|c|h)$/.test(file) &&
  !file.startsWith(`${baseDir}/`) && !file.startsWith(`${v10Dir}/`))]
  .filter(file => count(read(file), BASE) + count(read(file), V10) > 0);
assert.ok(shared.length >= 12, `only ${shared.length} shared files name the CrowPanel`);
for (const file of shared) {
  const text = read(file);
  assert.equal(count(text, V10), count(text, BASE) - (V3_ONLY[file] ?? 0), `${file} names the V1.0 wherever it names the CrowPanel`);
}
console.log('CrowPanel 10.1 V1.0: the CrowPanel driver apart from its names, D0-D3 14/15/16/17 on one data line, own identity, listed wherever the CrowPanel is');
