// A board that is not validated yet is built by CI as a test artifact only
// (PR #191, Waveshare ESP32-S3-Touch-LCD-7: backlight on/off only, sleep and
// wake are stubs). It needs a CI job so its firmware is built on GitHub, but
// no installer entry and no release asset.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const require = createRequire(import.meta.url);
const { releaseProfiles, candidateProfiles, installerProfiles, releaseAssetNames, validateCatalog } =
  require('../../device-catalog.js');

assert.deepEqual(candidateProfiles.map((profile) => profile.key), ['waveshare_s3_touch_lcd_7']);
for (const candidate of candidateProfiles) {
  assert.equal(candidate.publish, false);
  assert.ok(!releaseProfiles.includes(candidate), `${candidate.key} is not a release profile`);
  assert.ok(!installerProfiles().some((profile) => profile.key === candidate.key), `${candidate.key} has no installer entry`);
  assert.ok(!releaseAssetNames('v1.2.3').some((name) => name.includes(`_${candidate.key}`)), `${candidate.key} has no release asset`);
}

const workflow = fs.readFileSync(path.join(root, '.github/workflows/firmware.yml'), 'utf8').replace(/\r\n/g, '\n');
assert.match(workflow,
  /- label: Waveshare ESP32-S3 Touch LCD 7 \(candidate, not released\)\n\s+profile: waveshare_s3_touch_lcd_7\n\s+key: waveshare_s3_touch_lcd_7\n\s+define: DEVICE_WAVESHARE_S3_TOUCH_LCD_7\n\s+rx_variant: native-s3\n\s+publish: false\n\s+candidate: true\n/);
// The artifact name keeps a candidate out of the release, which collects firmware-* only.
assert.match(workflow, /name: \$\{\{ matrix\.candidate && format\('candidate-\{0\}', matrix\.key\) \|\| format\('firmware-\{0\}', matrix\.key\) \}\}/);
assert.ok(!/pattern: candidate-/.test(workflow) && (workflow.match(/pattern: firmware-\*/g) ?? []).length >= 2);
// The packager knows candidates, or their CI job would fail after compiling.
assert.match(fs.readFileSync(path.join(root, 'release-helper/package-ci-build.js'), 'utf8'),
  /new Map\(\[\.\.\.releaseProfiles, \.\.\.candidateProfiles\]\.map/);

// A candidate can never be published at the same time.
const catalog = JSON.parse(fs.readFileSync(path.join(root, 'tools/device-profiles.json'), 'utf8'));
const both = structuredClone(catalog);
both.profiles.find((profile) => profile.publish).candidate = true;
assert.throws(() => validateCatalog(both), /cannot be a candidate/);

console.log('CI candidate profile: built as candidate-<key>, no installer entry, no release asset');
