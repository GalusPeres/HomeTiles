// Arduino-ESP32 3.3.7 ships ESP-IDF 5.5.2 with the non-default
// CONFIG_LCD_RGB_RESTART_IN_VSYNC=y: the driver restarts the RGB GDMA on every
// VSYNC and only the =n branch resyncs the bounce-buffer index. A lost DMA EOF
// (flash cache off during Wi-Fi PHY init or a flash write) left S3 RGB panels
// permanently wrapped, and the always-restart variant left the Waveshare 7"
// GT911 touch unresponsive (IDFGH-18263). The checked-in object is rebuilt from
// the stock driver with the ESP-IDF/vendor default =n, where the VSYNC ISR
// restarts only after a lost EOF and recovers the index. It must ship and be
// injected by the local builds and CI. The 7-inch profile masks the interrupt
// in normal operation (touch) and enables it for a single VSYNC when the
// one-shot resync requests a restart.
import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';

import {readRepoFile, repoRoot} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n?/g, '\n');
const fixDir = 'tools/esp-idf-3.3.7-s3-lcd-resync';
const objectName = 'esp_lcd_panel_rgb.c.obj';
const readme = read(`${fixDir}/README.md`);

const objectPath = path.join(repoRoot, fixDir, 'esp32s3-libs', objectName);
assert.ok(fs.existsSync(objectPath), `${fixDir}/esp32s3-libs/${objectName} is missing`);
const sha = crypto.createHash('sha256').update(fs.readFileSync(objectPath)).digest('hex');
assert.ok(readme.includes(`| esp32s3-libs | ${objectName} | \`${sha}\` |`),
          'the resync object hash is not documented in the README');

// The object uses the stock driver's lost-EOF recovery, not the =y patch.
assert.match(readme, /CONFIG_LCD_RGB_RESTART_IN_VSYNC=0/,
              'the README must document the vendor/default restart policy');
assert.match(readme, /ESP-IDF and vendor\s+default/,
              'the README must name the default as the vendor configuration');
assert.match(readme, /not applied to the\s+checked-in object/,
              'the README must state that the =y patch is only a reference');
assert.match(readme, /bounce_pos_px = 0/,
              'the README must document the restart bounce-position reset');
assert.match(readme, /one-buffer lag/,
              'the README must explain the accumulated one-buffer shift');

// The upstream =y patch stays checked in as a reference for other builds.
const patch = read(`${fixDir}/idfgh-18263-resync-bounce-buffer-index.patch`);
assert.match(patch, /bb_eof_count = 0;/, 'the patch must reset the bounce-buffer index');
assert.match(patch, /#endif \/\/ CONFIG_LCD_RGB_RESTART_IN_VSYNC/,
             'the bounded resync must replace the branch-only reset');

// Local Linux and Windows builds inject the object and verify the member.
const shell = read('tools/apply-s3-lcd-resync-local.sh');
assert.match(shell, /OBJECT_NAME="esp_lcd_panel_rgb\.c\.obj"/);
assert.match(shell, /ARCHIVE_NAME="libesp_lcd\.a"/);
assert.match(shell, /hometiles-stock-backup/);
assert.match(shell, /sha256sum/);
const powershell = read('tools/build-firmware-local.ps1');
assert.match(powershell,
              /else \{\n    # S3 RGB panels keep their frame alignment[\s\S]*?apply-s3-lcd-resync-local\.ps1/);
// The Windows injection itself lives in the apply script the build calls.
const applyPs1 = read('tools/apply-s3-lcd-resync-local.ps1');
assert.match(applyPs1, /\$objectName = 'esp_lcd_panel_rgb\.c\.obj'/);
assert.match(applyPs1, /esp32s3-libs\\\$coreVersion\\lib\\libesp_lcd\.a/);
assert.match(applyPs1, /Get-FileHash -Algorithm SHA256/);
const linuxBuild = read('tools/build-firmware-local.sh');
assert.match(linuxBuild,
              /if \[\[ "\$CHIP_FAMILY" == "ESP32-S3" \]\]; then\s*\n\s*"\$SCRIPT_DIR\/apply-s3-lcd-resync-local\.sh"/,
              'the Linux local build injects the resync object for S3 profiles');

// CI injects the object for every S3 build before compiling by FQBN.
const workflow = read('.github/workflows/firmware.yml');
assert.match(workflow,
             /- name: Apply S3 RGB bounce-buffer resync object\n        if: matrix\.rx_variant == 'native-s3'/);
assert.match(workflow,
             /object_name="esp_lcd_panel_rgb\.c\.obj"[\s\S]*?archive="\$\{lib_dir\}\/libesp_lcd\.a"/);
assert.match(workflow, /cmp "\$object_name" "\$fixed_object"/);

// The Waveshare 7-inch profile keeps the VSYNC interrupt enabled and relies
// on the =n object's lost-EOF recovery: it must not mask the interrupt or
// call the restart API itself.
const device = read('src/devices/waveshare_s3_touch_lcd_7/device_waveshare_s3_touch_lcd_7.cpp')
  .replace(/\/\/[^\n]*/g, '');
assert.doesNotMatch(device, /lcd_ll_enable_interrupt/,
             'the profile must not mask or toggle the VSYNC interrupt');
assert.doesNotMatch(device, /esp_lcd_rgb_panel_restart/,
             'the =n driver object recovers on its own; no host-side restart');

console.log('S3 RGB bounce-buffer resync: object, local + CI injection and profile pass.');
