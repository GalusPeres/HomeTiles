// Every SDMMC driver keeps SDMMC_HOST_FLAG_DEINIT_ARG. SDMMC_HOST_DEFAULT()
// stores sdmmc_host_deinit_slot(int slot); without the flag ESP-IDF calls it
// without an argument after a failed mount or an unmount. ESP-IDF 5.5 refused
// the random slot number, ESP-IDF 6.1 takes every value but 0 as slot 1: the
// ESP32-C6's SDIO slot. A JC4880P443 without an SD card restarted in a loop
// once the Web Admin asked for the card a second time (issue #168, b847).
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const files = fs.readdirSync(path.join(root, 'src'), {recursive: true})
  .map(file => path.join('src', file)).filter(file => /\.(cpp|h|c)$/.test(file));

let drivers = 0;
for (const file of files) {
  const source = fs.readFileSync(path.join(root, file), 'utf8').replace(/\/\/[^\n]*/g, '');
  if (!source.includes('SDMMC_HOST_DEFAULT()')) continue;
  drivers += 1;
  // "host.flags |= ..." and no assignment at all keep the default's flag.
  for (const [, value] of source.matchAll(/\.flags\s*=\s*([^;]*SDMMC_HOST_FLAG[^;]*);/g)) {
    assert.match(value, /SDMMC_HOST_FLAG_DEINIT_ARG/, `${file} drops SDMMC_HOST_FLAG_DEINIT_ARG`);
  }
  assert.doesNotMatch(source, /\.flags\s*&=\s*~\s*\(?[^;]*SDMMC_HOST_FLAG_DEINIT_ARG/, `${file} clears the flag`);
}
assert.ok(drivers >= 16, `found ${drivers} SDMMC drivers`);
console.log(`SDMMC cleanup flag: ${drivers} drivers keep it`);
