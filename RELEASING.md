# Releasing HomeTiles

Releases are built and published automatically by GitHub Actions
([`.github/workflows/firmware.yml`](.github/workflows/firmware.yml)).
You never upload binaries by hand — you only bump the version and push a tag.

## Steps

Before tagging, install the locked host dependencies and validate generated
assets and tests from the repository root:

```text
npm ci --ignore-scripts
node tools/generate-device-profiles.mjs --check
node tools/generate-web-assets.mjs --check
node tools/run-tests.mjs
```

Web asset delivery uses pinned Terser 5.51.2 with `compress: false` and
`mangle: false`, an independent Acorn syntax-tree check, and deterministic gzip.
The readable source and assembly remain available; npm packages are build tools
and are not installed on the device or loaded by its browser UI. Commit any
required regenerated assets before preparing the release. Final firmware size
and hardware checks remain separate release requirements.

```bash
# 1. Bump the version (only when the current state is actually ready to ship!)
#    Edit version.txt:  #define FW_VERSION "vX.Y.Z"
#    Set the next test build name in src/core/firmware/firmware_version.h:
#    #define HOMETILES_BETA_VERSION "vX.Y.(Z+1)b1"

# 2. Commit, tag, push (the tag must match FW_VERSION exactly)
git add version.txt src/core/firmware/firmware_version.h
git commit -m "Release vX.Y.Z"
git tag vX.Y.Z
git push --atomic origin main refs/tags/vX.Y.Z
```

That's it. The action then:

