import assert from 'node:assert/strict';
import fs from 'node:fs';
import path from 'node:path';
import { spawnSync } from 'node:child_process';
import { fileURLToPath } from 'node:url';
import { releaseProfiles, getReleaseProfile, releaseFileVersion } from '../../device-catalog.js';
import { parseFirmwareMetadata, assertReleaseMetadata } from '../../../release-helper/firmware-metadata.js';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const build = path.join(root, 'build');
fs.mkdirSync(build, { recursive: true });
const directory = fs.mkdtempSync(path.join(build, 'test-package-ci-'));

const releaseVersion = fs.readFileSync(path.join(root, 'version.txt'), 'utf8').match(/FW_VERSION "([^"]+)"/)[1];
const betaVersion = fs.readFileSync(path.join(root, 'src/core/firmware/firmware_version.h'), 'utf8')
  .match(/^#define HOMETILES_BETA_VERSION "([^"]+)"/m)[1];

const factorySize = 0x1000000;  // the end of the last partition, on every panel

function fixture(profile, offset = 0, version = releaseVersion) {
  // The compiler pads the factory image to the whole flash.
  const bytes = offset ? Buffer.alloc(profile.flashSize, 0xff) : Buffer.alloc(512);
  bytes.fill(0, offset, offset + 512);
  bytes[offset] = 0xe9;
  bytes.writeUInt32LE(0xabcd5432, offset + 32);
  const descriptor = offset + 288;
  bytes.writeUInt32LE(0x44565034, descriptor);
  bytes.write('esp32_p4_homeassistant_display', descriptor + 4);
  bytes.write(profile.metadataDeviceKey, descriptor + 36);
  const silicon = descriptor + 100;
  bytes.writeUInt32LE(0x53525634, silicon);
  bytes.writeUInt16LE(profile.minimumRevision, silicon + 4);
  bytes.writeUInt16LE(profile.maximumRevision, silicon + 6);
  bytes.write(profile.siliconVariant, silicon + 8);
  bytes.write(`${version}\0`, offset + 440);
  return bytes;
}

function run(profile, ota, factory, testBuild = 'false') {
  const input = path.join(directory, 'input');
  fs.mkdirSync(input, { recursive: true });
  fs.writeFileSync(path.join(input, 'HomeTiles.ino.bin'), ota);
  fs.writeFileSync(path.join(input, 'HomeTiles.ino.merged.bin'), factory);
  return spawnSync(process.execPath, ['release-helper/package-ci-build.js',
    '--build-dir', input, '--out-dir', path.join(directory, profile.key),
    '--device-key', profile.key, '--metadata-device-key', profile.metadataDeviceKey,
    '--silicon-variant', profile.siliconVariant],
    { cwd: root, encoding: 'utf8', env: { ...process.env, HOMETILES_TEST_BUILD: testBuild } });
}

try {
  // Exercise actual packaging for every release identity, including both 7B variants.
  for (const profile of releaseProfiles) {
    const ota = fixture(profile);
    const factory = fixture(profile, 0x10000);
    const result = run(profile, ota, factory);
    assert.equal(result.status, 0, result.stdout + result.stderr);
    const output = path.join(directory, profile.key);
    const assets = fs.readdirSync(output).sort();
    assert.equal(assets.length, 2);
    for (const file of assets) {
      const packaged = fs.readFileSync(path.join(output, file));
      const expected = file.endsWith('_factory.bin') ? factory.subarray(0, factorySize) : ota;
      assert.ok(packaged.equals(expected), `${file}: ${packaged.length} bytes`);
      if (profile.key !== 'waveshare_s3_touch_lcd_4') fs.rmSync(path.join(output, file));
    }
  }
  assert.ok(releaseProfiles.some((profile) => profile.flashSize > factorySize), 'a panel with 32 MB flash is covered');

  // Something above the last partition, or an image that ends before it, is no
  // image of this layout and is not cut to size quietly.
  const large = releaseProfiles.find((profile) => profile.flashSize > factorySize);
  const used = fixture(large, 0x10000);
  used[factorySize + 5] = 0;
  for (const factory of [used, used.subarray(0, factorySize - 1)]) {
    const refused = run(large, fixture(large), factory);
    assert.notEqual(refused.status, 0);
    assert.match(refused.stderr, /does not end with the last partition/);
  }

  const profile = getReleaseProfile('waveshare_s3_touch_lcd_4');
  const wrong = getReleaseProfile('waveshare_s3_touch_lcd_4b');
  const output = path.join(directory, profile.key);
  const before = fs.readdirSync(output).map((name) => [name, fs.readFileSync(path.join(output, name))]);
  const mismatch = run(profile, fixture(profile), fixture(wrong, 0x10000));
  assert.notEqual(mismatch.status, 0, 'Correct OTA must not allow a factory image for another board');
  assert.match(mismatch.stderr, /metadata device mismatch/);
  for (const [name, bytes] of before) assert.deepEqual(fs.readFileSync(path.join(output, name)), bytes,
    'A failed verification must preserve existing packaged firmware');

  // Discussion #193: the GitHub test builds all showed the last release's
  // name. A test build is named like the version it shows on the panel, and a
  // release never carries a beta name (or the other way round).
  const named = run(profile, fixture(profile, 0, betaVersion), fixture(profile, 0x10000, betaVersion), 'true');
  assert.equal(named.status, 0, named.stdout + named.stderr);
  assert.deepEqual(fs.readdirSync(output).sort(), ['', '_factory'].map(
    (suffix) => `hometiles_${releaseFileVersion(betaVersion)}_${profile.key}${suffix}.bin`));
  for (const [version, testBuild] of [[releaseVersion, 'true'], [betaVersion, 'false']]) {
    const wrongName = run(profile, fixture(profile, 0, version), fixture(profile, 0x10000, version), testBuild);
    assert.notEqual(wrongName.status, 0, `${version} with HOMETILES_TEST_BUILD=${testBuild}`);
    assert.match(wrongName.stderr, /does not carry the version/);
  }

  const rev3 = getReleaseProfile('waveshare_touch_lcd_7b_rev3');
  const preV3 = getReleaseProfile('waveshare_touch_lcd_7b');
  assert.notEqual(run(rev3, fixture(rev3), fixture(preV3, 0x10000)).status, 0,
    'Factory silicon variant must match even when the metadata device key is shared');
  const v3 = getReleaseProfile('guition_jc8012p4a1_v3');
  assert.notEqual(run(v3, fixture(v3), fixture(getReleaseProfile('guition_jc8012p4a1_v2'), 0x10000)).status, 0,
    'A V2 factory image must never be packaged as the V3 image');
  const corrupt = fixture(rev3, 0x10000);
  corrupt.writeUInt16LE(400, 0x10000 + 388 + 6);
  assert.notEqual(run(rev3, fixture(rev3), corrupt).status, 0);
  assert.throws(() => parseFirmwareMetadata(Buffer.alloc(10)), /too small/);
  const badHeader = fixture(profile); badHeader[0] = 0;
  assert.throws(() => parseFirmwareMetadata(badHeader), /ESP image header/);
  const missingSilicon = fixture(profile); missingSilicon.writeUInt32LE(0, 388);
  assert.throws(() => assertReleaseMetadata(parseFirmwareMetadata(missingSilicon), profile), /silicon variant mismatch/);
} finally {
  assert.equal(path.dirname(path.resolve(directory)), path.resolve(build));
  fs.rmSync(directory, { recursive: true, force: true });
}
console.log('CI packaging metadata and factory/OTA identity: PASS');
