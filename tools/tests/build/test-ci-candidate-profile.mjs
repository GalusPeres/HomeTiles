// A board that is not validated yet can be built by CI as a test artifact only:
// a candidate gets a CI job (candidate-<key>) so its firmware is built on
// GitHub, but no installer entry and no release asset. The Waveshare
// ESP32-S3-Touch-LCD-7 (PR #191) was built this way until v0.9.11 released it
// as an experimental board.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const require = createRequire(import.meta.url);
const { releaseProfiles, candidateProfiles, installerProfiles, releaseAssetNames, validateCatalog } =
  require('../../device-catalog.js');

assert.deepEqual(candidateProfiles.map((profile) => profile.key), []);
for (const candidate of candidateProfiles) {
  assert.equal(candidate.publish, false);
  assert.ok(!releaseProfiles.includes(candidate), `${candidate.key} is not a release profile`);
  assert.ok(!installerProfiles().some((profile) => profile.key === candidate.key), `${candidate.key} has no installer entry`);
  assert.ok(!releaseAssetNames('v1.2.3').some((name) => name.includes(`_${candidate.key}`)), `${candidate.key} has no release asset`);
}

// The former candidate is an experimental release board now.
const s3Seven = releaseProfiles.find((profile) => profile.key === 'waveshare_s3_touch_lcd_7');
assert.ok(s3Seven, 'the Waveshare ESP32-S3-Touch-LCD-7 is a release profile');
assert.equal(s3Seven.installer.status, 'validation-pending');
assert.match(s3Seven.installer.label, /experimental/);
assert.ok(releaseAssetNames('v1.2.3').some((name) => name.includes('_waveshare_s3_touch_lcd_7')), 'it has release assets');

const workflow = fs.readFileSync(path.join(root, '.github/workflows/firmware.yml'), 'utf8').replace(/\r\n/g, '\n');
assert.match(workflow,
  /- label: Waveshare ESP32-S3 Touch LCD 7\n\s+profile: waveshare_s3_touch_lcd_7\n\s+key: waveshare_s3_touch_lcd_7\n\s+define: DEVICE_WAVESHARE_S3_TOUCH_LCD_7\n\s+rx_variant: native-s3\n\s+publish: true\n/);
// The artifact name keeps a candidate out of the release, which collects firmware-* only.
assert.match(workflow, /name: \$\{\{ matrix\.candidate && format\('candidate-\{0\}', matrix\.key\) \|\| format\('firmware-\{0\}', matrix\.key\) \}\}/);
assert.ok(!/pattern: candidate-/.test(workflow) && (workflow.match(/pattern: firmware-\*/g) ?? []).length >= 2);
// The packager knows candidates, or their CI job would fail after compiling.
assert.match(fs.readFileSync(path.join(root, 'release-helper/package-ci-build.js'), 'utf8'),
  /new Map\(\[\.\.\.releaseProfiles, \.\.\.candidateProfiles\]\.map/);

// A board can still be made a candidate again: no installer entry, no CI order.
const catalog = JSON.parse(fs.readFileSync(path.join(root, 'tools/device-profiles.json'), 'utf8'));
const candidate = structuredClone(catalog);
const profile = candidate.profiles.find((entry) => entry.key === 'waveshare_s3_touch_lcd_7');
for (const field of ['ciOrder', 'legacySlug', 'installer']) delete profile[field];
Object.assign(profile, { publish: false, candidate: true, ciLabel: 'Waveshare ESP32-S3 Touch LCD 7 (candidate, not released)' });
assert.doesNotThrow(() => validateCatalog(candidate));

// A candidate can never be published at the same time.
const both = structuredClone(catalog);
both.profiles.find((entry) => entry.publish).candidate = true;
assert.throws(() => validateCatalog(both), /cannot be a candidate/);

console.log('CI candidate profile: built as candidate-<key>, no installer entry, no release asset');
