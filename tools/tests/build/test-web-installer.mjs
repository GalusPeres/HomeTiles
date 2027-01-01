import { releaseProfiles } from '../../device-catalog.js';
import assert from "node:assert/strict";
import fs from "node:fs";
import os from "node:os";
import path from "node:path";
import { spawnSync } from "node:child_process";
import { fileURLToPath } from "node:url";

import {
  APP_SLOTS,
  DEVICE_PROFILES,
  FACTORY_IMAGE_SIZE,
  isFactoryImageSize,
  PARTITION_TABLE,
  REQUIRED_PARTITIONS,
  assertFirmwareRevisionCompatible,
  assertSupportedEspRomChip,
  assertHomeTilesPartitionLayout,
  buildFlashPlan,
  buildReleaseIndex,
  parseEspIdfPartitionTable,
  releaseAssetNames,
  resolveSameOriginAsset,
  unpackGzip,
  validateFirmwareDescriptor,
} from "../../../docs/assets/javascripts/installer-contract.mjs";
import { packForSite, selectDevicesForPublication } from "../../../release-helper/prepare-web-installer.mjs";

const repositoryRoot = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "../../..");
const read = (relativePath) =>
  fs.readFileSync(path.join(repositoryRoot, relativePath), "utf8").replace(/\r\n/g, "\n");

function fixtureRelease(tag = "v0.6.5") {
  const assets = [];
  for (const device of DEVICE_PROFILES) {
    const names = releaseAssetNames(tag, device.key);
    for (const [mode, name] of Object.entries(names)) {
      assets.push({
        name,
        size: mode === "factory" ? FACTORY_IMAGE_SIZE : APP_SLOTS[0].size - 4096,
        digest: `sha256:${"a".repeat(64)}`,
        browser_download_url:
          `https://github.com/GalusPeres/HomeTiles/releases/download/${tag}/${name}`,
      });
    }
  }
  return {
    tag_name: tag,
    html_url: `https://github.com/GalusPeres/HomeTiles/releases/tag/${tag}`,
    draft: false,
    prerelease: false,
    assets,
  };
}

function writePartitionEntry(bytes, index, partition) {
  const offset = index * 32;
  const view = new DataView(bytes.buffer);
  view.setUint16(offset, 0x50aa, true);
  bytes[offset + 2] = partition.type;
  bytes[offset + 3] = partition.subtype;
  view.setUint32(offset + 4, partition.offset, true);
  view.setUint32(offset + 8, partition.size, true);
  bytes.fill(0, offset + 12, offset + 28);
  bytes.set(new TextEncoder().encode(partition.label), offset + 12);
}

function partitionTableFixture(partitions = REQUIRED_PARTITIONS) {
  const bytes = new Uint8Array(PARTITION_TABLE.size).fill(0xff);
  partitions.forEach((partition, index) => writePartitionEntry(bytes, index, partition));
  return bytes;
}

function firmwareFixture(deviceKey, appOffset = 0, silicon = null) {
  const bytes = new Uint8Array(appOffset + 512);
  const view = new DataView(bytes.buffer);
  bytes[appOffset] = 0xe9;
  view.setUint32(appOffset + 24 + 8, 0xabcd5432, true);
  view.setUint32(appOffset + 24 + 8 + 256, 0x44565034, true);
  bytes.set(new TextEncoder().encode(deviceKey), appOffset + 24 + 8 + 256 + 4 + 32);
  if (silicon) {
    const siliconOffset = appOffset + 24 + 8 + 256 + 4 + 32 + 32 + 32;
    view.setUint32(siliconOffset, 0x53525634, true);
    view.setUint16(siliconOffset + 4, silicon.minimumRevision, true);
    view.setUint16(siliconOffset + 6, silicon.maximumRevision, true);
    bytes.set(new TextEncoder().encode(silicon.key), siliconOffset + 8);
  }
  return bytes;
}

assert.equal(DEVICE_PROFILES.length, 38, "Every explicit firmware choice needs an installer profile.");
assert.equal(new Set(DEVICE_PROFILES.map((device) => device.key)).size, 38);
assert.equal(DEVICE_PROFILES.filter((device) => device.chipFamily === "ESP32-S3").length, 10);
assert.equal(DEVICE_PROFILES.filter((device) => device.chipFamily === "ESP32-P4").length, 27);
assert.deepEqual(
  DEVICE_PROFILES.filter((device) => device.chipFamily === "ESP32-S31").map((device) => device.key),
  ["guition_jc1060f570c"],
);
for (const device of DEVICE_PROFILES.filter((candidate) => candidate.chipFamily === "ESP32-P4")) {
  const contract = {
    waveshare_touch_lcd_7b_rev3: ["post_v3", 301, 399],
    waveshare_touch_lcd_10_1_rev3: ["post_v3", 301, 399],
    guition_jc8012p4a1_v3: ["post_v3", 301, 399],
    guition_jc1060p470c_v3: ["post_v3", 301, 399],
    waveshare_touch_lcd_5_rev3: ["post_v3", 301, 399],
    waveshare_touch_lcd_4_3_rev3: ["post_v3", 301, 399],
    waveshare_touch_lcd_8_rev3: ["post_v3", 301, 399],
    waveshare_4b_rev3: ["post_v3", 301, 399],
    waveshare_touch_lcd_7_rev3: ["post_v3", 301, 399],
    elecrow_crowpanel_10_1_rev3: ["post_v3", 301, 399],
    guition_jc4880p443_portrait_rev3: ["post_v3", 301, 399],
    avatto_ha_xs01: ["post_v3", 301, 399],
  }[device.key] || ["pre_v3", 1, 199];
  assert.equal(device.siliconVariant, contract[0]);
  assert.equal(device.minimumRevision, contract[1]);
  assert.equal(device.maximumRevision, contract[2]);
  assert.equal(device.acceptsLegacyDescriptor, contract[0] === "pre_v3");
}
for (const device of DEVICE_PROFILES.filter((candidate) => candidate.chipFamily === "ESP32-S3")) {
  assert.equal(device.siliconVariant, undefined);
}
assert.equal(
  DEVICE_PROFILES.find((device) => device.key === "guition_esp32_4848s040").chipFamily,
  "ESP32-S3",
);
for (const [key, chipFamily, flashSize, labelPattern, status = "validation-pending"] of [
  ["avatto_ha_xs01", "ESP32-P4", 32 * 1024 * 1024, /AVATTO HA-XS01 \(ESP32-P4 v3\.1 or newer\)/],
  ["waveshare_touch_lcd_4_3", "ESP32-P4", 32 * 1024 * 1024, /4\.3 inch \(ESP32-P4 before v3\.0\)/],
  ["waveshare_touch_lcd_4_3_rev3", "ESP32-P4", 32 * 1024 * 1024, /4\.3 inch \(ESP32-P4 v3\.1 or newer\)/, "supported"],
  ["waveshare_touch_lcd_8", "ESP32-P4", 32 * 1024 * 1024, /8 inch \(ESP32-P4 before v3\.0\)/, "supported"],
  ["waveshare_touch_lcd_8_rev3", "ESP32-P4", 32 * 1024 * 1024, /8 inch \(ESP32-P4 v3\.1 or newer, experimental\)/],
  ["waveshare_4b", "ESP32-P4", 32 * 1024 * 1024, /86 Panel \(ESP32-P4 before v3\.0\)/, "supported"],
  ["waveshare_4b_rev3", "ESP32-P4", 32 * 1024 * 1024, /86 Panel \(ESP32-P4 v3\.1 or newer\)/, "supported"],
  ["waveshare_touch_lcd_5", "ESP32-P4", 32 * 1024 * 1024, /5 inch \(ESP32-P4 before v3\.0\)/],
  ["waveshare_touch_lcd_5_rev3", "ESP32-P4", 32 * 1024 * 1024, /5 inch \(ESP32-P4 v3\.1 or newer\)/, "supported"],
  ["waveshare_touch_lcd_7b", "ESP32-P4", 32 * 1024 * 1024, /before v3\.0/, "supported"],
  ["waveshare_touch_lcd_7b_rev3", "ESP32-P4", 32 * 1024 * 1024, /7B-C \(ESP32-P4 v3\.1 or newer\)/, "supported"],
  ["guition_jc8012p4a1_v3", "ESP32-P4", 16 * 1024 * 1024, /JC8012P4A1 V3 \(ESP32-P4 v3\.1 or newer\)/, "supported"],
  ["guition_jc1060p470c_v3", "ESP32-P4", 16 * 1024 * 1024, /JC1060P470C V3 \(ESP32-P4 v3\.1 or newer, experimental\)/],
  ["waveshare_touch_lcd_10_1_rev3", "ESP32-P4", 32 * 1024 * 1024, /10\.1 inch \(ESP32-P4 v3\.1 or newer, experimental\)/],
  ["guition_jc1060p470c_v2", "ESP32-P4", 16 * 1024 * 1024, /V2 \(New Panel\)/, "supported"],
  ["guition_jc4880p443_portrait", "ESP32-P4", 16 * 1024 * 1024, /JC4880P443C_I_W \(ESP32-P4 before v3\.0\)/, "supported"],
  ["guition_jc4880p443_portrait_rev3", "ESP32-P4", 16 * 1024 * 1024, /JC4880P443C_I_W \(ESP32-P4 v3\.1 or newer\)/, "supported"],
  ["waveshare_s3_touch_lcd_4b", "ESP32-S3", 16 * 1024 * 1024, /ESP32-S3 Touch LCD 4B/, "supported"],
  ["golden_security_gs_t3e_v2", "ESP32-S3", 16 * 1024 * 1024, /GS-T3E v2 \(PCB v2\.3\)/, "supported"],
  ["golden_security_gs_t3e_v24", "ESP32-S3", 16 * 1024 * 1024, /GS-T3E v2\.4 \(PCB v2\.4\)/],
  ["panlee_zx3d95ce01s", "ESP32-S3", 16 * 1024 * 1024, /ZX3D95CE01S \(V12\)/],
  ["guition_jc1060f570c", "ESP32-S31", 16 * 1024 * 1024, /JC1060F570C \(ESP32-S31, 7 inch, experimental\)/],
]) {
  const device = DEVICE_PROFILES.find((candidate) => candidate.key === key);
  assert.ok(device, `Missing installer profile ${key}.`);
  assert.equal(device.chipFamily, chipFamily);
  assert.equal(device.flashSize, flashSize);
  assert.equal(device.status, status);
  assert.match(device.label, labelPattern);
}

