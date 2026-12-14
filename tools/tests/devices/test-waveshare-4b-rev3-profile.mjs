// Waveshare LCD-4B / 86 Panel with ESP32-P4 v3.x (#174, v3.2): a separate,
// explicit profile like the other v3 images. The 4B draws through Arduino_GFX,
// whose Arduino_ESP32DSIPanel fixes the MIPI DSI PHY clock to PLL_F20M, which
// v3 silicon rejects; the board's own DSI bring-up picks the clock per chip
// generation. The pre-v3 profile, asset name and clock stay unchanged.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { createRequire } from 'node:module';

const require = createRequire(import.meta.url);
const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => fs.readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');
const { getBuildProfile, getReleaseProfile, validateCatalog } = require('../../device-catalog.js');

const pre = getReleaseProfile('waveshare_4b');
assert.deepEqual([pre.buildProfile, pre.siliconVariant, pre.minimumRevision, pre.maximumRevision,
  pre.installer.acceptsLegacyDescriptor, pre.installer.status], ['waveshare_b4', 'pre_v3', 1, 199, true, 'supported'],
'Existing pre-v3 4B owners must keep their image, asset name and legacy policy.');
const rev3 = getReleaseProfile('waveshare_4b_rev3');
assert.deepEqual([rev3.buildProfile, rev3.metadataDeviceKey, rev3.define, rev3.siliconVariant,
  rev3.minimumRevision, rev3.maximumRevision, rev3.installer.acceptsLegacyDescriptor,
  rev3.installer.explicitMetadataKey, rev3.installer.status],
['waveshare_b4_rev3', 'waveshare_4b', 'DEVICE_WAVESHARE_4B', 'post_v3', 301, 399, false, true,
  'validation-pending']);
assert.equal(getBuildProfile('waveshare_b4_rev3').define, 'DEVICE_WAVESHARE_4B');

const catalog = JSON.parse(read('tools/device-profiles.json'));
const widened = structuredClone(catalog);
widened.profiles.find((p) => p.key === 'waveshare_4b_rev3').minimumRevision = 300;
assert.throws(() => validateCatalog(widened), /unsafe revision range/);

const sketch = read('sketch.yaml');
assert.match(sketch, /^  waveshare_b4:\n    fqbn: [^\n]*ChipVariant=prev3$/m);
assert.match(sketch, /^  waveshare_b4_rev3:\n    fqbn: [^\n]*ChipVariant=postv3$/m);
const workflow = read('.github/workflows/firmware.yml');
assert.match(workflow, /profile: waveshare_b4\n            key: waveshare_4b\n            define: DEVICE_WAVESHARE_4B\n            silicon_variant: pre_v3/);
assert.match(workflow, /profile: waveshare_b4_rev3\n            key: waveshare_4b_rev3\n            metadata_key: waveshare_4b\n            define: DEVICE_WAVESHARE_4B\n            silicon_variant: post_v3/);

const metadata = read('src/core/firmware/firmware_metadata.cpp');
const v3Profiles = metadata.slice(metadata.indexOf('#if defined(DEVICE_WAVESHARE_TOUCH_LCD_7B)'),
  metadata.indexOf('#define FW_META_V3_PROFILE 1'));
assert.match(v3Profiles, /defined\(DEVICE_WAVESHARE_4B\)/, 'The 4B must be a listed v3 profile');

const update = read('src/core/firmware/github_update.cpp');
const selector = update.slice(update.indexOf('bool releaseAssetDeviceKey('), update.indexOf('void logCheckNetworkState('));
assert.match(selector, /#elif defined\(DEVICE_WAVESHARE_4B\)\n  if \(strcmp\(silicon\.variant, "post_v3"\) == 0\) \{\n    key_out = "waveshare_4b_rev3";/,
  'A v3 4B must fetch the v3 asset over GitHub OTA.');

// The clock: PLL_F20M (what Arduino_GFX used) before v3, the v3 default after.
const dsi = read('src/devices/waveshare_4b/dsi_display.cpp');
assert.match(dsi, /#if CONFIG_ESP_REV_MIN_FULL >= 300\n  return MIPI_DSI_PHY_PLLREF_CLK_SRC_DEFAULT;\n#else\n  return MIPI_DSI_PHY_CLK_SRC_DEFAULT;\n#endif/,
  'Each ESP32-P4 generation needs the DSI PHY clock source its HAL accepts.');
assert.match(dsi, /bus_cfg\.phy_clk_src = dsiPhyClockSource\(\);/);
assert.match(read('src/devices/waveshare_4b/panel_probe.cpp'), /bus_cfg\.phy_clk_src = dsiPhyClockSource\(\);/,
  'The panel probe builds its DSI bus with the same clock.');
// The library's panel, which fixes PLL_F20M, is not used any more; drawing is.
const driver = read('src/devices/waveshare_4b/device_waveshare_4b.cpp');
assert.doesNotMatch(driver, /new Arduino_ESP32DSIPanel\(/);
assert.match(driver, /g_gfx = new DeviceWaveshare4B::DsiDisplay\(/);
// Drawing stays the library's: DsiDisplay is an Arduino_DSI_Display that only
// adds the panel bring-up and the hidden UI frame (test-p4-hidden-ui-frame).
assert.match(driver, /^DeviceWaveshare4B::DsiDisplay\* g_gfx = nullptr;$/m, 'Drawing stays Arduino_DSI_Display');
const header = read('src/devices/waveshare_4b/dsi_display.h');
assert.match(header, /class DsiDisplay : public Arduino_DSI_Display \{/);
assert.match(header, /bool begin\(int32_t speed = GFX_NOT_DEFINED\) override;/);
// The pre-v3 bring-up keeps the library's steps: bus, DBI IO, DPI panel, init table.
for (const step of ['esp_lcd_new_dsi_bus(&bus_cfg, &bus)', 'esp_lcd_new_panel_io_dbi(bus, &dbi_cfg, &io)',
  'esp_lcd_new_panel_dpi(bus, &dpi_cfg, &panel_)', 'esp_lcd_panel_io_tx_param(io, op.cmd, op.data, op.data_bytes)',
  'esp_lcd_panel_init(panel_)',
  // Two framebuffers since the hidden UI frame (2026-12-10).
  'esp_lcd_dpi_panel_get_frame_buffer(panel_, 2, &frame_buffer0, &frame_buffer1)',
  // IDF 6 (arduino-esp32 4.0.0) switches DMA2D on at the created panel.
  'esp_lcd_dpi_panel_enable_dma2d(panel_)', 'dpi_cfg.num_fbs = 2;', 'bus_cfg.num_data_lanes = 2;']) {
  assert.ok(dsi.includes(step), `DSI bring-up step missing: ${step}`);
}

const docs = read('docs/index.md');
assert.ok(docs.includes('| Waveshare LCD-4B / 86 Panel (P4 v3.x) |') && docs.includes('id="device-note-24"') &&
  docs.includes('issues/174'), 'The device table names the v3 image');

console.log('Waveshare 4B v3 profile contract: PASS');