1. Builds every release profile of `tools/device-profiles.json` (38 in v0.9.14)
   with the pinned toolchain (ESP32 core + libraries, see workflow
   `env`). Ten boards have a pre-v3 build (revisions 1–199) and a separate,
   experimental v3.1-or-newer build (revisions 301–399): Waveshare 4B / 86
   Panel (`waveshare_b4_rev3`, assets containing `waveshare_4b_rev3`, #174),
   Guition JC4880P443 (`guition_jc4880p443_portrait_rev3`, #168),
   Waveshare 4.3-inch
   (`waveshare_4_3_rev3`, assets containing `waveshare_touch_lcd_4_3_rev3`,
   #135), Waveshare 8-inch (`waveshare_8_rev3`, assets containing
   `waveshare_touch_lcd_8_rev3`, #140), Waveshare 5-inch
   (`waveshare_5_rev3`, assets containing `waveshare_touch_lcd_5_rev3`),
   Waveshare 7B/7B-C
   (`waveshare_7b_rev3`, assets containing `waveshare_touch_lcd_7b_rev3`),
   Waveshare 10.1 (`waveshare_10_1_rev3`, contributor-tested on v3.2),
   Waveshare 7-inch (`waveshare_7_rev3`, assets containing
   `waveshare_touch_lcd_7_rev3`), Elecrow CrowPanel Advanced 10.1
   (`elecrow_crowpanel_10_1_rev3`) and the
   Guition JC8012P4A1 V3, the V2 board with v3 silicon
   (`guition_jc8012p4a1_v3`). The 7B v3 build replaces the former exact-v3.1
   `waveshare_7b_rev3_1` build; panels running that image need one browser
   installer Update. Every other current P4 profile is a vendor P4NRW32/pre-v3
   target explicitly guarded to revisions 1–199; its DSI clock setup does not
   start on v3 silicon.
2. Verifies that the tag matches `FW_VERSION` in `version.txt` — a mismatch
   fails the build on purpose.
3. Verifies the device descriptor and exact silicon-revision contract embedded
   in each binary. The v3 HomeTiles contract must be 301–399, identical to the
   Arduino `v3.00 or newer` ESP image header.
4. Creates the GitHub release with auto-generated notes and uploads all
   76 binaries (`<device>.bin` for OTA + `<device>_factory.bin` for first flash).
   The factory image also holds the device's icon file in its LittleFS
   partition (`release-helper/factory-icon-file.js`), so a freshly flashed
   panel shows every icon without downloading it.

After all 76 binaries were uploaded successfully, the release job explicitly
dispatches the documentation workflow for the release tag. This explicit
`workflow_dispatch` is required because GitHub suppresses ordinary follow-up
workflow events created with `GITHUB_TOKEN`. The documentation workflow
validates the installer device/asset contract, downloads the same 76 published
release assets, verifies their GitHub SHA-256 digests, and places them in the
generated documentation site under `firmware/latest/`. Normal documentation
changes pushed to `main` still deploy through the workflow's filtered `push`
trigger. The browser installer must fetch firmware from that same HTTPS origin
because GitHub release downloads do not provide the cross-origin response
header required by browser flashing. The `gh-pages` deployment is an orphan
snapshot so successive full-size factory images do not accumulate in the
branch history.

The canonical documentation URL is https://galusperes.github.io/. Its hosting
repository deploys the same verified `HomeTiles/gh-pages` snapshot and checks
for changes twice per hour. Run **Publish HomeTiles documentation** in
`GalusPeres/galusperes.github.io` for immediate publication after a release,
then check the live installer version and asset downloads.

The start page and the build of the documentation are in `website/`: `start/`
is the page itself, `hooks.py` puts it into the site and makes the Panels page
from `docs/index.md`. After a change of that list or of the installer's
profiles run `node website/make-devices.mjs`.

The same action builds HomeTiles without a panel (`pc/README.md`) and adds two
files to the release: `hometiles-demo.tar.gz`, the live demo, which the
documentation workflow takes from the newest release that has it, and
`HomeTiles-Windows.zip`, which the page `docs/windows.md` links as the latest
release's. When these builds fail, the release is published without them; run
the workflow by hand with `pc` as the board to see whether they pass before the
tag is pushed.

Keep the two browser operations distinct. **Factory** must erase the full chip
and write the merged image at `0x0`. **Update** must never use that merged image
or an install flow that can opt into a full erase; it verifies `partitions.csv`
and the current redundant OTA selection, writes the regular app image once to
the inactive slot, verifies it, and only then commits a new redundant OTA
selection entry. NVS and LittleFS remain untouched.
`tools/tests/build/test-installer-otadata.mjs` and `tools/tests/build/test-web-installer.mjs` guard this
contract.

The checked-in release notes are not copied into the GitHub release
automatically. After the workflow succeeds, replace the generated GitHub text
with the matching `docs/releases/vX.Y.Z.md` content and keep the asset list.

Keep every release note in this order:

1. One short sentence describing what the release changes. Do not start with
   update instructions.
2. `## Highlights` with concise user-visible changes.
3. `## Update Notes` with the required Bridge version and image guidance.
4. `## Hardware Confirmed`.
5. `## Pending Hardware Validation`.
6. Credits and the full changelog link.

The release notes must keep **hardware-confirmed** devices and devices with
**pending hardware validation** in separate sections. A successful CI compile
does not by itself prove display, touch, storage, networking, or OTA behavior.

Devices pick up the new version via their GitHub OTA check as soon as the
release is published (GitHub CDN propagation can add a few minutes).

## Rules that prevent past mistakes

- **Only the tag push triggers a release build.** Normal pushes to `main`
  build nothing (PRs do get build checks). Bumping `version.txt` alone does
  not release anything.
- **Don't bump `version.txt` while still developing.** If you flash a dev
  build that already carries the final version string, that device will later
  think it is up to date and skip the real OTA update (this happened with
  v0.3.3). Bump the version as the last step before tagging.
- **Don't pre-create a draft release for the tag.** The workflow can't see
  drafts and would create a second release. If you want custom release notes,
  edit them *after* the workflow finishes (web UI or `gh release edit`).
- **Keep target-specific networking paths separated.** Guition JC8012P4A1 V1
  uses its field-validated single-block RX variant; every other published P4
  target uses the checked-in a8204 ESP-Hosted baseline, and ESP32-S3 targets
  use native WiFi. CI verifies the expected markers before packaging.

## Preparing a candidate without releasing

Push a release-preparation branch, open a draft pull request, or dispatch the
firmware workflow manually for that branch. The workflow builds all targets and
keeps the binaries as private GitHub Actions artifacts for 14 days. Do not bump
`version.txt`, create the final tag, or create a GitHub draft release. This gives
the candidate full GitHub build coverage without making it available to OTA.

Test builds are named like the Bridge betas: the coming release and a number
that restarts at b1, for example `v0.9.11b1`. Count `HOMETILES_BETA_VERSION` in
`src/core/firmware/firmware_version.h` up before every test build. Every GitHub
build that is not a tag (or an S3 release repair) carries it, on the panel, in
the Web Admin and in the file name. System Update treats a test build as older
than its release, so these panels are offered the release.

## If something goes wrong

For an explicitly requested same-version S3 correction, return the existing
release to Draft, push the tested fix, then dispatch `firmware.yml` with
`repair_s3_release=vX.Y.Z`. The version must match `version.txt`. This uses the
normal CI compiler and packager for the S3 profiles, replaces only their
assets, verifies all P4 asset hashes remain unchanged, and publishes only
after verification. `s3-rebuild.json` records the exact source commit and hashes;
the existing Git tag remains unchanged. Device OTA must be field-tested before
using this maintenance path. Older installed downloaders may need one Web Admin
update, and devices already reporting the same version will not auto-upgrade.

If a successful, verified candidate run already produced the six S3 images,
reuse those files with `tools/repair-s3-release.mjs` without rebuilding.
Set `REPAIR_RELEASE`, `GITHUB_REPOSITORY`, `GITHUB_SHA` and `GITHUB_RUN_ID` to
the release, repository and original producing CI commit/run. Then dispatch
the documentation workflow on `main` to publish the current notes and assets.

- A failed run can simply be re-run from the Actions tab — asset upload uses
  `--clobber`, so re-runs are idempotent.
- Tag pushed but wrong/missing version bump? Fix `version.txt`, then move the
  tag: `git tag -f vX.Y.Z && git push -f origin vX.Y.Z` (the re-run rebuilds
  and re-uploads).