const waveshareS3Lcd4 = DEVICE_PROFILES.find(
  (device) => device.key === "waveshare_s3_touch_lcd_4",
);
assert.equal(waveshareS3Lcd4.chipFamily, "ESP32-S3");
assert.equal(waveshareS3Lcd4.flashSize, 16 * 1024 * 1024);
assert.equal(waveshareS3Lcd4.status, "supported");
assert.match(waveshareS3Lcd4.label, /Rev 4\.0/);
assert.match(waveshareS3Lcd4.hardwareCheck, /revision 4\.0.*CH32V003/);

assert.deepEqual(assertSupportedEspRomChip({ chipId: 18, chipName: "ESP32-P4", secureDownloadMode: false }), {
  chipId: 18,
  chipFamily: "ESP32-P4",
});
assert.deepEqual(assertSupportedEspRomChip({ chipId: 9, chipName: "ESP32-S3", secureDownloadMode: false }), {
  chipId: 9,
  chipFamily: "ESP32-S3",
});
assert.deepEqual(assertSupportedEspRomChip({ chipId: 32, chipName: "ESP32-S31", secureDownloadMode: false }), {
  chipId: 32,
  chipFamily: "ESP32-S31",
});
assert.throws(
  () => assertSupportedEspRomChip({ chipId: 0x46b6b8de, chipName: "ESP32-S3", secureDownloadMode: false }),
  /Unsupported ESP ROM chip ID/,
);
assert.throws(
  () => assertSupportedEspRomChip({ chipId: 13, chipName: "ESP32-C6", secureDownloadMode: false }),
  /Unsupported ESP ROM chip ID 13/,
);
assert.throws(
  () => assertSupportedEspRomChip({ chipId: 18, chipName: "ESP32-S3", secureDownloadMode: false }),
  /ROM reports ESP32-P4, but esptool-js selected ESP32-S3/,
);
assert.throws(
  () => assertSupportedEspRomChip({ chipId: 9, chipName: "ESP32-S3", secureDownloadMode: true }),
  /Secure Download Mode/,
);

const sketchProfiles = read("sketch.yaml");
const releaseTargets = DEVICE_PROFILES;
assert.equal(releaseTargets.length, 38, "The explicit 4B, 4.3-inch, 5-inch, 7-inch, 7B, 8-inch, 10.1, CrowPanel, JC1060 V3, JC4880 and JC8012 silicon choices, the ESP32-S31 JC1060F570C, the ESP32-S3 5B, 7-inch and 7B, and the AVATTO HA-XS01 need separate release builds.");
for (const target of releaseTargets) {
  const escapedProfile = target.buildProfile.replace(/[.*+?^${}()|[\]\\]/g, "\\$&");
  const match = sketchProfiles.match(new RegExp(`^  ${escapedProfile}:\\r?\\n    fqbn: ([^\\r\\n]+)$`, "m"));
  assert.ok(match, `Missing sketch profile ${target.buildProfile}.`);
  const expectedBoard = target.chipFamily === "ESP32-S3" ? "esp32s3"
    : target.chipFamily === "ESP32-S31" ? "esp32s31" : "esp32p4|m5stack_tab5";
  assert.match(match[1], new RegExp(`esp32:esp32:(?:${expectedBoard}):`));
  // arduino-esp32 4.0.0 has no flash size menu for the ESP32-S31; the build
  // passes its 16 MB as a property (test-new-device-profile-integration).
  if (target.chipFamily !== "ESP32-S31") {
    assert.match(match[1], new RegExp(`FlashSize=${target.flashSize / (1024 * 1024)}M(?:,|$)`));
  }
}
assert.match(sketchProfiles, /^  waveshare_7b:[\s\S]*?ChipVariant=prev3$/m);
assert.match(sketchProfiles, /^  waveshare_7b_rev3:\r?\n    fqbn: [^\r\n]*ChipVariant=postv3\r?$/m);
assert.match(sketchProfiles, /^  guition_jc8012p4a1_v2:\r?\n    fqbn: [^\r\n]*ChipVariant=prev3\r?$/m);
assert.match(sketchProfiles, /^  guition_jc8012p4a1_v3:\r?\n    fqbn: [^\r\n]*ChipVariant=postv3\r?$/m);
assert.match(sketchProfiles, /^  waveshare_10_1:\r?\n    fqbn: [^\r\n]*ChipVariant=prev3\r?$/m);
assert.match(sketchProfiles, /^  waveshare_10_1_rev3:\r?\n    fqbn: [^\r\n]*ChipVariant=postv3\r?$/m);
assert.match(sketchProfiles, /^  waveshare_4_3:\r?\n    fqbn: [^\r\n]*ChipVariant=prev3\r?$/m);
assert.match(sketchProfiles, /^  waveshare_4_3_rev3:\r?\n    fqbn: [^\r\n]*ChipVariant=postv3\r?$/m);
assert.match(sketchProfiles, /^  waveshare_8:\r?\n    fqbn: [^\r\n]*ChipVariant=prev3\r?$/m);
assert.match(sketchProfiles, /^  waveshare_8_rev3:\r?\n    fqbn: [^\r\n]*ChipVariant=postv3\r?$/m);
assert.match(sketchProfiles, /^  waveshare_5:\r?\n    fqbn: [^\r\n]*ChipVariant=prev3\r?$/m);
assert.match(sketchProfiles, /^  waveshare_5_rev3:\r?\n    fqbn: [^\r\n]*ChipVariant=postv3\r?$/m);

