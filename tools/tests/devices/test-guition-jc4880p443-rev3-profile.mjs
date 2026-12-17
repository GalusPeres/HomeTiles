// Guition JC4880P443 ESP32-P4 v3.x support (#168) must be a separate, explicit
// profile. The existing pre-v3 profile, asset name and DSI clock stay unchanged;
// the v3 build selects the DSI PHY clock its HAL accepts (PLL_F20M aborts there).
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { createRequire } from 'node:module';

const require = createRequire(import.meta.url);
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const { getBuildProfile, getReleaseProfile, validateCatalog } = require('../../device-catalog.js');

const pre = getReleaseProfile('guition_jc4880p443_portrait');
assert.deepEqual([pre.buildProfile, pre.siliconVariant, pre.minimumRevision, pre.maximumRevision,
  pre.installer.acceptsLegacyDescriptor], ['guition_jc4880p443_portrait', 'pre_v3', 1, 199, true],
'Existing pre-v3 JC4880 owners must keep their image, asset name and legacy policy.');
const rev3 = getReleaseProfile('guition_jc4880p443_portrait_rev3');
assert.deepEqual([rev3.buildProfile, rev3.metadataDeviceKey, rev3.define, rev3.siliconVariant,
  rev3.minimumRevision, rev3.maximumRevision, rev3.flashSize, rev3.installer.acceptsLegacyDescriptor,
  rev3.installer.explicitMetadataKey],
['guition_jc4880p443_portrait_rev3', 'guition_jc4880p443_portrait', 'DEVICE_GUITION_JC4880P443_PORTRAIT', 'post_v3',
  301, 399, 16777216, false, true]);
assert.equal(getBuildProfile('guition_jc4880p443_portrait_rev3').define, 'DEVICE_GUITION_JC4880P443_PORTRAIT');
assert.match(rev3.installer.label, /\(ESP32-P4 v3\.1 or newer\)/);

const catalog = JSON.parse(read('tools/device-profiles.json'));
const widened = structuredClone(catalog);
widened.profiles.find((p) => p.key === 'guition_jc4880p443_portrait_rev3').minimumRevision = 300;
assert.throws(() => validateCatalog(widened), /unsafe revision range/);

// The same board settings as the pre-v3 build, only the chip variant differs.
const sketch = read('sketch.yaml');
const fqbn = (name) => sketch.match(new RegExp(`^  ${name}:\\n    fqbn: ([^\\n]*)$`, 'm'))?.[1];
assert.match(fqbn('guition_jc4880p443_portrait'), /ChipVariant=prev3$/);
assert.match(fqbn('guition_jc4880p443_portrait_rev3'), /ChipVariant=postv3$/);
assert.equal(fqbn('guition_jc4880p443_portrait_rev3').replace('postv3', 'prev3'), fqbn('guition_jc4880p443_portrait'));
const workflow = read('.github/workflows/firmware.yml');
assert.match(workflow, /profile: guition_jc4880p443_portrait\n            key: guition_jc4880p443_portrait\n            define: DEVICE_GUITION_JC4880P443_PORTRAIT\n            silicon_variant: pre_v3/);
assert.match(workflow, /profile: guition_jc4880p443_portrait_rev3\n            key: guition_jc4880p443_portrait_rev3\n            metadata_key: guition_jc4880p443_portrait\n            define: DEVICE_GUITION_JC4880P443_PORTRAIT\n            silicon_variant: post_v3/);

const metadata = read('src/core/firmware/firmware_metadata.cpp');
const v3Profiles = metadata.slice(metadata.indexOf('#if defined(DEVICE_WAVESHARE_TOUCH_LCD_7B)'),
  metadata.indexOf('#define FW_META_V3_PROFILE 1'));
assert.match(v3Profiles, /defined\(DEVICE_GUITION_JC4880P443_PORTRAIT\)/, 'JC4880 must be a listed v3 profile');

const update = read('src/core/firmware/github_update.cpp');
const selector = update.slice(update.indexOf('bool releaseAssetDeviceKey('), update.indexOf('void logCheckNetworkState('));
assert.match(selector, /#elif defined\(DEVICE_GUITION_JC4880P443_PORTRAIT\)\n  if \(strcmp\(silicon\.variant, "post_v3"\) == 0\) \{\n    key_out = "guition_jc4880p443_portrait_rev3";/,
  'A v3 JC4880 panel must fetch the v3 asset over GitHub OTA.');

const device = read('src/devices/guition_jc4880p443_portrait/device_guition_jc4880p443_portrait.cpp');
assert.match(device, /#if CONFIG_ESP_REV_MIN_FULL >= 300\n(?:  \/\/[^\n]*\n)*  bus_cfg\.phy_clk_src = MIPI_DSI_PHY_PLLREF_CLK_SRC_DEFAULT;\n#else\n(?:  \/\/[^\n]*\n)*  bus_cfg\.phy_clk_src = MIPI_DSI_PHY_PLLREF_CLK_SRC_PLL_F20M;\n#endif/,
  'Each ESP32-P4 generation needs the DSI PHY clock source its HAL accepts.');
assert.equal((device.match(/phy_clk_src =/g) || []).length, 2, 'no other fixed DSI clock in the board');

console.log('Guition JC4880P443 v3 profile contract: PASS');
