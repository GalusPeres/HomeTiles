// Every ESP32-P4 build links LVGL's text and pixel fill code into internal
// RAM (b840-b844 measured on the Guition V2; user 2026-12-14: every existing
// device gets it, not only the V2). Chips before revision 3 name the region
// sram_low, revision 3 sram_seg, so there are two scripts with one list; the
// local build and the release workflow must pass the right one for every P4
// and none for the S3 (own list) or the S31.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import path from 'node:path';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (file) => readFileSync(path.join(root, file), 'utf8').replace(/\r\n/g, '\n');

const sections = (text) => text.slice(text.indexOf('SECTIONS'));
const early = sections(read('tools/p4-lvgl-iram/lvgl-iram.ld'));
const rev3 = sections(read('tools/p4-lvgl-iram/lvgl-iram-rev3.ld'));
assert.match(early, /\} > sram_low\n\}\nINSERT AFTER \.iram0\.text;\n/);
assert.match(rev3, /\} > sram_seg\n\}\nINSERT AFTER \.iram0\.text;/);
assert.equal(rev3.replace('> sram_seg', '> sram_low'), early, 'both scripts hold the same list and guard');
// A region the chip does not have is no link error: the code lands at address
// 0 (Tab5 b847, whose FQBN carries no ChipVariant). Both scripts refuse that,
// and the local build reads the silicon from the device profile like the
// TFLM library choice does.
for (const text of [early, rev3]) {
  assert.match(text, /ASSERT\(_hometiles_lvgl_iram_start >= 0x4FF00000 && _hometiles_lvgl_iram_end > _hometiles_lvgl_iram_start,/);
}
// What is in the list: tools/tests/build/test-lvgl-iram-lists.mjs.
assert.ok((early.match(/\.text\.\w+ \.text\.\w+\.\*/g) ?? []).length >= 100, 'the list is not empty');

const local = read('tools/build-firmware-local.ps1');
assert.doesNotMatch(local, /ChipVariant=prev3'\) \{ 'lvgl-iram/, 'not chosen from the FQBN');
assert.match(local,
  /\} elseif \(-not \$isNativeWifi\) \{[\s\S]*?\$iramName = if \(\$buildProfile\.siliconVariant -eq 'pre_v3'\) \{ 'lvgl-iram\.ld' \} else \{ 'lvgl-iram-rev3\.ld' \}\n\s+\$iramScript = \(Join-Path \$PSScriptRoot "p4-lvgl-iram\\\$iramName"\)\.Replace\('\\', '\/'\)\n\s+\$elfFlags = "\$elfFlags -Wl,-T,\$iramScript"\n\}/,
  'the local build links it for every P4');

const workflow = read('.github/workflows/firmware.yml');
assert.match(workflow,
  /elif \[ "\$\{\{ matrix\.rx_variant \}\}" != "native-s31" \]; then\n[\s\S]*?iram_script="lvgl-iram-rev3\.ld"\n\s+if \[ "\$\{\{ matrix\.silicon_variant \}\}" = "pre_v3" \]; then\n\s+iram_script="lvgl-iram\.ld"\n\s+fi\n\s+elf_flags="\$\{elf_flags\} -Wl,-T,\$\{GITHUB_WORKSPACE\}\/tools\/p4-lvgl-iram\/\$\{iram_script\}"\n\s+fi\n/,
  'the release workflow links it for every P4');

// Every P4 job checks in its link map that the section is there.
assert.match(workflow, /grep -F -q "\.iram0\.hometiles_lvgl" "\$\{firmware_map\}"/, 'CI checks the map of every P4');
// The cache-safe CSI check applies only where CSI is linked: the Guition
// JC1060P470C has no camera (CI run 49374398106 failed it on that board).
assert.match(workflow, /if grep -F -q "esp_cam_ctlr_csi\.c\.obj" "\$\{firmware_map\}"; then\n\s+grep -a -F -q "on_trans_finished callback not in IRAM"/);
assert.doesNotMatch(read('src/video/local_camera/camera_select.h'), /defined\(DEVICE_GUITION_JC1060P470C\)/, 'the JC1060P470C V1 has no camera');

// Every P4 job names its silicon, so none falls into the wrong script.
const jobs = workflow.split(/\n\s+- label: /).slice(1);
assert.ok(jobs.length >= 20, 'the build matrix was found');
for (const job of jobs) {
  const key = (job.match(/profile: (\S+)/) ?? [])[1];
  const rx = (job.match(/rx_variant: (\S+)/) ?? [])[1] ?? '';
  if (rx.startsWith('native-')) continue;
  assert.match(job, /silicon_variant: (pre_v3|post_v3)\n/, `${key} names its P4 silicon`);
}

console.log('p4 lvgl iram: ok');