// Candidates (publish: false, candidate: true) are CI test builds without an
// installer entry; test-ci-candidate-profile covers them.
const firmwareWorkflowKeys = [...read(".github/workflows/firmware.yml")
  .matchAll(/^\s+key:\s+([a-z0-9_]+)\s*\n(?:(?!\s+- label:).*\n)*?\s+publish: true\s*$/gm)]
  .map((match) => match[1]);
const releaseWorkflow = read(".github/workflows/firmware.yml");
assert.deepEqual(
  releaseTargets.map((target) => target.key).sort(),
  [...firmwareWorkflowKeys].sort(),
  "Installer device keys must match the release build matrix.",
);
for (const target of releaseTargets.filter((candidate) => candidate.chipFamily === "ESP32-P4")) {
  const profileStart = releaseWorkflow.indexOf(`profile: ${target.buildProfile}`);
  const profileEnd = releaseWorkflow.indexOf("publish: true", profileStart);
  assert.ok(profileStart >= 0 && profileEnd > profileStart, `Missing workflow entry ${target.buildProfile}.`);
  const workflowEntry = releaseWorkflow.slice(profileStart, profileEnd);
  assert.match(
    workflowEntry,
    new RegExp(`silicon_variant: ${target.siliconVariant}`),
    `${target.buildProfile} must package its exact silicon generation.`,
  );
}

const packageSource = read("release-helper/package-ci-build.js");
const packagedDeviceKeys = releaseProfiles.map((profile) => profile.key);
assert.deepEqual(
  releaseTargets.map((target) => target.key).sort(),
  packagedDeviceKeys.sort(),
  "Installer device keys must match packaged release assets.",
);
assert.match(packageSource, /const otaSlotSize = 0x680000;/);

const releaseIndex = buildReleaseIndex(fixtureRelease());
assert.equal(releaseIndex.tag, "v0.6.5");
assert.equal(releaseIndex.devices.length, 38);
for (const device of releaseIndex.devices) {
  const names = releaseAssetNames("v0.6.5", device.key);
  assert.equal(device.update.file, names.update);
  assert.equal(device.factory.file, names.factory);
  assert.equal(device.factory.size, 16 * 1024 * 1024, "16 MB on every panel, also with 32 MB flash");
  assert.ok(device.update.size <= APP_SLOTS[0].size);
}
// The images up to v0.9.11 were padded to the whole flash: the site is published
// with them until the next release is out, and a downloaded one still flashes.
assert.equal(FACTORY_IMAGE_SIZE, 16 * 1024 * 1024);
assert.ok(isFactoryImageSize(32 * 1024 * 1024, 32 * 1024 * 1024) && isFactoryImageSize(16 * 1024 * 1024, 32 * 1024 * 1024));
assert.ok(!isFactoryImageSize(32 * 1024 * 1024, 16 * 1024 * 1024) && !isFactoryImageSize(8 * 1024 * 1024, 32 * 1024 * 1024));
// The site keeps a factory image packed; what the installer flashes is the
// release's file, byte for byte. A server that unpacks it on the way is fine.
{
  const directory = fs.mkdtempSync(path.join(os.tmpdir(), "hometiles-packed-"));
  const image = Buffer.alloc(FACTORY_IMAGE_SIZE, 0xff);
  for (let i = 0; i < 6_000_000; i += 1) image[0x10000 + i] = (i * 2654435761) >>> 24;
  const file = "hometiles_v0.6.5_m5stacks_tab5_factory.bin";
  fs.writeFileSync(path.join(directory, file), image);
  await packForSite({ file }, directory);
  assert.deepEqual(fs.readdirSync(directory), [`${file}.gz`], "only the packed file goes on the site");
  const packed = fs.readFileSync(path.join(directory, `${file}.gz`));
  assert.ok(packed.length < 7_000_000, `${packed.length} bytes`);
  for (const sent of [packed, image]) assert.ok(image.equals(Buffer.from(await unpackGzip(new Response(sent)))));
  await assert.rejects(unpackGzip(new Response(packed.subarray(0, packed.length - 100))), "a cut download is an error");
  fs.rmSync(directory, { recursive: true });
}
const waveshare7bPre = releaseIndex.devices.find(
  (device) => device.key === "waveshare_touch_lcd_7b",
);
const waveshare7bRev3 = releaseIndex.devices.find(
  (device) => device.key === "waveshare_touch_lcd_7b_rev3",
);
assert.equal(waveshare7bPre.siliconVariant, "pre_v3");
assert.equal(waveshare7bRev3.siliconVariant, "post_v3");
assert.equal(waveshare7bPre.metadataDeviceKey, "waveshare_touch_lcd_7b");
assert.equal(waveshare7bRev3.metadataDeviceKey, "waveshare_touch_lcd_7b");
assert.equal("revisionVariants" in waveshare7bPre, false);
assert.equal("revisionVariants" in waveshare7bRev3, false);
assert.equal(assertFirmwareRevisionCompatible(waveshare7bPre, 103), true);
assert.equal(assertFirmwareRevisionCompatible(waveshare7bRev3, 301), true);
const tab5Profile = releaseIndex.devices.find((device) => device.key === "m5stacks_tab5");
assert.equal(assertFirmwareRevisionCompatible(tab5Profile, 103), true);
assert.throws(
  () => assertFirmwareRevisionCompatible(tab5Profile, 301),
  /does not match the selected/,
  "A pre-v3-only P4 profile must reject later silicon before downloading firmware.",
);
assert.throws(
  () => assertFirmwareRevisionCompatible(waveshare7bPre, 301),
  /does not match the selected/,
);
assert.throws(
  () => assertFirmwareRevisionCompatible(waveshare7bRev3, 103),
  /does not match the selected/,
);
const waveshare101Pre = releaseIndex.devices.find((device) => device.key === "waveshare_touch_lcd_10_1");
const waveshare101Rev3 = releaseIndex.devices.find((device) => device.key === "waveshare_touch_lcd_10_1_rev3");
assert.equal(waveshare101Pre.siliconVariant, "pre_v3");
assert.equal(waveshare101Rev3.metadataDeviceKey, "waveshare_touch_lcd_10_1");
for (const revision of [1, 100, 103, 199]) {
  assert.equal(assertFirmwareRevisionCompatible(waveshare101Pre, revision), true);
  assert.throws(() => assertFirmwareRevisionCompatible(waveshare101Rev3, revision), /does not match the selected/);
}
for (const revision of [301, 302, 399]) {
  assert.equal(assertFirmwareRevisionCompatible(waveshare101Rev3, revision), true);
  assert.throws(() => assertFirmwareRevisionCompatible(waveshare101Pre, revision), /does not match the selected/);
}
for (const revision of [0, 200, 300, 400]) {
  assert.throws(() => assertFirmwareRevisionCompatible(waveshare101Rev3, revision), /does not match the selected/);
}
// The 7B v3 image covers v3.2 as well (#41).
for (const revision of [301, 302, 399]) {
  assert.equal(assertFirmwareRevisionCompatible(waveshare7bRev3, revision), true);
}
for (const unsupportedRevision of [0, 200, 300, 400]) {
  assert.throws(
    () => assertFirmwareRevisionCompatible(waveshare7bRev3, unsupportedRevision),
    /does not match the selected/,
  );
}
// The JC8012 V3 is the V2 board with v3 silicon (#44); each takes only its own chips.
const jc8012V2 = releaseIndex.devices.find((device) => device.key === "guition_jc8012p4a1_v2");
const jc8012V3 = releaseIndex.devices.find((device) => device.key === "guition_jc8012p4a1_v3");
assert.equal(jc8012V3.metadataDeviceKey, "guition_jc8012p4a1_v2");
assert.equal(jc8012V3.siliconVariant, "post_v3");
for (const revision of [301, 302, 399]) {
  assert.equal(assertFirmwareRevisionCompatible(jc8012V3, revision), true);
  assert.throws(() => assertFirmwareRevisionCompatible(jc8012V2, revision), /does not match the selected/);
}
for (const revision of [1, 103, 199]) {
  assert.equal(assertFirmwareRevisionCompatible(jc8012V2, revision), true);
  assert.throws(() => assertFirmwareRevisionCompatible(jc8012V3, revision), /does not match the selected/);
}

