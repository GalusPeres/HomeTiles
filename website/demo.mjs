// The live demo's files: HomeTiles built for the browser, one folder per
// screen size. They are built outside this repository (its browser port) and
// come onto the site as one packed file, named and pinned in demo.json.
//   node website/demo.mjs pack <port folder> <out.tar.gz>   packs the builds, writes demo.json's checksum
//   node website/demo.mjs add <site folder> [demo.tar.gz]   puts them and sw.js on a built site
import { createHash } from 'node:crypto';
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const manifest = path.join(here, 'demo.json');
const SIZES = ['1280x800', '1024x600', '1280x720', '800x480', '720x720', '480x480', '480x800'];
const SCRIPTS = ['net.js', 'bridge.js', 'pictures.js', 'house.js', 'panel.js', 'http.js'];
const BUILT = ['hometiles.js', 'hometiles.wasm', 'demo.tar'];
const sha256 = (file) => createHash('sha256').update(fs.readFileSync(file)).digest('hex');

function run(tool, args, cwd) {
  const result = spawnSync(tool, args, { cwd, encoding: 'utf8', maxBuffer: 1 << 28 });
  if (result.status !== 0) throw new Error(`${tool} ${args.join(' ')} failed: ${result.error || result.stderr}`);
  return result.stdout;
}

function pack(port, out) {
  const work = fs.mkdtempSync(path.join(os.tmpdir(), 'hometiles-demo-'));
  const root = path.join(work, 'panel');
  for (const size of SIZES) {
    const target = path.join(root, size), built = path.join(port, 'build', 'web-' + size);
    fs.mkdirSync(target, { recursive: true });
    for (const name of SCRIPTS) fs.copyFileSync(path.join(port, 'web', name), path.join(target, name));
    for (const name of BUILT) fs.copyFileSync(path.join(built, name), path.join(target, name));
    const page = fs.readFileSync(path.join(port, 'web', 'panel.html'), 'utf8').replace(/\r\n/g, '\n');
    fs.writeFileSync(path.join(target, 'panel.html'), page.replace('<script src="doku.js"></script>\n', ''));
  }
  // What the builds are made of, and under which terms.
  const licenses = path.join(root, 'licenses');
  fs.mkdirSync(licenses);
  const ht = path.join(port, 'hometiles');
  for (const [name, file] of [['HomeTiles.txt', path.join(ht, 'LICENSE')], ['LVGL.txt', path.join(port, 'third_party/lvgl/LICENCE.txt')],
    ['ArduinoJson.txt', path.join(port, 'third_party/ArduinoJson/LICENSE.txt')], ['Helix-MP3-RPSL.txt', path.join(ht, 'src/audio/helix_mp3/RPSL.txt')],
    ['Helix-MP3.txt', path.join(ht, 'src/audio/helix_mp3/LICENSE.txt')], ['arduino-esp32-LGPL-2.1.txt', path.join(here, 'LGPL-2.1.txt')]]) {
    fs.copyFileSync(file, path.join(licenses, name));
  }
  // The port's source: HomeTiles itself, LVGL and ArduinoJson are on GitHub at
  // the commits named in it.
  run('git', ['archive', '--format=tar.gz', '-o', path.join(licenses, 'browser-port-source.tar.gz'), 'HEAD'], port);
  const submodules = run('git', ['submodule', 'status'], port).trim().split('\n').map((line) => line.trim().split(' ').slice(0, 2).reverse().join(' '));
  // The port may use a commit of its own; its change has the same subject here.
  const subjects = run('git', ['log', '-2', '--format=%s'], ht).trim().split('\n');
  fs.writeFileSync(path.join(licenses, 'README.txt'), `HomeTiles in the browser: the same firmware, built with Emscripten.
Its source is browser-port-source.tar.gz beside this file; it holds the parts of
arduino-esp32 it uses (LGPL 2.1) and builds with these at these commits:
${submodules.join('\n')}
  hometiles               https://github.com/GalusPeres/HomeTiles
                          "${subjects[0]}", right after "${subjects[1]}"
  third_party/ArduinoJson https://github.com/bblanchon/ArduinoJson
  third_party/lvgl        https://github.com/lvgl/lvgl
`);
  fs.mkdirSync(path.dirname(path.resolve(out)), { recursive: true });
  run('tar', ['-czf', path.basename(out), '-C', work.replace(/\\/g, '/'), 'panel'], path.dirname(path.resolve(out)));
  fs.rmSync(work, { recursive: true });
  const known = JSON.parse(fs.readFileSync(manifest, 'utf8'));
  fs.writeFileSync(manifest, JSON.stringify({ ...known, sha256: sha256(out) }, null, 2) + '\n');
  console.log(`[demo] ${out}: ${(fs.statSync(out).size / 1e6).toFixed(1)} MB`);
}

async function add(site, local) {
  const { url, sha256: wanted } = JSON.parse(fs.readFileSync(manifest, 'utf8'));
  let file = local;
  if (!file) {
    const answer = await fetch(url);
    if (!answer.ok) throw new Error(`The demo's files: HTTP ${answer.status} for ${url}`);
    file = path.join(fs.mkdtempSync(path.join(os.tmpdir(), 'hometiles-demo-')), 'demo.tar.gz');
    fs.writeFileSync(file, Buffer.from(await answer.arrayBuffer()));
  }
  const found = sha256(file);
  if (found !== wanted) throw new Error(`The demo's files do not match demo.json: ${found}`);
  fs.rmSync(path.join(site, 'panel'), { recursive: true, force: true });
  run('tar', ['-xzf', path.basename(file), '-C', path.resolve(site).replace(/\\/g, '/')], path.dirname(path.resolve(file)));
  for (const size of SIZES) for (const name of ['panel.html', ...SCRIPTS, ...BUILT]) {
    if (!fs.existsSync(path.join(site, 'panel', size, name))) throw new Error(`The demo has no ${size}/${name}`);
  }
  fs.copyFileSync(path.join(here, 'sw.js'), path.join(site, 'sw.js'));
  console.log(`[demo] ${SIZES.length} sizes on the site`);
}

const [what, first, second] = process.argv.slice(2);
if (what === 'pack' && first && second) pack(path.resolve(first), second);
else if (what === 'add' && first) await add(first, second);
else throw new Error('Usage: node website/demo.mjs pack <port folder> <out.tar.gz> | add <site folder> [demo.tar.gz]');
