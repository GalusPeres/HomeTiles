// A diagnostic build must raise the Arduino core debug level without touching
// source code or any other build parameter.
//
// CORE_DEBUG_LEVEL comes from the DebugLevel FQBN menu option, which
// platform.txt renders as -DCORE_DEBUG_LEVEL={build.code_debug} inside
// build.extra_flags. build.extra_flags is appended after compiler.c/cpp
// .extra_flags, so an --extra-define CORE_DEBUG_LEVEL=N is always overridden
// (last -D wins). The only source-free way to raise the level is therefore to
// rewrite that one FQBN token, leaving partition scheme, flash mode/size,
// PSRAM, core and upload options untouched.
//
// A different CORE_DEBUG_LEVEL compiles different objects, so the diagnostic
// build also needs its own build cache and output directory; otherwise stale
// objects from the release cache could be reused.
import assert from 'node:assert/strict';
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const read = (relativePath) =>
  fs.readFileSync(path.join(root, relativePath), 'utf8').replaceAll('\r\n', '\n');

const localBuild = read('tools/build-firmware-local.sh');

// The option is parsed into DEBUG_LEVEL.
assert.match(
  localBuild,
  /--debug-level\)\s*\n\s*DEBUG_LEVEL="\$2"; shift 2 ;;/,
  'the local build accepts --debug-level LEVEL'
);
assert.match(localBuild, /^DEBUG_LEVEL=""$/m, 'DEBUG_LEVEL defaults to empty');

// Only levels the esp32 core actually defines are accepted.
assert.match(
  localBuild,
  /case "\$DEBUG_LEVEL" in\s*\n\s*none\|error\|warn\|info\|debug\|verbose\)/,
  'the debug level is validated against the core menu values'
);
assert.match(
  localBuild,
  /Invalid debug level: \$DEBUG_LEVEL/,
  'an unknown debug level is rejected'
);

// The FQBN rewrite must match only the DebugLevel token. A bash glob
// replacement would let a trailing * cross the separating commas and drop
// every following menu option, so the rewrite is a sed expression anchored on
// the neighbouring commas, plus a comparison of the remaining options.
assert.match(
  localBuild,
  /new_fqbn="\$\(printf '%s' "\$fqbn" \|\s*\n\s*sed -E "s\/\(\^\|,\)DebugLevel=\[\^,\]\*\(,\|\\\$\)\/\\1DebugLevel=\$DEBUG_LEVEL\\2\/"\)"/,
  'only the DebugLevel FQBN token is rewritten'
);
assert.match(
  localBuild,
  /\[\[ "\$fqbn" == \*DebugLevel=\* \]\]/,
  'the FQBN is checked for a DebugLevel option before rewriting it'
);
assert.match(
  localBuild,
  /\[\[ "\$new_fqbn" == \*"DebugLevel=\$DEBUG_LEVEL"\* \]\]/,
  'the rewritten FQBN is verified to carry the requested level'
);
assert.match(
  localBuild,
  /\[\[ "\$old_rest" == "\$new_rest" \]\]/,
  'the rewrite is rejected if any other FQBN option changed'
);
assert.doesNotMatch(
  localBuild,
  /PartitionScheme=|FlashMode=|FlashSize=|PSRAM=|CPUFreq=/,
  'the local build must not override any other FQBN menu option'
);

// Diagnostic builds get separate cache and output directories, and the release
// naming stays unchanged when no debug level is requested.
assert.match(
  localBuild,
  /DEBUG_SUFFIX="-debug-\$DEBUG_LEVEL"/,
  'the debug level names a distinct cache/output suffix'
);
assert.match(
  localBuild,
  /BUILD_PATH="\$HOME\/\.cache\/arduino\/hometiles-lvgl96-\$\{PROFILE\}\$\{SUFFIX\}\$\{DEBUG_SUFFIX\}"/,
  'the build cache is suffixed with the debug level'
);
assert.match(
  localBuild,
  /OUTPUT_DIR="\$REPO_ROOT\/build\/local-safe-\$PROFILE\$DEBUG_SUFFIX"/,
  'the default output directory is suffixed with the debug level'
);

// The summary reports which level was compiled.
assert.match(
  localBuild,
  /echo "DebugLevel: \$DEBUG_LEVEL"/,
  'the build summary reports the debug level'
);

// No source code may be edited by the build script; it only passes flags.
assert.doesNotMatch(
  localBuild,
  /-DCORE_DEBUG_LEVEL=/,
  'the level is set through the FQBN, not through an extra compiler define'
);

// Functional check: run the real --print-fqbn path and prove that only the
// DebugLevel token differs from sketch.yaml. A greedy match would silently
// drop PSRAM, the partition scheme and every other following option, which
// this comparison would catch.
const sketch = read('sketch.yaml');
const profileBlock = sketch.match(
  /^  waveshare_s3_touch_lcd_7:\n([\s\S]*?)(?=\n  [a-z][a-z0-9_]*:\n)/m
);
assert.ok(profileBlock, 'the Waveshare S3 7" profile is present in sketch.yaml');
const sketchFqbn = profileBlock[1].match(/^    fqbn: (.*)$/m);
assert.ok(sketchFqbn, 'the profile records an FQBN');

const localBuildPath = path.join(root, 'tools/build-firmware-local.sh');
const runFqbn = (extraArgs) => {
  const result = spawnSync('bash', [localBuildPath, '--print-fqbn', ...extraArgs], {
    encoding: 'utf8',
  });
  if (result.error && result.error.code === 'ENOENT') return null;
  assert.equal(result.status, 0, result.stderr);
  return result.stdout.trim();
};

const releaseFqbn = runFqbn([]);
if (releaseFqbn === null) {
  console.log('SKIP: bash is not available for the FQBN functional check.');
  process.exit(0);
}
assert.equal(releaseFqbn, sketchFqbn[1], 'without --debug-level the FQBN is unchanged');

const verboseFqbn = runFqbn(['--debug-level', 'verbose']);
assert.equal(
  verboseFqbn,
  sketchFqbn[1].replace(/(^|,)DebugLevel=[^,]*/, (_, start) => `${start}DebugLevel=verbose`),
  'the verbose FQBN differs from sketch.yaml only in the DebugLevel token'
);
assert.match(verboseFqbn, /(^|,)DebugLevel=verbose(,|$)/);
for (const option of [
  'UploadSpeed=921600',
  'USBMode=hwcdc',
  'CDCOnBoot=cdc',
  'CPUFreq=240',
  'FlashMode=qio',
  'FlashSize=16M',
  'PartitionScheme=custom',
  'PSRAM=opi',
  'LoopCore=1',
  'EventsCore=1',
  'EraseFlash=none',
  'JTAGAdapter=default',
  'ZigbeeMode=default',
]) {
  assert.ok(verboseFqbn.includes(option), `the verbose FQBN keeps ${option}`);
}

console.log('Debug level override rewrites only the DebugLevel FQBN token and keeps a separate cache.');