// The 5-inch has a pre-v3 and a v3 image under one firmware key (#76).
const waveshare5Pre = releaseIndex.devices.find((device) => device.key === "waveshare_touch_lcd_5");
const waveshare5Rev3 = releaseIndex.devices.find((device) => device.key === "waveshare_touch_lcd_5_rev3");
assert.equal(waveshare5Pre.siliconVariant, "pre_v3");
assert.equal(waveshare5Rev3.siliconVariant, "post_v3");
assert.equal(waveshare5Pre.metadataDeviceKey, "waveshare_touch_lcd_5");
assert.equal(waveshare5Rev3.metadataDeviceKey, "waveshare_touch_lcd_5");
for (const revision of [1, 103, 199]) {
  assert.equal(assertFirmwareRevisionCompatible(waveshare5Pre, revision), true);
  assert.throws(() => assertFirmwareRevisionCompatible(waveshare5Rev3, revision), /does not match the selected/);
}
for (const revision of [301, 302, 399]) {
  assert.equal(assertFirmwareRevisionCompatible(waveshare5Rev3, revision), true);
  assert.throws(() => assertFirmwareRevisionCompatible(waveshare5Pre, revision), /does not match the selected/);
}
for (const revision of [0, 200, 300, 400]) {
  assert.throws(() => assertFirmwareRevisionCompatible(waveshare5Rev3, revision), /does not match the selected/);
}

const fullPublication = selectDevicesForPublication(releaseIndex);
assert.equal(fullPublication.partial, false);
assert.equal(fullPublication.devices.length, 38);
const localPublication = selectDevicesForPublication(releaseIndex, "guition_esp32_4848s040");
assert.equal(localPublication.partial, true);
assert.deepEqual(localPublication.devices.map((device) => device.key), ["guition_esp32_4848s040"]);
assert.throws(
  () => selectDevicesForPublication(releaseIndex, "unknown_device"),
  /Unknown installer device key/,
);

const missingAssetRelease = fixtureRelease();
missingAssetRelease.assets.pop();
assert.throws(() => buildReleaseIndex(missingAssetRelease), /is missing/);
assert.throws(
  () => buildReleaseIndex(missingAssetRelease, { allowMissingProfiles: true }),
  /is missing/,
  "A release with only one file from an update/factory pair must remain invalid.",
);
const legacy7bRelease = fixtureRelease("v0.6.7");
legacy7bRelease.assets = legacy7bRelease.assets.filter(
  (asset) => !asset.name.includes("_waveshare_touch_lcd_7b_rev3") &&
    !asset.name.includes("_guition_jc4880p443_portrait") &&
    !asset.name.includes("_guition_jc1060p470c_v3"),
);
assert.throws(() => buildReleaseIndex(legacy7bRelease), /waveshare_touch_lcd_7b_rev3/);
const legacy7bIndex = buildReleaseIndex(legacy7bRelease, { allowMissingProfiles: true });
assert.equal(legacy7bIndex.devices.length, 34);
assert.equal(
  legacy7bIndex.devices.some((device) => device.key === "waveshare_touch_lcd_7b"),
  true,
  "A legacy pre-v3 pair remains an explicit pre-v3 choice.",
);
assert.equal(
  legacy7bIndex.devices.some((device) => device.key === "waveshare_touch_lcd_7b_rev3"),
  false,
  "A release without the v3 pair must not expose the experimental v3 choice.",
);
const previousRelease = fixtureRelease("v0.6.7");
const pendingDeviceKeys = new Set([
  "avatto_ha_xs01",
  "guition_jc1060p470c_v3",
  "waveshare_touch_lcd_4_3",
  "waveshare_touch_lcd_4_3_rev3",
  "waveshare_touch_lcd_8_rev3",
  "waveshare_4b_rev3",
  "waveshare_touch_lcd_7_rev3",
  "elecrow_crowpanel_10_1_rev3",
  "guition_jc4880p443_portrait_rev3",
  "waveshare_touch_lcd_5",
  "waveshare_touch_lcd_5_rev3",
  "waveshare_touch_lcd_7b",
  "waveshare_touch_lcd_7b_rev3",
  "waveshare_touch_lcd_10_1_rev3",
  "guition_jc8012p4a1_v3",
  "guition_jc1060p470c_v2",
  "guition_jc4880p443_portrait",
  "waveshare_s3_touch_lcd_4",
  "waveshare_s3_touch_lcd_4b",
  "golden_security_gs_t3e_v2",
  "golden_security_gs_t3e_v24",
  "elecrow_crowpanel_10_1",
  "elecrow_crowpanel_10_1_v10",
  "panlee_zx3d95ce01s",
  "guition_jc1060f570c",
  "waveshare_s3_touch_lcd_5b",
  "waveshare_s3_touch_lcd_7",
  "waveshare_s3_touch_lcd_7b",
]);
previousRelease.assets = previousRelease.assets.filter(
  (asset) =>
    ![...pendingDeviceKeys].some((key) =>
      Object.values(releaseAssetNames("v0.6.7", key)).includes(asset.name),
    ),
);
assert.throws(
  () => buildReleaseIndex(previousRelease),
  /is missing/,
  "The normal release contract must still require every configured profile.",
);
const previousReleaseIndex = buildReleaseIndex(previousRelease, { allowMissingProfiles: true });
assert.equal(previousReleaseIndex.devices.length, 10);
assert.deepEqual(
  previousReleaseIndex.devices.map((device) => device.key).filter((key) => pendingDeviceKeys.has(key)),
  [],
);
const previousReleasePublication = selectDevicesForPublication(previousReleaseIndex);
assert.equal(previousReleasePublication.partial, true);
assert.equal(previousReleasePublication.devices.length, 10);
assert.throws(
  () => selectDevicesForPublication(previousReleaseIndex, "waveshare_touch_lcd_7b"),
  /has no complete firmware pair/,
  "An explicit local device request must fail when that release has no matching pair.",
);
const beforeLcd4Release = fixtureRelease("v0.6.9");
const lcd4AssetNames = Object.values(releaseAssetNames("v0.6.9", waveshareS3Lcd4.key));
const jc4880AssetNames = Object.values(releaseAssetNames("v0.6.9", "guition_jc4880p443_portrait"));
const jc1060V3AssetNames = Object.values(releaseAssetNames("v0.6.9", "guition_jc1060p470c_v3"));
beforeLcd4Release.assets = beforeLcd4Release.assets.filter(
  (asset) => !lcd4AssetNames.includes(asset.name) &&
    !jc4880AssetNames.includes(asset.name) && !jc1060V3AssetNames.includes(asset.name),
);
const beforeLcd4Publication = selectDevicesForPublication(
  buildReleaseIndex(beforeLcd4Release, { allowMissingProfiles: true }),
);
assert.equal(beforeLcd4Publication.devices.length, 35);
assert.equal(beforeLcd4Publication.partial, true);
assert.equal(beforeLcd4Publication.devices.some((device) => device.key === waveshareS3Lcd4.key), false);
assert.throws(
  () => selectDevicesForPublication(beforeLcd4Publication, waveshareS3Lcd4.key),
  /has no complete firmware pair/,
  'The current release must keep working without advertising an unreleased LCD-4 image.',
);

