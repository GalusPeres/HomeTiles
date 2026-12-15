// Test builds are named like the Bridge betas (user 2026-12-15): the coming
// release and a number that restarts at b1, for example v0.9.11b1. System
// Update used to compare only the three numbers, so a panel on v0.9.11b1 would
// never have been offered v0.9.11. The GitHub test builds showed the last
// release's name (discussion #193). Runs the real order on the host.
import assert from 'node:assert/strict';

import {readRepoFile} from '../../lib/admin-source.mjs';
import {compileAndRun} from '../../lib/cpp-host.mjs';

const header = readRepoFile('src', 'core', 'firmware', 'firmware_version.h');
const release = readRepoFile('version.txt').match(/FW_VERSION "([^"]+)"/)[1];
const beta = header.match(/^#define HOMETILES_BETA_VERSION "([^"]+)"/m)?.[1];
assert.match(beta, /^v\d+\.\d+\.\d+b[1-9]\d*$/, 'the coming release and a number from b1');

const names = define => compileAndRun({label: 'Version order', harness: `${define ? `#define ${define} 1` : ''}
#include <cstdio>
#include "src/core/firmware/firmware_version.h"
#include "src/core/firmware/version_order.h"
int failed = 0;
void check(bool ok, const char* what) { if (!ok) { std::printf("FAILED %s\\n", what); failed = 1; } }
int main() {
  using version_order::newer;
  check(newer("v0.9.11", "v0.9.11b1"), "the release is newer than its test build");
  check(newer("v0.9.11", "v0.9.11b27"), "also after many test builds");
  check(!newer("v0.9.10", "v0.9.11b1"), "the last release is not offered to a test build");
  check(newer("v0.9.12", "v0.9.11b3"), "a later release");
  check(newer("v0.9.11b10", "v0.9.11b9"), "b10 after b9");
  check(!newer("v0.9.11b1", "v0.9.11"), "a test build never replaces its release");
  check(newer("v0.9.12b1", "v0.9.11"), "the next test build");
  check(newer("v0.9.11", "v0.6.12b854"), "the old beta names");
  check(!newer("v0.9.11", "v0.9.11") && !newer("v0.9.11b2", "v0.9.11b2"), "the same version");
  check(newer("v0.10.0", "v0.9.11") && !newer("v0.9.9", "v0.9.10"), "numbers, not text");
  check(newer("0.3.1", "v0.3.0") && !newer("", "v0.1.0") && !newer(nullptr, "v0.1.0"), "short and missing names");
  // A release commit also sets the next name (RELEASING.md, step 1).
  check(!newer("${release}", "${beta}"), "HOMETILES_BETA_VERSION must be ahead of version.txt");
  std::printf("%s %s\\n", FW_VERSION, kHomeTilesReleaseTag);
  return failed;
}
`});
const plain = names('');
if (plain !== null) {
  assert.equal(plain.trim(), `${release} ${release}`, 'a release build');
  for (const define of ['HOMETILES_TEST_BUILD', 'HOMETILES_TEST_BETA', 'HOMETILES_CAMERA_BETA', 'HOMETILES_ISSUE38_BETA']) {
    // The icon file still comes from the last release, the test build has none.
    assert.equal(names(define).trim(), `${beta} ${release}`, define);
  }
}

const update = readRepoFile('src', 'core', 'firmware', 'github_update.cpp');
assert.match(update, /bool isNewerThanCurrent\(const char\* tag\) \{ return version_order::newer\(tag, FW_VERSION\); \}/);
assert.ok(readRepoFile('src', 'tiles', 'icons', 'mdi_icon_store.cpp')
  .includes('String(GithubUpdate::kRepoUrl) + "/releases/download/" + kHomeTilesReleaseTag'));
assert.ok(readRepoFile('HomeTiles.ino').includes('downloadReleaseFile(kHomeTilesReleaseTag,'));

const workflow = readRepoFile('.github', 'workflows', 'firmware.yml');
assert.ok(workflow.includes("HOMETILES_TEST_BUILD: ${{ !startsWith(github.ref, 'refs/tags/') && !inputs.repair_s3_release }}"),
  'a tag and an S3 release repair keep the release name');
assert.match(workflow, /if \[ "\$\{HOMETILES_TEST_BUILD\}" = "true" \]; then\s*common_flags="\$\{common_flags\} -DHOMETILES_TEST_BUILD"/);
console.log('Test builds are older than their release and carry their own name');
