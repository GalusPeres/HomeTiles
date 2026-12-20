// FatFs of arduino-esp32 4.0.0 read neither exFAT (every microSD card from
// 64 GB on) nor GPT: a FAT32 card partitioned with GPT was "not detected"
// until it was formatted again with MBR (Discussion #193).
// tools/arduino-core-fatfs-exfat.mjs switches both on in every chip variant
// with rebuilt objects (tools/esp-idf-4.0.0-fatfs-exfat/README.md).
import assert from 'node:assert/strict';
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';

import {IDF_VERSION_LINE, MARKER, OBJECT_DIR, VARIANTS, patchFfconf} from '../../arduino-core-fatfs-exfat.mjs';
import {readRepoFile} from '../../lib/admin-source.mjs';

const read = file => readRepoFile(file).replace(/\r\n?/g, '\n');

// The parts of the stock header the patch touches; ESP-IDF ships it with CRLF.
const stock = [
  '/*---------------------------------------------------------------------------/',
  '/  Configurations of FatFs Module',
  '/---------------------------------------------------------------------------*/',
  '#define FF_MULTI_PARTITION\t1',
  '#define FF_LBA64\t\t0',
  '/* This option switches support for 64-bit LBA. (0:Disable or 1:Enable)',
  '#define FF_MIN_GPT\t\t0x10000000',
  '#define FF_FS_EXFAT\t\t0',
  '/* This option switches support for exFAT filesystem. (0:Disable or 1:Enable)',
  '',
].join('\r\n');

const patched = patchFfconf(stock);
assert.ok(patched.startsWith(`${MARKER}\r\n`), 'marked in its first line');
assert.match(patched, /^#define FF_LBA64\t\t1\r$/m, '64-bit LBA, which GPT needs');
assert.match(patched, /^#define FF_FS_EXFAT\t\t1\r$/m, 'exFAT');
assert.doesNotMatch(patched, /[^\r]\n/, 'CRLF stays');
assert.equal(patchFfconf(patched), patched, 'a patched header stays untouched');
assert.equal(patchFfconf(stock.replace(/\r\n/g, '\n')), patched.replace(/\r\n/g, '\n'), 'LF stays LF');
assert.throws(() => patchFfconf(stock.replace('#define FF_LBA64\t\t0', '#define FF_LBA64\t\t2')),
              /FF_LBA64/, 'another header needs a new look');

// Exactly the objects that change with the header, each documented.
const readme = read('tools/esp-idf-4.0.0-fatfs-exfat/README.md');
assert.ok(readme.includes(IDF_VERSION_LINE.split(' ').pop()), 'the README names the ESP-IDF commit');
assert.deepEqual(Object.keys(VARIANTS).sort(), ['esp32p4-libs', 'esp32p4_es-libs', 'esp32s3-libs', 'esp32s31-libs']);
assert.equal(VARIANTS['esp32s3-libs'], 'xtensa-esp32s3-elf-ar');
const changed = ['diskio.c.obj', 'ff.c.obj', 'vfs_fat.c.obj', 'vfs_fat_sdmmc.c.obj'];
for (const variant of Object.keys(VARIANTS)) {
  assert.deepEqual(fs.readdirSync(path.join(OBJECT_DIR, variant)).sort(), changed, `${variant} objects`);
  for (const name of changed) {
    const bytes = fs.readFileSync(path.join(OBJECT_DIR, variant, name));
    const sha = crypto.createHash('sha256').update(bytes).digest('hex');
    assert.ok(readme.includes(`\`${variant}/${name}\`: \`${sha}\``), `${variant}/${name} hash is not documented`);
  }
  // exFAT directory sets and the GPT header check exist only in this build.
  const ff = fs.readFileSync(path.join(OBJECT_DIR, variant, 'ff.c.obj'));
  for (const section of ['.text.load_xdir', '.text.test_gpt_header']) {
    assert.ok(ff.includes(Buffer.from(section)), `${variant} ff.c.obj lacks ${section}`);
  }
}

// The local build applies it for every chip right before compiling, after
// the P4 archive fixes, and refuses a firmware that links stock FatFs.
const build = read('tools/build-firmware-local.ps1');
const p4Fixes = build.indexOf("& (Join-Path $PSScriptRoot 'apply-p4-camera-cache-safe-local.ps1')\n}\n");
const fatfs = build.indexOf("& $node.Source (Join-Path $PSScriptRoot 'arduino-core-fatfs-exfat.mjs') `\n    --tools (Join-Path $arduinoEsp32 'tools') --version $coreVersion");
assert.ok(p4Fixes > 0 && fatfs > p4Fixes, 'applied after the P4 fixes, outside their branch');
assert.ok(fatfs < build.indexOf("(Join-Path $PSScriptRoot 'fast-build.mjs')"), 'before the fast build');
assert.match(build, /\$fatfsMapText\.Contains\('libfatfs\.a\(ff\.c\.obj\)'\) -and -not \$fatfsMapText\.Contains\('\.text\.load_xdir'\)/);

// The release workflow does the same on every board.
const workflow = read('.github/workflows/firmware.yml');
const step = workflow.indexOf('      - name: Apply exFAT and GPT support to FatFs\n' +
  "        if: ${{ (!inputs.repair_s3_release || matrix.rx_variant == 'native-s3') && (!inputs.board || inputs.board == matrix.key) }}\n" +
  '        shell: bash\n' +
  '        run: node tools/arduino-core-fatfs-exfat.mjs --tools "$HOME/.arduino15/packages/esp32/tools" --version "${ARDUINO_CORE_VERSION}"\n');
assert.ok(step > 0 && step < workflow.indexOf('      - name: Compile firmware'), 'the workflow applies it before compiling');
assert.ok(workflow.includes('          if grep -F -q "libfatfs.a(ff.c.obj)" "${fatfs_map}"; then\n' +
  '            grep -F -q ".text.load_xdir" "${fatfs_map}"\n'), 'the workflow checks the map');

console.log('FatFs exFAT/GPT: header patch, 16 documented objects, local build and workflow');