const wrongFactorySizeRelease = fixtureRelease();
wrongFactorySizeRelease.assets.find((asset) => asset.name.endsWith("_factory.bin")).size -= 1;
assert.throws(() => buildReleaseIndex(wrongFactorySizeRelease), /complete .* factory image/);

const parsedPartitions = parseEspIdfPartitionTable(partitionTableFixture());
assert.equal(assertHomeTilesPartitionLayout(parsedPartitions), true);
const obsoleteLayout = REQUIRED_PARTITIONS.map((partition) =>
  partition.label === "app1" ? { ...partition, offset: 0x800000 } : partition,
);
assert.throws(
  () => assertHomeTilesPartitionLayout(parseEspIdfPartitionTable(partitionTableFixture(obsoleteLayout))),
  /app1 has an unexpected offset/,
);

const csvPartitions = read("partitions.csv")
  .split(/\r?\n/)
  .filter((line) => line.trim() && !line.trim().startsWith("#"))
  .map((line) => {
    const [label, typeName, subtypeName, offset, size] = line.split(",").map((field) => field.trim());
    const type = typeName === "app" ? 0x00 : 0x01;
    const subtypeMap = { nvs: 0x02, ota: 0x00, ota_0: 0x10, ota_1: 0x11, spiffs: 0x82, coredump: 0x03 };
    return { label, type, subtype: subtypeMap[subtypeName], offset: Number(offset), size: Number(size) };
  });
assert.equal(assertHomeTilesPartitionLayout(csvPartitions), true);

const updateFirmware = firmwareFixture("m5stacks_tab5");
assert.equal(validateFirmwareDescriptor(updateFirmware, "m5stacks_tab5"), "m5stacks_tab5");
assert.throws(() => validateFirmwareDescriptor(updateFirmware, "waveshare_4b"), /Firmware is for/);
const tab5PreFirmware = firmwareFixture("m5stacks_tab5", 0, {
  key: "pre_v3",
  minimumRevision: 1,
  maximumRevision: 199,
});
assert.equal(
  validateFirmwareDescriptor(tab5PreFirmware, "m5stacks_tab5", 0, {
    siliconVariant: "pre_v3",
    chipRevision: 103,
  }),
  "m5stacks_tab5",
);
const unsafeTab5Firmware = firmwareFixture("m5stacks_tab5", 0, {
  key: "default",
  minimumRevision: 0,
  maximumRevision: 0xffff,
});
assert.throws(
  () => validateFirmwareDescriptor(unsafeTab5Firmware, "m5stacks_tab5", 0, {
    siliconVariant: "pre_v3",
    chipRevision: 103,
  }),
  /silicon variant is default/,
  "A P4 release image must not publish the former unbounded default descriptor.",
);
const broadTab5Firmware = firmwareFixture("m5stacks_tab5", 0, {
  key: "pre_v3",
  minimumRevision: 1,
  maximumRevision: 399,
});
assert.throws(
  () => validateFirmwareDescriptor(broadTab5Firmware, "m5stacks_tab5", 0, {
    siliconVariant: "pre_v3",
    chipRevision: 103,
  }),
  /silicon range 1-399 is unsafe/,
  "A matching variant name must not bypass the exact silicon range contract.",
);
const factoryFirmware = firmwareFixture("guition_esp32_4848s040", 0x10000);
assert.equal(
  validateFirmwareDescriptor(factoryFirmware, "guition_esp32_4848s040", 0x10000),
  "guition_esp32_4848s040",
);
const preV3Firmware = firmwareFixture("waveshare_touch_lcd_7b", 0, {
  key: "pre_v3",
  minimumRevision: 1,
  maximumRevision: 199,
});
const rev3Firmware = firmwareFixture("waveshare_touch_lcd_7b", 0, {
  key: "post_v3",
  minimumRevision: 301,
  maximumRevision: 399,
});
assert.equal(
  validateFirmwareDescriptor(preV3Firmware, "waveshare_touch_lcd_7b", 0, {
    siliconVariant: "pre_v3",
  }),
  "waveshare_touch_lcd_7b",
);
assert.equal(
  validateFirmwareDescriptor(rev3Firmware, "waveshare_touch_lcd_7b", 0, {
    siliconVariant: "post_v3",
    chipRevision: 302,
  }),
  "waveshare_touch_lcd_7b",
);
// An image from the former exact-v3.1 build is no longer a valid 7B choice.
const exactRev31Firmware = firmwareFixture("waveshare_touch_lcd_7b", 0, {
  key: "rev3_1",
  minimumRevision: 301,
  maximumRevision: 301,
});
assert.throws(
  () => validateFirmwareDescriptor(exactRev31Firmware, "waveshare_touch_lcd_7b", 0, {
    siliconVariant: "post_v3",
    chipRevision: 301,
  }),
  /silicon variant is rev3_1/,
);
const broadRev3Firmware = firmwareFixture("waveshare_touch_lcd_7b", 0, {
  key: "post_v3",
  minimumRevision: 300,
  maximumRevision: 399,
});
assert.throws(
  () => validateFirmwareDescriptor(broadRev3Firmware, "waveshare_touch_lcd_7b", 0, {
    siliconVariant: "post_v3",
    chipRevision: 302,
  }),
  /silicon range 300-399 is unsafe/,
);
const narrowRev3Firmware = firmwareFixture("waveshare_touch_lcd_7b", 0, {
  key: "post_v3",
  minimumRevision: 302,
  maximumRevision: 302,
});
assert.throws(
  () => validateFirmwareDescriptor(narrowRev3Firmware, "waveshare_touch_lcd_7b", 0, {
    siliconVariant: "post_v3",
    chipRevision: 301,
  }),
  /does not support connected ESP32-P4 revision 301/,
);
assert.throws(
  () => validateFirmwareDescriptor(preV3Firmware, "waveshare_touch_lcd_7b", 0, {
    siliconVariant: "post_v3",
  }),
  /silicon variant is pre_v3/,
);
// A V2 image must never reach a V3 board, although both carry the V2 device key.
const jc8012V2Firmware = firmwareFixture("guition_jc8012p4a1_v2", 0, {
  key: "pre_v3",
  minimumRevision: 1,
  maximumRevision: 199,
});
assert.throws(
  () => validateFirmwareDescriptor(jc8012V2Firmware, "guition_jc8012p4a1_v2", 0, {
    siliconVariant: "post_v3",
    chipRevision: 302,
  }),
  /silicon variant is pre_v3/,
);
const legacy7bFirmware = firmwareFixture("waveshare_touch_lcd_7b");
assert.equal(
  validateFirmwareDescriptor(legacy7bFirmware, "waveshare_touch_lcd_7b", 0, {
    siliconVariant: "pre_v3",
    allowLegacySilicon: true,
    chipRevision: 103,
  }),
  "waveshare_touch_lcd_7b",
);
assert.throws(
  () => validateFirmwareDescriptor(legacy7bFirmware, "waveshare_touch_lcd_7b", 0, {
    siliconVariant: "pre_v3",
    allowLegacySilicon: true,
    chipRevision: 302,
  }),
  /Legacy firmware is unsafe for connected ESP32-P4 revision 302/,
);
assert.throws(
  () => validateFirmwareDescriptor(legacy7bFirmware, "waveshare_touch_lcd_7b", 0, {
    siliconVariant: "post_v3",
    allowLegacySilicon: true,
  }),
  /has no silicon metadata/,
);

