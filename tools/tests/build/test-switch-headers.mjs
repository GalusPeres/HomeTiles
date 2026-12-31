// A preprocessor switch whose header is missing is silently off. The camera's
// log line was missing in v0.9.14b43 (HOMETILES_BETA_BUILD without
// firmware_version.h), and the ESP32-S3's second-core copy was an empty file
// that compiled and only failed at the link (CONFIG_IDF_TARGET_ESP32S3 before
// any header, v0.9.14b45). Every source file has to reach the header that
// defines what it asks for, above the first place it asks.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {repoRoot} from '../../lib/admin-source.mjs';

const text = new Map();
const read = file => {
  if (!text.has(file)) {
    const full = path.join(repoRoot, file);
    text.set(file, fs.existsSync(full) ? fs.readFileSync(full, 'utf8').replace(/\r\n?/g, '\n') : null);
  }
  return text.get(file);
};
const switches = [
  // Everything of the ESP32 core brings sdkconfig.h along.
  {name: 'CONFIG_IDF_TARGET', uses: /^\s*#\s*(?:if|elif|ifdef|ifndef)\b.*\bCONFIG_IDF_TARGET_/, header: /^(?:sdkconfig|Arduino|lvgl|WiFi|Wire|esp_\w+|Preferences|LittleFS|FS|M5\w+|freertos\/.*|driver\/.*|soc\/.*|hal\/.*|lwip\/.*)(?:\.h|$)/},
  {name: 'HOMETILES_BETA_BUILD', uses: /^\s*#\s*(?:if|elif|ifdef|ifndef)\b.*\bHOMETILES_BETA_BUILD\b/, header: /^src\/core\/firmware\/firmware_version\.h$/},
];
// Whether `file` reaches such a header in what it includes itself.
const reach = new Map();
function reaches(file, header, key, open = new Set()) {
  const id = `${key}|${file}`;
  if (reach.has(id)) return reach.get(id);
  if (open.has(file)) return false;
  open.add(file);
  const source = read(file);
  let found = false;
  for (const [, name] of (source ?? '').matchAll(/^\s*#\s*include\s*[<"]([^>"]+)[>"]/gm)) {
    if (header.test(name) || reaches(resolve(file, name), header, key, open)) { found = true; break; }
  }
  open.delete(file);
  if (!open.size || found) reach.set(id, found);
  return found;
}
const resolve = (from, name) => {
  const beside = path.posix.join(path.posix.dirname(from), name);
  return read(beside) !== null ? beside : name;
};
export function missing(file, source) {
  const faults = [];
  for (const {name, uses, header} of switches) {
    let known = false;
    source.split('\n').some((line, i) => {
      if (uses.test(line)) {
        if (!known) faults.push(`${file}:${i + 1} asks for ${name} before any header defines it`);
        return true;
      }
      const include = line.match(/^\s*#\s*include\s*[<"]([^>"]+)[>"]/);
      if (include && !known) known = header.test(include[1]) || reaches(resolve(file, include[1]), header, name);
      return false;
    });
  }
  return faults;
}

const files = fs.readdirSync(path.join(repoRoot, 'src'), {recursive: true})
  .map(f => `src/${f.replace(/\\/g, '/')}`).filter(f => f.endsWith('.cpp'));
assert.ok(files.length > 200);
const faults = files.flatMap(file => missing(file, read(file)));
assert.deepEqual(faults, []);

// It would have caught both.
const copy = read('src/devices/common/rgb_band_copy.cpp');
assert.equal(missing('src/devices/common/rgb_band_copy.cpp', copy.replace('#include <sdkconfig.h>\n', '')).length, 1, 'v0.9.14b45');
const stream = read('src/video/camera_stream.cpp');
assert.ok(stream.includes('#include "src/core/firmware/firmware_version.h"\n'));
assert.equal(missing('src/devices/common/rgb_band_copy.cpp', copy.replace('#include "src/core/firmware/firmware_version.h"\n', '')).length, 1, 'v0.9.14b43');
console.log(`PASS: ${files.length} source files know the switches they ask for`);
