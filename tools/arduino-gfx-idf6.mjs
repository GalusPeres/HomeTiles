#!/usr/bin/env node
// Makes GFX Library for Arduino 1.6.5 compile with ESP-IDF 6 (arduino-esp32
// 4.x) by replacing five of its files with the versions in
// tools/arduino-gfx-1.6.5-idf6 (README.md there).
//
// Usage: node tools/arduino-gfx-idf6.mjs --library <GFX_Library_for_Arduino> [--from <stock 1.6.5 folder>]
//   --from  create --library as a copy of that stock 1.6.5 library first; the
//           local build keeps the sketchbook copy untouched this way.
//   without --from the files are replaced in place (CI, after `lib install`).
// A file is only replaced when it is the stock 1.6.5 file (SHA-256 below);
// files that already hold the fix stay untouched, so their timestamps and the
// compiler caches that depend on them stay valid.
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

export const gfxVersion = '1.6.5';
export const fixRoot = path.join(path.dirname(fileURLToPath(import.meta.url)), 'arduino-gfx-1.6.5-idf6');
// Library-relative path and the SHA-256 of the stock 1.6.5 file it replaces.
export const fixedFiles = [
  {file: 'src/databus/Arduino_ESP32DSIPanel.cpp', stockSha256: 'bf5a30173dadac614f288a4f0f061f262eb211308c4a1c46761ddef072465398'},
  {file: 'src/databus/Arduino_ESP32LCD8.cpp', stockSha256: 'f166ea011ae8ce9761ecb7400fab4100eb857ff78b5ce791deb981034a88d981'},
  {file: 'src/databus/Arduino_ESP32RGBPanel.cpp', stockSha256: '0fcbe25203ad8833eaa2ce31438c011feb47ad3f7b8b4f85a71df1e5b98ca638'},
  {file: 'src/databus/Arduino_ESP32SPI.cpp', stockSha256: '42395b2c8176e56a7575f45791753f683aab5c6acd11e9272927841e0f2c2b88'},
  {file: 'src/databus/Arduino_ESP32SPI.h', stockSha256: '85feee8bf17f953099a68a6a3bb898e335c981c037987534bb00758bd37130bf'},
];

const sha256 = (data) => crypto.createHash('sha256').update(data).digest('hex');
// Git may check the fixed files out with either line ending.
const unixText = (data) => data.toString('utf8').replaceAll('\r\n', '\n');

function requireVersion(library) {
  const properties = path.join(library, 'library.properties');
  if (!fs.existsSync(properties)) throw new Error(`GFX Library for Arduino was not found: ${library}`);
  const version = fs.readFileSync(properties, 'utf8').match(/^version=(.+?)\s*$/m)?.[1];
  if (version !== gfxVersion) {
    throw new Error(`${library} is GFX Library for Arduino ${version}, the ESP-IDF 6 fixes are for ${gfxVersion}`);
  }
}

// Returns the number of files replaced (0 = everything was in place already).
export function applyGfxIdf6Fix({library, from}) {
  if (from && !fs.existsSync(path.join(library, 'library.properties'))) {
    requireVersion(from);
    fs.mkdirSync(library, {recursive: true});
    for (const entry of ['src', 'library.properties', 'license.txt', 'README.md']) {
      fs.cpSync(path.join(from, entry), path.join(library, entry), {recursive: true});
    }
  }
  requireVersion(library);
  const pending = [];
  for (const {file, stockSha256} of fixedFiles) {
    const target = path.join(library, file);
    const fixed = fs.readFileSync(path.join(fixRoot, file));
    const current = fs.readFileSync(target);
    if (unixText(current) === unixText(fixed)) continue;
    if (sha256(current) !== stockSha256) {
      throw new Error(`${target} is neither the stock ${gfxVersion} file nor its ESP-IDF 6 version`);
    }
    pending.push({target, fixed});
  }
  // Nothing is written before every file passed its check.
  for (const {target, fixed} of pending) fs.writeFileSync(target, fixed);
  return pending.length;
}

if (import.meta.url === pathToFileURL(process.argv[1] ?? '').href) {
  const argv = process.argv.slice(2);
  const value = (name) => {
    const index = argv.indexOf(name);
    return index >= 0 ? argv[index + 1] : undefined;
  };
  const library = value('--library');
  const from = value('--from');
  if (!library) {
    console.error('usage: node tools/arduino-gfx-idf6.mjs --library <GFX_Library_for_Arduino> [--from <stock 1.6.5 folder>]');
    process.exit(2);
  }
  try {
    const replaced = applyGfxIdf6Fix({library: path.resolve(library), from: from && path.resolve(from)});
    console.log(replaced
      ? `GFX Library for Arduino ${gfxVersion}: ESP-IDF 6 fixes applied to ${replaced} file(s) in ${path.resolve(library)}`
      : `GFX Library for Arduino ${gfxVersion}: ESP-IDF 6 fixes already in place (${path.resolve(library)})`);
  } catch (error) {
    console.error(`GFX Library for Arduino ESP-IDF 6 fixes failed: ${error.message}`);
    process.exit(1);
  }
}