assert.throws(
  () => buildFlashPlan("update", updateFirmware),
  /requires current OTA data and buildSafeOtaUpdatePlan/,
);
const factoryPlan = buildFlashPlan("factory", factoryFirmware);
assert.equal(factoryPlan.eraseFirst, true);
assert.deepEqual(factoryPlan.parts.map((part) => part.address), [0]);

assert.equal(
  resolveSameOriginAsset(
    new URL("https://galusperes.github.io/HomeTiles/firmware/latest/release.json"),
    "hometiles_v0.6.5_m5stacks_tab5.bin",
    "https://galusperes.github.io",
  ).origin,
  "https://galusperes.github.io",
);
assert.throws(
  () => resolveSameOriginAsset(
    new URL("https://github.com/GalusPeres/HomeTiles/releases/download/v0.6.5/release.json"),
    "hometiles_v0.6.5_m5stacks_tab5.bin",
    "https://galusperes.github.io",
  ),
  /documentation origin/,
);
// The site keeps the factory images packed (prepare-web-installer.mjs, .gz):
// the installer refused that name, so from v0.9.12 on no board could be
// installed for the first time (#209).
{
  const helper = read("release-helper/prepare-web-installer.mjs");
  assert.match(helper, /packed: `\$\{asset\.file\}\.gz`/);
  const indexUrl = new URL("https://galusperes.github.io/firmware/latest/release.json");
  for (const { key } of DEVICE_PROFILES) {
    const names = releaseAssetNames("v0.9.13", key);
    for (const name of [names.update, names.factory, `${names.factory}.gz`]) {
      assert.equal(resolveSameOriginAsset(indexUrl, name, "https://galusperes.github.io").href,
        `https://galusperes.github.io/firmware/latest/${name}`);
    }
  }
  for (const name of ["../x.bin.gz", "a/b.bin", "x.gz", "x.bin.gz.exe", "x.bin.gz.gz", "https://example.com/x.bin"]) {
    assert.throws(() => resolveSameOriginAsset(indexUrl, name, "https://galusperes.github.io"), /Unsafe firmware asset name/, name);
  }
}

// The site keeps the factory images packed (prepare-web-installer.mjs, .gz):
// the installer refused that name, so from v0.9.12 on no board could be
// installed for the first time (#209).
{
  const helper = read("release-helper/prepare-web-installer.mjs");
  assert.match(helper, /packed: `\$\{asset\.file\}\.gz`/);
  const indexUrl = new URL("https://galusperes.github.io/firmware/latest/release.json");
  for (const { key } of DEVICE_PROFILES) {
    const names = releaseAssetNames("v0.9.13", key);
    for (const name of [names.update, names.factory, `${names.factory}.gz`]) {
      assert.equal(resolveSameOriginAsset(indexUrl, name, "https://galusperes.github.io").href,
        `https://galusperes.github.io/firmware/latest/${name}`);
    }
  }
  for (const name of ["../x.bin.gz", "a/b.bin", "x.gz", "x.bin.gz.exe", "x.bin.gz.gz", "https://example.com/x.bin"]) {
    assert.throws(() => resolveSameOriginAsset(indexUrl, name, "https://galusperes.github.io"), /Unsafe firmware asset name/, name);
  }
}

const docsWorkflow = read(".github/workflows/docs.yml");
assert.match(docsWorkflow, /push:\s*\n\s+branches:\s*\[main\]/);
assert.match(docsWorkflow, /workflow_dispatch:/);
assert.doesNotMatch(
  docsWorkflow,
  /release:\s*\n\s+types:\s*\[published\]/,
  "A release created with GITHUB_TOKEN does not reliably trigger another workflow.",
);
assert.match(docsWorkflow, /node tools\/tests\/build\/test-web-installer\.mjs/);
assert.match(docsWorkflow, /mkdocs build --strict/);
assert.match(
  docsWorkflow,
  /prepare-web-installer\.mjs --output site\/firmware\/latest/,
  "Release assets must be copied into the deployed same-origin site.",
);
assert.match(docsWorkflow, /ghp-import .*--no-history.* site/);
assert.doesNotMatch(docsWorkflow, /mkdocs gh-deploy/);

