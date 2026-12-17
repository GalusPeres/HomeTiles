// The Waveshare 7-inch and the Elecrow CrowPanel Advanced 10.1 with ESP32-P4
// v3.1 or newer are separate, explicit images like the other boards' v3 ones.
// The pre-v3 image, asset name and DSI clock of both stay as they were.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { createRequire } from 'node:module';

const require = createRequire(import.meta.url);
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const { getBuildProfile, getReleaseProfile, releaseAssetNames, validateCatalog } = require('../../device-catalog.js');

const sketch = read('sketch.yaml');
const workflow = read('.github/workflows/firmware.yml');
const metadata = read('src/core/firmware/firmware_metadata.cpp');
const v3Profiles = metadata.slice(metadata.indexOf('#if defined(DEVICE_WAVESHARE_TOUCH_LCD_7B)'),
  metadata.indexOf('#define FW_META_V3_PROFILE 1'));
const update = read('src/core/firmware/github_update.cpp');
const selector = update.slice(update.indexOf('bool releaseAssetDeviceKey('), update.indexOf('void logCheckNetworkState('));
const docs = read('docs/index.md');

for (const { key, build, define, row } of [
  { key: 'waveshare_touch_lcd_7', build: 'waveshare_7', define: 'DEVICE_WAVESHARE_TOUCH_LCD_7', row: 'Waveshare LCD-7 (P4 v3.x)' },
  { key: 'elecrow_crowpanel_10_1', build: 'elecrow_crowpanel_10_1', define: 'DEVICE_ELECROW_CROWPANEL_10_1',
    row: 'Elecrow CrowPanel Advanced 10.1 (P4 v3.x)' },
]) {
  const pre = getReleaseProfile(key);
  assert.deepEqual([pre.buildProfile, pre.siliconVariant, pre.minimumRevision, pre.maximumRevision, pre.installer.acceptsLegacyDescriptor],
    [build, 'pre_v3', 1, 199, true], `${key}: existing owners keep their image, asset name and legacy policy`);
  const rev3 = getReleaseProfile(key + '_rev3');
  assert.deepEqual([rev3.buildProfile, rev3.metadataDeviceKey, rev3.define, rev3.siliconVariant, rev3.minimumRevision, rev3.maximumRevision,
    rev3.flashSize, rev3.rxVariant, rev3.installer.acceptsLegacyDescriptor, rev3.installer.explicitMetadataKey, rev3.installer.status],
  [build + '_rev3', key, define, 'post_v3', 301, 399, pre.flashSize, pre.rxVariant, false, true, 'validation-pending']);
  assert.equal(getBuildProfile(build + '_rev3').define, define);
  assert.ok(releaseAssetNames('v1.2.3').includes(`hometiles_v1.2.3_${key}_rev3.bin`));

  // A wider revision range would put the wrong image on a panel.
  const widened = JSON.parse(read('tools/device-profiles.json'));
  widened.profiles.find((p) => p.key === key + '_rev3').minimumRevision = 300;
  assert.throws(() => validateCatalog(widened), /unsafe revision range/);

  // The same board options, only the chip variant differs.
  const fqbn = (name) => sketch.match(new RegExp(`^  ${name}:\\n    fqbn: ([^\\n]*)$`, 'm'))[1];
  assert.match(fqbn(build), /ChipVariant=prev3$/);
  assert.equal(fqbn(build + '_rev3'), fqbn(build).replace('ChipVariant=prev3', 'ChipVariant=postv3'));
  assert.ok(workflow.includes(`profile: ${build}_rev3\n            key: ${key}_rev3\n            metadata_key: ${key}\n            define: ${define}\n            silicon_variant: post_v3`));

  assert.ok(v3Profiles.includes(`defined(${define})`), `${define} must be a listed v3 profile`);
  assert.ok(selector.includes(`#elif defined(${define})\n  if (strcmp(silicon.variant, "post_v3") == 0) {\n    key_out = "${key}_rev3";`),
    `a v3 ${key} must fetch the v3 asset over GitHub OTA`);
  assert.ok(docs.includes(`| ${row} |`), 'the device table names the v3 image');
}

// Each ESP32-P4 generation needs the DSI PHY clock source its HAL accepts. The
// 7-inch picks it; the CrowPanel leaves it open like the 7B its driver comes
// from, which runs on v3.2 (#41), and takes the IDF driver's own choice.
assert.match(read('src/devices/waveshare_touch_lcd_7/device_waveshare_touch_lcd_7.cpp'),
  /#if CONFIG_ESP_REV_MIN_FULL >= 300\n(?:  \/\/[^\n]*\n)*  bus_cfg\.phy_clk_src = MIPI_DSI_PHY_PLLREF_CLK_SRC_DEFAULT;\n#else\n(?:  \/\/[^\n]*\n)*  bus_cfg\.phy_clk_src = MIPI_DSI_PHY_PLLREF_CLK_SRC_PLL_F20M;\n#endif/);
const busConfig = (file) => read(file).match(/esp_lcd_dsi_bus_config_t bus_cfg = \{\};\n(?:(?!esp_lcd_new_dsi_bus)[^\n]*\n)*/)[0];
for (const file of ['src/devices/elecrow_crowpanel_10_1/device_elecrow_crowpanel_10_1.cpp',
  'src/devices/waveshare_touch_lcd_7b/device_waveshare_touch_lcd_7b.cpp']) {
  assert.doesNotMatch(busConfig(file), /phy_clk_src/, file);
}
console.log('Waveshare 7-inch and CrowPanel v3 profile contract: PASS');
