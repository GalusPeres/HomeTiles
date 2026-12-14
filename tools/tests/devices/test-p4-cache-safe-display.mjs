// P4 panels flashed blue during flash writes when the DSI DMA interrupt was
// masked while the cache was off. ESP-IDF 6.1.1 of arduino-esp32 4.0.0 builds
// the DSI display and DW-GDMA interrupts cache-safe itself; the CSI camera
// receiver, which shares the DW-GDMA interrupt, still needs rebuilt objects
// (tools/esp-idf-4.0.0-p4-camera-cache-safe). Every interrupt callback the
// cache-safe drivers call must be in IRAM.
import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';

import {readRepoFile, repoRoot} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n?/g, '\n');
const fixDir = 'tools/esp-idf-4.0.0-p4-camera-cache-safe';
const readme = read(`${fixDir}/README.md`);
const objects = {
  'dw_gdma.c.obj': 'libesp_driver_dma.a',
  'esp_cam_ctlr_csi.c.obj': 'libesp_driver_cam.a',
};

for (const variant of ['esp32p4-libs', 'esp32p4_es-libs']) {
  for (const name of Object.keys(objects)) {
    const file = path.join(repoRoot, fixDir, variant, name);
    assert.ok(fs.existsSync(file), `${variant}/${name} is missing`);
    const bytes = fs.readFileSync(file);
    const sha = crypto.createHash('sha256').update(bytes).digest('hex');
    assert.ok(readme.includes(`\`${variant}/${name}\`: \`${sha}\``), `${variant}/${name} hash is not documented`);
  }
  // Only the cache-safe CSI build checks the camera callbacks for IRAM.
  const csi = fs.readFileSync(path.join(repoRoot, fixDir, variant, 'esp_cam_ctlr_csi.c.obj'));
  assert.ok(csi.includes(Buffer.from('on_trans_finished callback not in IRAM')), `${variant} CSI is not cache-safe`);
}
assert.match(read(`${fixDir}/dw_gdma-config-transfer-iram.patch`),
  /\+IRAM_ATTR esp_err_t dw_gdma_channel_config_transfer\(/);
assert.match(readme, /CONFIG_LCD_DSI_ISR_CACHE_SAFE/, 'the README says why the display object is gone');

// Local builds and CI inject every object into its archive and verify it.
const apply = read('tools/apply-p4-camera-cache-safe-local.ps1');
for (const [name, archive] of Object.entries(objects)) {
  assert.match(apply, new RegExp(`'${name.replace(/\./g, '\\.')}'\\s*=\\s*'${archive.replace(/\./g, '\\.')}'`), name);
}
assert.match(apply, /foreach \(\$variant in @\('esp32p4-libs', 'esp32p4_es-libs'\)\)/);
const build = read('tools/build-firmware-local.ps1');
assert.match(build, /if \(-not \$isNativeWifi\) \{\n    & \(Join-Path \$PSScriptRoot 'apply-esp-hosted-fixes-local\.ps1'\)[\s\S]*?& \(Join-Path \$PSScriptRoot 'apply-p4-camera-cache-safe-local\.ps1'\)\n\}/);
assert.match(build, /if \(\$firmwareMapText\.Contains\('esp_cam_ctlr_csi\.c\.obj'\)\) \{\n\s+\$cacheSafeCameraMarker = \$firmwareStrings \|\n\s+Select-String -SimpleMatch 'on_trans_finished callback not in IRAM'/);
const workflow = read('.github/workflows/firmware.yml');
assert.match(workflow, /- name: Apply cache-safe P4 camera objects\n        if: \$\{\{ !startsWith\(matrix\.rx_variant, 'native-'\) && !inputs\.repair_s3_release/);
assert.match(workflow, /for pair in dw_gdma\.c\.obj:libesp_driver_dma\.a esp_cam_ctlr_csi\.c\.obj:libesp_driver_cam\.a; do/);
assert.match(workflow, /grep -a -F -q "on_trans_finished callback not in IRAM" "\$\{firmware_bin\}"/);

// With the cache off these callbacks run from IRAM: every P4 board's DPI
// callbacks and the CSI callbacks of the built-in camera.
const devicesDir = path.join(repoRoot, 'src/devices');
let boards = 0;
for (const dir of fs.readdirSync(devicesDir)) {
  const folder = path.join(devicesDir, dir);
  if (!fs.statSync(folder).isDirectory()) continue;
  for (const file of fs.readdirSync(folder).filter(name => name.endsWith('.cpp'))) {
    const source = fs.readFileSync(path.join(folder, file), 'utf8');
    if (!source.includes('esp_lcd_dpi_panel_register_event_callbacks(')) continue;
    ++boards;
    // Every DPI callback the file registers (the Tab5 only on_refresh_done for
    // its camera full screen, on M5GFX's panel).
    const callbacks = [...source.matchAll(/\bcbs\.on_(?:color_trans_done|refresh_done) = (\w+);/g)].map(m => m[1]);
    assert.ok(callbacks.length > 0, `${dir}/${file} registers no named DPI callback`);
    for (const callback of callbacks) {
      assert.match(source, new RegExp(`bool IRAM_ATTR ${callback}\\(`), `${dir}/${file} ${callback}`);
    }
  }
}
assert.ok(boards >= 10, `expected the shared P4 DSI boards, found ${boards}`);
const camera = read('src/video/local_camera/local_camera.cpp');
assert.match(camera, /IRAM_ATTR bool onGetNewTransaction\(/);
assert.match(camera, /IRAM_ATTR bool onTransactionFinished\(/);

console.log(`P4 cache-safe camera: objects, local + CI injection, ${boards} board drivers and camera callbacks pass.`);