const firmwareWorkflow = read(".github/workflows/firmware.yml");
const tagReleaseJob = firmwareWorkflow.split("\n  release:\n")[1];
assert.ok(tagReleaseJob, "The normal tag release job must remain present.");
assert.match(firmwareWorkflow, /node tools\/run-tests\.mjs/);
assert.match(
  firmwareWorkflow,
  /release:[\s\S]*?permissions:\s*\n\s+actions:\s*write\s*\n\s+contents:\s*write/,
  "The release job needs Actions write permission to dispatch the docs workflow.",
);
const releaseUploadIndex = tagReleaseJob.indexOf("gh release upload");
const docsDispatchIndex = tagReleaseJob.indexOf("gh workflow run docs.yml");
assert.ok(releaseUploadIndex >= 0, "The release workflow must upload firmware assets.");
assert.ok(
  docsDispatchIndex > releaseUploadIndex,
  "Docs must be dispatched only after all release assets were uploaded.",
);
assert.match(
  tagReleaseJob.slice(docsDispatchIndex),
  /--repo "\$GITHUB_REPOSITORY"[\s\\]*\n\s+--ref "\$GITHUB_REF_NAME"/,
  "The docs workflow must run for the just-published release tag.",
);

const installerSource = read("docs/assets/javascripts/installer.mjs");
const installerPageSource = read("docs/installer.md");
const installerPageVersion = read("docs/assets/javascripts/docs-session.mjs").match(/installer\.mjs\?v=([a-z0-9-]+)/)?.[1];
const installerContractVersion = installerSource.match(/installer-contract\.mjs\?v=([a-z0-9-]+)/)?.[1];
assert.ok(installerPageVersion, "The installer module needs an explicit browser-cache version.");
assert.equal(
  installerContractVersion,
  installerPageVersion,
  "The installer and its contract module must use the same browser-cache version.",
);
const installerEsptoolSource = read("docs/assets/javascripts/installer-esptool.mjs");
assert.equal(
  installerSource.match(/installer-esptool\.mjs\?v=([a-z0-9-]+)/)?.[1],
  installerPageVersion,
  "The installer and its esptool-js adapter must use the same browser-cache version.",
);
assert.equal(
  installerEsptoolSource.match(/installer-contract\.mjs\?v=([a-z0-9-]+)/)?.[1],
  installerPageVersion,
  "The esptool-js adapter must load the same contract module instance as the installer.",
);
const esptoolUrls = [...installerSource.matchAll(/https:\/\/unpkg\.com\/esptool-js@[^"]+/g)].map((match) => match[0]);
assert.deepEqual(
  esptoolUrls,
  ["https://unpkg.com/esptool-js@0.7.0/bundle.js"],
  "Loader and chip classes must come from one esptool-js 0.7.0 bundle; mixed lib/ targets skip the P4 flash power-on.",
);
assert.match(installerSource, /import \* as esptool from "https:\/\/unpkg\.com\/esptool-js@0\.7\.0\/bundle\.js"/);
assert.match(installerSource, /defineHomeTilesEsptool\(esptool\)/);
assert.doesNotMatch(installerSource, /lib\/targets\/|ESP32P4ROM|ESP32S3ROM|ESP_GET_SECURITY_INFO/);
assert.match(installerEsptoolSource, /class HomeTilesESPLoader extends ESPLoader/);
assert.match(installerEsptoolSource, /class HomeTilesTransport extends Transport/);
assert.match(installerSource, /new HomeTilesTransport\(port\)/);
assert.match(installerSource, /new HomeTilesESPLoader\(/);
assert.doesNotMatch(installerSource, /romBaudrate/, "The ROM baud rate stays at the esptool-js default of 115200.");
assert.match(installerSource, /if \(!esploader\.IS_STUB\)/);
assert.match(installerSource, /if \(!detectedFlashSize\)/);
// esptool-js 0.7.0 hard_reset never pulls EN low: the explicit pulse boots the
// new app on every board (Waveshare 4B stayed in the stub, 2026-10-01).
assert.doesNotMatch(installerSource, /esploader\.after\("hard_reset"/);
assert.doesNotMatch(installerSource, /github\.com\/GalusPeres\/HomeTiles\/releases\/download/);
assert.match(installerSource, /resolveSameOriginAsset/);
// After the last block the device still writes (a minute or two for a 32 MB
// factory image): the page says so instead of standing at 100 % (user
// 2026-10-12: "andere Leute könnten meinen, dass es hängt").
assert.match(installerSource, /if \(fraction >= 1\) showFinishing\("Finishing factory image",/);
assert.match(installerSource, /if \(fraction >= 1\) showFinishing\("Finishing update",/);
assert.match(installerSource, /state\.finishing \? "Finishing…"/);
assert.match(installerSource, /function showFinishing\(phase, message\) \{\s*if \(state\.finishing\) return;\s*state\.finishing = true;/);
assert.match(installerSource, /verifyExistingLayout/);
assert.match(installerSource, /eraseFlash\(\)/);
assert.match(installerSource, /populateDevices\(index\.devices\)/);
assert.match(installerSource, /function selectedFirmwareSource\(\)/);
assert.match(installerSource, /elements\.firmwareSource\.options\[0\]\.textContent = `Published release \$\{index\.tag\}`/);
assert.match(installerSource, /elements\.firmwareFile\.files\[0\]/);
assert.match(installerSource, /Local Update image has \$\{bytes\.length\} bytes/);
assert.match(installerSource, /Local Factory image has \$\{bytes\.length\} bytes/);
assert.match(installerSource, /device\.metadataDeviceKey \|\| device\.key/);
assert.match(installerSource, /assertFirmwareRevisionCompatible\(device, chipRevision\)/);
assert.doesNotMatch(installerSource, /resolveFirmwareAssets|revisionVariants/);
assert.match(installerSource, /await esploader\.chip\.getChipRevision\(esploader\)/);
assert.match(installerSource, /elements\.exactHardware\.checked = false/);
assert.match(
  installerSource,
  /const safeToReset = completed \|\| !flashMutationStarted \|\| mode === "update";/,
  "An interrupted inactive-slot Update may reboot the preserved selected slot.",
);
assert.doesNotMatch(installerSource, /GUITION_S3_DEVICE_KEY|device\?\.key === /, "Every board gets the same reset.");
assert.match(installerSource, /const NORMAL_BOOT_RESET_SEQUENCE = "D0\|R1\|W100\|R0\|W100\|D0"/);
assert.match(
  installerSource,
  /esploader\.after\("custom_reset", undefined, NORMAL_BOOT_RESET_SEQUENCE\)/,
);
assert.match(installerSource, /const restarted = await resetAndDisconnect\(esploader, transport, safeToReset\)/);
assert.doesNotMatch(installerSource, /display is restarting/);
assert.match(installerSource, /\? "The device restarts now; if the screen stays dark, unplug it briefly\."\s*: "Please restart the device manually\."/);
assert.match(installerSource, /`Update complete\. Settings were preserved\. \$\{restartHint\}`/);
assert.match(installerSource, /`Factory reset complete\. Local settings were erased\. \$\{restartHint\}`/);
assert.doesNotMatch(installerSource, /reset signal was sent|Power-cycle once if/);
assert.match(installerSource, /LAST_RUN_STORAGE_KEY = "hometiles\.webInstaller\.lastRun\.v1"/);
assert.match(installerSource, /function restoreLastRun\(\)/);
assert.match(installerSource, /"Recovery required"/);
assert.match(installerSource, /The previously selected app slot was preserved/);
assert.match(installerSource, /window\.addEventListener\("beforeunload"/);
assert.match(installerSource, /event\.preventDefault\(\)/);
assert.match(installerSource, /window\.addEventListener\("pagehide"/);
assert.match(installerSource, /elements\.progressText\.textContent = `\$\{Math\.round\(state\.progress\)\}%`/);
assert.match(installerSource, /buildSafeOtaUpdatePlan\(firmware, otaData\)/);
assert.match(installerSource, /`Writing inactive slot \$\{targetLabel\}`/);
assert.match(installerSource, /baudrate: INSTALLER_BAUD_RATE/);
assert.match(installerSource, /const LOG_MAX_LINES = 300/);
assert.match(installerSource, /const LOG_MAX_CHARACTERS = 64 \* 1024/);
assert.match(installerSource, /\[\$\{source\}\]/);
assert.match(installerSource, /terminalPartial/);
assert.match(installerSource, /navigator\.clipboard\?\.writeText/);
assert.doesNotMatch(installerSource, /URL\.createObjectURL|downloadFlashLog|installer-download-log/);
assert.match(installerSource, /logState\.followTail = distanceFromBottom <= 8/);
const flashSelectedSource = installerSource.slice(installerSource.indexOf("async function flashSelectedFirmware"));
assert.ok(
  flashSelectedSource.indexOf("await esploader.chip.getChipRevision(esploader)") <
    flashSelectedSource.indexOf("await downloadFirmware(device, mode, chipRevision)"),
  "The browser must reject a wrong explicit 7B choice before downloading its image.",
);
assert.ok(
  flashSelectedSource.indexOf("await downloadFirmware(device, mode, chipRevision)") <
    flashSelectedSource.indexOf("await esploader.eraseFlash()"),
  "Firmware must download and verify before any flash erase or write.",
);

// The flasher is step 2 of the start page; its script finds the controls by
// their ids.
const startPage = read("website/start/index.html");
assert.match(startPage, /data-hometiles-installer/);
for (const id of [...installerSource.matchAll(/root\.querySelector\("#(installer-[a-z-]+)"\)/g)].map((match) => match[1])) {
  assert.ok(startPage.includes(`id="${id}"`), `The start page has no #${id}.`);
}
assert.match(startPage, /id="installer-firmware-file"[^>]*accept="\.bin/);
assert.match(startPage, /name="installer-mode" value="factory" checked>First install</);
assert.match(startPage, /name="installer-mode" value="update">Update</);
assert.match(startPage, /Erases everything on the ESP32/);
assert.match(startPage, /id="installer-progress-panel" hidden/);
assert.match(startPage, /id="installer-log-panel" hidden/);
assert.match(startPage, /aria-label="Copy flash log to clipboard"/);
assert.match(startPage, /role="log" aria-label="Installer flash log"/);
for (const id of ["yours", "flash", "connect", "tiles"]) assert.ok(startPage.includes(`id="${id}"`), `The start page has no step #${id}.`);
// Every installer profile is a choice there.
{
  const check = spawnSync(process.execPath, [path.join(repositoryRoot, "website/make-devices.mjs"), "--check"], { encoding: "utf8" });
  assert.equal(check.status, 0, check.stderr);
}
// The addresses of the old docs send on to these steps.
const siteHooks = read("website/hooks.py");
for (const [page, target] of [["installer.md", "index.md#yours"], ["flashing.md", "index.md#yours"], ["home-assistant-setup.md", "index.md#connect"]]) {
  assert.ok(siteHooks.includes(`"${page}": "${target}"`), `${page} no longer sends on.`);
  assert.ok(fs.existsSync(path.join(repositoryRoot, "docs", page)));
}
// Manual flashing and its problems are on the Advanced setup page.
const advancedDocs = read("docs/advanced-setup.md");
for (const anchor of ["manual-flashing", "flashing-problems"]) {
  assert.ok(advancedDocs.includes(`{ #${anchor} }`), `Missing advanced section ${anchor}.`);
}
assert.match(advancedDocs, /write-flash --erase-all 0x0/);
assert.match(advancedDocs, /chip-id/);
assert.doesNotMatch(advancedDocs, /exact v3\.1 only|v3\.2 or newer are not supported/);

const overviewDocs = read("docs/index.md");
assert.match(overviewDocs, /### ESP32-P4/);
assert.match(overviewDocs, /### ESP32-S3/);
const noteIds = [...overviewDocs.matchAll(/class="ht-device-note" id="([^"]+)"/g)].map((match) => match[1]);
assert.equal(new Set(noteIds).size, noteIds.length, "Two panels share one support note.");

const updatingDocs = read("docs/updating.md");
assert.match(updatingDocs, /A stopped update leaves the old version in place/);
assert.match(updatingDocs, /\*\*not\*\* the `_factory\.bin`/);

const installerStyles = read("docs/stylesheets/extra.css");
const installerStyleStart = installerStyles.indexOf("Browser firmware installer");
assert.ok(installerStyleStart >= 0);
const installerStylesOnly = installerStyles.slice(installerStyleStart);
assert.match(installerStylesOnly, /\.ht-installer\s*\{[\s\S]*?width:\s*100%/);
assert.match(installerStylesOnly, /grid-template-columns:\s*7\.5rem minmax\(0, 1fr\)/);
assert.match(installerStylesOnly, /\.ht-installer-section \+ \.ht-installer-section\s*\{[\s\S]*?border-top:\s*1px solid/);
assert.match(installerStylesOnly, /\.ht-installer select\s*\{[\s\S]*?width:\s*15rem/);
assert.match(installerStylesOnly, /\.ht-installer select\s*\{[\s\S]*?appearance:\s*none/);
assert.match(installerStylesOnly, /background-position:\s*right 0\.38rem center/);
assert.match(installerStylesOnly, /\.ht-installer-section-info\s*\{[\s\S]*?color:\s*var\(--md-default-fg-color--light\)/);
assert.match(installerStylesOnly, /\.ht-installer-action button\s*\{[\s\S]*?white-space:\s*nowrap/);
assert.doesNotMatch(installerStylesOnly, /radial-gradient|ht-installer-grid|ht-installer-step-number/);
assert.match(installerStylesOnly, /\.ht-installer-log-panel pre\s*\{[\s\S]*?max-height:\s*14rem/);

const docsNavigation = read("mkdocs.yml");
// Flashing has one place, the start page; the old page only sends on there.
assert.doesNotMatch(docsNavigation, /:\s*(?:installer|flashing|home-assistant-setup|index)\.md/);
assert.match(docsNavigation, /- Release notes: releases\/index\.md/);
assert.match(docsNavigation, /- website\/hooks\.py/);
assert.doesNotMatch(docsNavigation, /navigation\.expand/);
for (const match of docsNavigation.matchAll(/^\s+- (?:[^:\r\n]+):\s+([^\s#]+\.md)\s*$/gm)) {
  if (match[1] === "panels.md") continue; // made from index.md (website/hooks.py)
  assert.ok(fs.existsSync(path.join(repositoryRoot, "docs", match[1])), `Missing nav target ${match[1]}.`);
}

const screensaverDocs = read("docs/screensaver.md");
assert.match(screensaverDocs, /"baseline"\) JPEG, not a progressive one/);
assert.match(screensaverDocs, /RGB colors, not CMYK/);
assert.match(screensaverDocs, /at most 1920 pixels/);

console.log("Browser installer contract tests passed.");
