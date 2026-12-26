// The live demo's files: HomeTiles built for the browser (pc/), one folder per
// screen size. A release has them as one packed file, and the site takes that
// of the newest release that has it.
//   node website/demo.mjs pack <out.tar.gz>               packs the builds in pc/build
//   node website/demo.mjs add <site folder> [demo.tar.gz]   puts them and sw.js on a built site
import { createHash } from 'node:crypto';
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

import { ICONS, make } from '../pc/tools/demo-data.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.join(here, '..'), port = path.join(root, 'pc');
const ASSET = 'hometiles-demo.tar.gz';
const RELEASES = 'https://api.github.com/repos/GalusPeres/HomeTiles/releases?per_page=30';
const SIZES = Object.keys(ICONS);
const SCRIPTS = ['net.js', 'bridge.js', 'pictures.js', 'house.js', 'panel.js', 'http.js'];
const BUILT = ['hometiles.js', 'hometiles.wasm'];
const sha256 = (file) => createHash('sha256').update(fs.readFileSync(file)).digest('hex');

function run(tool, args, cwd) {
  const result = spawnSync(tool, args, { cwd, encoding: 'utf8', maxBuffer: 1 << 28 });
  if (result.status !== 0) throw new Error(`${tool} ${args.join(' ')} failed: ${result.error || result.stderr}`);
  return result.stdout;
}

function pack(out) {
  const work = fs.mkdtempSync(path.join(os.tmpdir(), 'hometiles-demo-'));
  const panel = path.join(work, 'panel');
  for (const size of SIZES) {
    const target = path.join(panel, size), built = path.join(port, 'build', 'web-' + size);
    fs.mkdirSync(target, { recursive: true });
    for (const name of SCRIPTS) fs.copyFileSync(path.join(port, 'web', name), path.join(target, name));
    for (const name of BUILT) fs.copyFileSync(path.join(built, name), path.join(target, name));
    fs.writeFileSync(path.join(target, 'demo.tar'), make(size));
    const page = fs.readFileSync(path.join(port, 'web', 'panel.html'), 'utf8').replace(/\r\n/g, '\n');
    fs.writeFileSync(path.join(target, 'panel.html'), page.replace('<script src="doku.js"></script>\n', ''));
  }
  // What the builds are made of, and under which terms.
  const licenses = path.join(panel, 'licenses');
  fs.mkdirSync(licenses);
  for (const [name, file] of [['HomeTiles.txt', path.join(root, 'LICENSE')], ['LVGL.txt', path.join(port, 'third_party/lvgl/LICENCE.txt')],
    ['ArduinoJson.txt', path.join(port, 'third_party/ArduinoJson/LICENSE.txt')], ['Helix-MP3-RPSL.txt', path.join(root, 'src/audio/helix_mp3/RPSL.txt')],
    ['Helix-MP3.txt', path.join(root, 'src/audio/helix_mp3/LICENSE.txt')], ['arduino-esp32-LGPL-2.1.txt', path.join(here, 'LGPL-2.1.txt')]]) {
    fs.copyFileSync(file, path.join(licenses, name));
  }
  const commit = run('git', ['rev-parse', 'HEAD'], root).trim();
  fs.writeFileSync(path.join(licenses, 'README.txt'), `HomeTiles in the browser: the same firmware, built with Emscripten from
https://github.com/GalusPeres/HomeTiles at commit ${commit}.
Its folder pc/ holds what stands between it and a browser, with the parts of
arduino-esp32 it uses (LGPL 2.1), and builds it: pc/README.md. LVGL,
ArduinoJson and mbedTLS come at the versions named in pc/tools/fetch-deps.sh.
`);
  fs.mkdirSync(path.dirname(path.resolve(out)), { recursive: true });
  run('tar', ['-czf', path.basename(out), '-C', work.replace(/\\/g, '/'), 'panel'], path.dirname(path.resolve(out)));
  fs.rmSync(work, { recursive: true });
  console.log(`[demo] ${out}: ${(fs.statSync(out).size / 1e6).toFixed(1)} MB`);
}

// The newest release's, checked against the checksum GitHub made of it.
async function download() {
  const headers = { Accept: 'application/vnd.github+json', 'User-Agent': 'HomeTiles-docs' };
  if (process.env.GITHUB_TOKEN) headers.Authorization = `Bearer ${process.env.GITHUB_TOKEN}`;
  const list = await fetch(RELEASES, { headers });
  if (!list.ok) throw new Error(`The releases: HTTP ${list.status}`);
  const release = (await list.json()).find((one) => !one.draft && !one.prerelease && one.assets.some((asset) => asset.name === ASSET));
  if (!release) throw new Error(`No release has ${ASSET}`);
  const { browser_download_url: url, digest } = release.assets.find((asset) => asset.name === ASSET);
  const answer = await fetch(url);
  if (!answer.ok) throw new Error(`The demo's files: HTTP ${answer.status} for ${url}`);
  const file = path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'hometiles-demo-')), 'demo.tar.gz');
  fs.writeFileSync(file, Buffer.from(await answer.arrayBuffer()));
  if (digest !== 'sha256:' + sha256(file)) throw new Error(`The demo's files of ${release.tag_name} failed their GitHub SHA-256 check`);
  console.log(`[demo] From ${release.tag_name}`);
  return file;
}

async function add(site, local) {
  const file = local || await download();
  fs.rmSync(path.join(site, 'panel'), { recursive: true, force: true });
  run('tar', ['-xzf', path.basename(file), '-C', path.resolve(site).replace(/\\/g, '/')], path.dirname(path.resolve(file)));
  for (const size of SIZES) for (const name of ['panel.html', ...SCRIPTS, ...BUILT, 'demo.tar']) {
    if (!fs.existsSync(path.join(site, 'panel', size, name))) throw new Error(`The demo has no ${size}/${name}`);
  }
  fs.copyFileSync(path.join(here, 'sw.js'), path.join(site, 'sw.js'));
  console.log(`[demo] ${SIZES.length} sizes on the site`);
}

const [what, first, second] = process.argv.slice(2);
if (what === 'pack' && first) pack(first);
else if (what === 'add' && first) await add(first, second);
else throw new Error('Usage: node website/demo.mjs pack <out.tar.gz> | add <site folder> [demo.tar.gz]');
