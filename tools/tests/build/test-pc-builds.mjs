// HomeTiles without a panel (pc/): the website's live demo and the Windows
// program are built with every release (user 2026-12-26). They never hold it
// up, the website gets them from the release, and the libraries are the
// versions the panels use.
import assert from 'node:assert/strict';
import fs from 'node:fs';
import { fileURLToPath } from 'node:url';
import { spawnSync } from 'node:child_process';
import { ICONS, make } from '../../../pc/tools/demo-data.mjs';

const root = new URL('../../../', import.meta.url);
const read = (file) => fs.readFileSync(new URL(file, root), 'utf8').replace(/\r\n/g, '\n');
const workflow = read('.github/workflows/firmware.yml');
const job = (name) => { const at = workflow.indexOf(`\n  ${name}:\n`); assert.ok(at > 0, name); const rest = workflow.slice(at + 3); const end = rest.search(/\n  [a-z0-9-]+:\n/); return end < 0 ? rest : rest.slice(0, end); };

// A tag and a full manual run build every size, `pc` as the board only these.
const pc = job('pc');
const sizes = Object.keys(ICONS);
assert.match(pc, /if: \$\{\{ !inputs\.repair_s3_release && \(!inputs\.board \|\| inputs\.board == 'pc'\) \}\}/);
const listed = pc.match(/\|\| '(\[[^']+\])'\) \}\}/)[1];
assert.deepEqual(JSON.parse(listed).sort(), [...sizes].sort());
assert.match(read('pc/tools/package-windows.sh'), new RegExp(`^sizes="${JSON.parse(listed).join(' ')}"$`, 'm'));
assert.match(job('toolchain'), /if \[ "\$\{BOARD\}" != "pc" \] && \{/);
// Its name is the test build's, except in a release.
for (const name of ['pc', 'pc-package']) assert.match(job(name), /TEST_BUILD: \$\{\{ !startsWith\(github\.ref, 'refs\/tags\/'\) && 'ON' \|\| '' \}\}/, name);
assert.match(job('pc-package'), /needs: pc\n/);

// Released without them when they fail, but with them before the docs.
const release = job('release');
assert.match(release, /needs: \[build, pc-package\]/);
assert.match(release, /if: \$\{\{ !cancelled\(\) && [^\n]*needs\.build\.result == 'success' \}\}/);
for (const step of ['Download the live demo and the Windows program', 'Upload the live demo and the Windows program']) {
  assert.match(release, new RegExp(`- name: ${step}\\n        if: needs\\.pc-package\\.result == 'success'\\n`), step);
}
assert.ok(release.indexOf('- name: Upload the live demo') < release.indexOf('gh workflow run docs.yml'));
const packed = job('pc-package');
assert.match(packed, /build\/pc-release\/hometiles-demo\.tar\.gz/);
assert.match(packed, /build\/pc-release\/HomeTiles-Windows\.zip/);
assert.match(read('website/demo.mjs'), /const ASSET = 'hometiles-demo\.tar\.gz';/);
assert.match(read('docs/windows.md'), /https:\/\/github\.com\/GalusPeres\/HomeTiles\/releases\/latest\/download\/HomeTiles-Windows\.zip/);
assert.match(read('website/start/index.html'), /<div class="f-foot">[^\n]*<a class="f-link" href="windows\/">/);

// The panels' versions of LVGL and ArduinoJson.
const deps = read('pc/tools/fetch-deps.sh'), sketch = read(fs.existsSync(new URL('sketch.yaml', root)) ? 'sketch.yaml' : 'sketch.yaml.hometiles-local-build');
for (const [library, tag] of [['lvgl', /lvgl\.git v([\d.]+)/], ['ArduinoJson', /ArduinoJson\.git v([\d.]+)/]]) {
  assert.ok(sketch.includes(`- ${library} (${deps.match(tag)[1]})`), library);
}
// Everything it replaces or changes a line of is still there.
for (const file of read('pc/platform/replaced.txt').split('\n').filter((line) => line && !line.startsWith('#'))) {
  assert.ok(fs.existsSync(new URL(file, root)), file);
}
for (const [, wait] of read('pc/CMakeLists.txt').matchAll(/"(k\w+Ms = \d+)"/g)) {
  assert.ok(['src/network/network_manager.cpp', 'src/ui/tabs/tiles/tab_tiles_unified.cpp'].some((file) => read(file).includes(`static constexpr uint32_t ${wait};`)), wait);
}
for (const [, line] of read('pc/CMakeLists.txt').matchAll(/set\(VIEW_OLD_\d "([^"]+)"\)/g)) {
  assert.ok(read('src/ui/navigation/view_navigation.cpp').includes(line), line);
}

// The demo's data: a tar file with the dashboards and the icons of that size.
for (const [size, px] of Object.entries(ICONS)) {
  const tar = make(size).toString('latin1');
  assert.ok(tar.length % 512 === 0 && tar.includes(`./files/_mdi_icons_${px}.bin\0`) && tar.includes('./files/_tile_grids/f00000_v7.bin\0'), size);
}
// The picture of a page that follows the finger, against the panels' rules.
const picture = spawnSync(process.execPath, [fileURLToPath(new URL('pc/tests/page_slide_test.mjs', root))], { encoding: 'utf8' });
assert.equal(picture.status, 0, picture.stdout + picture.stderr);
console.log(`PC builds: ${sizes.length} sizes with every release, the website takes them from there`);

// The demo's pages move along with the finger from the start (user 2026-12-26);
// on a panel that stays off until it is switched on.
{
  const tar = make('480x480').toString('latin1');
  const at = tar.indexOf('./nvs/tab5_config/page_follow\0');
  assert.ok(at > 0 && at === tar.lastIndexOf('./nvs/tab5_config/page_follow\0'), 'once');
  assert.equal(tar.slice(at + 512, at + 514), '\x01\x01', 'on, kept as sw_home is');
}
// On a phone the demo keeps the panel chosen in step 1, however it is held (it
// changed to an upright one without page tabs), and both badges of the README
// lead to the top of the page, where the panel is chosen.
const startPage = read('website/start/index.html');
assert.doesNotMatch(startPage, /UPRIGHT|phoneFormat/);
assert.match(startPage, /if \(phone && isFull\(\)\) \{\s*clearTimeout\(stopTimer\);\s*opened = true;\s*if \(!panel\) start\(format\);/);
assert.doesNotMatch(read('README.md'), /github\.io\/#flash/);
