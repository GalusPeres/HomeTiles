#!/usr/bin/env node
// FatFs in arduino-esp32 4.0.0 (ESP-IDF 6.1.1) reads FAT12/16/32 volumes only,
// and finds them only behind an MBR partition table: FF_FS_EXFAT and FF_LBA64
// are 0. Every microSD card from 64 GB on comes formatted with exFAT, Windows
// formats nothing above 32 GB as FAT32 with its own tools, and a FAT32 card
// partitioned with GPT was "not detected" on a Guition JC1060P470C V3 until
// it was formatted again with MBR (Discussion #193). The panel reported such
// cards like an empty slot.
//
// This tool switches both on in every chip variant: ffconf.h in the core's
// include folder, and the objects of libfatfs.a that change with it, rebuilt
// from the same ESP-IDF 6.1.1 sources (tools/esp-idf-4.0.0-fatfs-exfat/README.md).
// Identical files are left untouched, so objects in warm caches stay valid;
// the first change keeps a copy of the stock file next to it.
//
// Usage: node tools/arduino-core-fatfs-exfat.mjs --tools <.../packages/esp32/tools> [--version 4.0.0] [--check]
import {execFileSync} from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

export const IDF_VERSION_LINE = 'esp-idf: v6.1.1 051e4c4eb20';
export const MARKER = '/* HomeTiles: exFAT and 64-bit LBA (GPT) on, tools/arduino-core-fatfs-exfat.mjs */';
export const OBJECT_DIR = fileURLToPath(new URL('./esp-idf-4.0.0-fatfs-exfat/', import.meta.url));

// Chip variant -> archiver of its toolchain (the S3 one knows the S3 core).
export const VARIANTS = {
  'esp32p4-libs': 'riscv32-esp-elf-ar',
  'esp32p4_es-libs': 'riscv32-esp-elf-ar',
  'esp32s3-libs': 'xtensa-esp32s3-elf-ar',
  'esp32s31-libs': 'riscv32-esp-elf-ar',
};

// [text to find exactly once, replacement]
const SWITCHES = [
  ['#define FF_LBA64\t\t0', '#define FF_LBA64\t\t1'],
  ['#define FF_FS_EXFAT\t\t0', '#define FF_FS_EXFAT\t\t1'],
];

// Returns ffconf.h with exFAT and 64-bit LBA on; throws when the header is not
// the one the objects were built with.
export function patchFfconf(source) {
  if (source.includes(MARKER)) return source;
  const eol = source.includes('\r\n') ? '\r\n' : '\n';
  let text = source.replace(/\r\n/g, '\n');
  for (const [find, replacement] of SWITCHES) {
    const first = text.indexOf(find);
    if (first < 0 || text.indexOf(find, first + 1) >= 0) {
      throw new Error(`ffconf.h: "${find.replace(/\t/g, ' ')}" not found exactly once; this core version needs a new look.`);
    }
    text = text.slice(0, first) + replacement + text.slice(first + find.length);
  }
  text = `${MARKER}\n${text}`;
  return eol === '\n' ? text : text.replace(/\n/g, eol);
}

function findArchiver(toolsDir, name) {
  for (const family of ['esp-rv32', 'esp-x32']) {
    const base = path.join(toolsDir, family);
    if (!fs.existsSync(base)) continue;
    for (const version of fs.readdirSync(base)) {
      for (const file of [`${name}.exe`, name]) {
        const candidate = path.join(base, version, 'bin', file);
        if (fs.existsSync(candidate)) return candidate;
      }
    }
  }
  throw new Error(`${name} was not found under ${toolsDir}.`);
}

function keepStockCopy(file) {
  const backup = `${file}.hometiles-stock-backup`;
  if (!fs.existsSync(backup)) fs.copyFileSync(file, backup);
}

// Brings one chip variant to exFAT and GPT; returns what changed (or, with
// check, what is missing).
export function applyVariant(toolsDir, version, variant, {check = false} = {}) {
  const root = path.join(toolsDir, variant, version);
  const versions = fs.readFileSync(path.join(root, 'versions.txt'), 'utf8');
  if (!versions.includes(IDF_VERSION_LINE)) {
    throw new Error(`${variant}: the exFAT objects were built for "${IDF_VERSION_LINE}"; this core needs a new build.`);
  }
  const changes = [];

  const header = path.join(root, 'include', 'fatfs', 'src', 'ffconf.h');
  const source = fs.readFileSync(header, 'utf8');
  const patched = patchFfconf(source);
  if (patched !== source) {
    if (!check) {
      keepStockCopy(header);
      fs.writeFileSync(header, patched);
    }
    changes.push('ffconf.h');
  }

  const archive = path.join(root, 'lib', 'libfatfs.a');
  const ar = findArchiver(toolsDir, VARIANTS[variant]);
  const objects = fs.readdirSync(path.join(OBJECT_DIR, variant)).filter(name => name.endsWith('.obj')).sort();
  if (objects.length === 0) throw new Error(`${variant}: no exFAT objects in ${OBJECT_DIR}.`);
  const work = fs.mkdtempSync(path.join(os.tmpdir(), 'hometiles-fatfs-'));
  try {
    for (const name of objects) {
      const ours = fs.readFileSync(path.join(OBJECT_DIR, variant, name));
      const member = path.join(work, name);
      execFileSync(ar, ['x', archive, name], {cwd: work, stdio: 'pipe'});
      if (fs.existsSync(member) && fs.readFileSync(member).equals(ours)) continue;
      changes.push(name);
      if (check) continue;
      keepStockCopy(archive);
      fs.writeFileSync(member, ours);
      execFileSync(ar, ['rs', archive, name], {cwd: work, stdio: 'pipe'});
      fs.rmSync(member);
      execFileSync(ar, ['x', archive, name], {cwd: work, stdio: 'pipe'});
      if (!fs.readFileSync(member).equals(ours)) {
        throw new Error(`${variant}: ${name} in ${archive} does not verify after the injection.`);
      }
    }
  } finally {
    fs.rmSync(work, {recursive: true, force: true});
  }
  return changes;
}

if (process.argv[1] && path.resolve(process.argv[1]) === fileURLToPath(import.meta.url)) {
  const argv = process.argv.slice(2);
  const value = flag => {
    const at = argv.indexOf(flag);
    return at >= 0 ? argv[at + 1] : undefined;
  };
  const toolsDir = value('--tools');
  const version = value('--version') || '4.0.0';
  const check = argv.includes('--check');
  if (!toolsDir) {
    console.error('Usage: node tools/arduino-core-fatfs-exfat.mjs --tools <packages/esp32/tools> [--version 4.0.0] [--check]');
    process.exit(2);
  }
  let missing = 0;
  for (const variant of Object.keys(VARIANTS)) {
    const changes = applyVariant(toolsDir, version, variant, {check});
    if (check && changes.length > 0) {
      ++missing;
      console.error(`FatFs exFAT/GPT missing (${variant}): ${changes.join(', ')}`);
    } else {
      console.log(`FatFs exFAT/GPT ${changes.length > 0 ? `applied: ${changes.join(', ')}` : 'already in place'} (${variant})`);
    }
  }
  process.exit(missing > 0 ? 1 : 0);
}
