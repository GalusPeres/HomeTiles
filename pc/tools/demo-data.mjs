// The demo dashboards of the browser build, one panel's data folder per screen
// size (web/panel.js unpacks it as demo.tar). demo/<size>.tar.gz holds it
// without the icon file, which is nearly all of it and comes from HomeTiles'
// own generator.
//   node pc/tools/demo-data.mjs make <size> <demo.tar>   puts both together
//   node pc/tools/demo-data.mjs save [builds folder]     keeps the dashboards
//     that web/seed.html prepared (build/web-<size>/demo.tar)
import { execFileSync } from 'node:child_process';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';
import { gunzipSync, gzipSync } from 'node:zlib';

const port = path.join(path.dirname(fileURLToPath(import.meta.url)), '..');
// The icons' height on each screen (src/devices/*, UI_ICON_PX).
export const ICONS = { '1280x800': 48, '1280x720': 48, '1024x600': 40, '800x480': 32, '720x720': 48, '480x480': 32, '480x800': 32 };

const BLOCK = 512;
const text = (block, at, length) => block.subarray(at, at + length).toString('latin1').replace(/\0.*$/s, '');
function* entries(tar) {
  for (let at = 0; at + BLOCK <= tar.length && tar[at];) {
    const size = parseInt(text(tar, at + 124, 12), 8) || 0;
    const next = at + BLOCK + Math.ceil(size / BLOCK) * BLOCK;
    yield { name: text(tar, at, 100), bytes: tar.subarray(at, next) };
    at = next;
  }
}
function file(name, content) {
  const head = Buffer.alloc(BLOCK);
  head.write(name, 0, 'latin1');
  head.write('0000644\0' + '0000000\0'.repeat(2) + content.length.toString(8).padStart(11, '0') + '\0' + '00000000000\0' + ' '.repeat(8) + '0', 100, 'latin1');
  head.write('ustar\0' + '00', 257, 'latin1');
  head.write(head.reduce((sum, byte) => sum + byte, 0).toString(8).padStart(6, '0') + '\0 ', 148, 'latin1');
  return Buffer.concat([head, content, Buffer.alloc((BLOCK - content.length % BLOCK) % BLOCK)]);
}
const tarOf = (parts) => Buffer.concat([...parts, Buffer.alloc(2 * BLOCK)]);

let icons = '';
function iconFile(px) {
  if (!icons) {
    icons = fs.mkdtempSync(path.join(os.tmpdir(), 'hometiles-icons-'));
    process.on('exit', () => fs.rmSync(icons, { recursive: true, force: true }));
    execFileSync(process.execPath, [path.join(port, '../tools/generate-icon-files.mjs'), '--files-only', '--out', icons]);
  }
  return fs.readFileSync(path.join(icons, `hometiles-icons-${px}.bin`));
}

export function make(size) {
  const px = ICONS[size];
  if (!px) throw new Error('No demo for ' + size);
  const data = gunzipSync(fs.readFileSync(path.join(port, 'demo', size + '.tar.gz')));
  // Pages move along with the finger from the start here, for everyone who only
  // wants to try it out (user 2026-12-26); on a panel it stays off until it is
  // switched on. A bool as the port keeps it.
  const slides = './nvs/tab5_config/page_follow';
  const kept = [...entries(data)].filter((entry) => entry.name !== slides);
  return tarOf([...kept.map((entry) => entry.bytes), file(slides, Buffer.from([1, 1])), file(`./files/_mdi_icons_${px}.bin`, iconFile(px))]);
}

function save(builds) {
  fs.mkdirSync(path.join(port, 'demo'), { recursive: true });
  for (const size of Object.keys(ICONS)) {
    const from = path.join(builds, 'web-' + size, 'demo.tar');
    if (!fs.existsSync(from)) throw new Error(from + ' is missing');
    const kept = [...entries(fs.readFileSync(from))].filter((entry) => !/\/_mdi_icons_\d+\.bin$/.test(entry.name));
    const packed = gzipSync(tarOf(kept.map((entry) => entry.bytes)), { level: 9 });
    fs.writeFileSync(path.join(port, 'demo', size + '.tar.gz'), packed);
    console.log(`demo/${size}.tar.gz: ${kept.length} entries, ${packed.length} bytes`);
  }
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const [what, first, second] = process.argv.slice(2);
  if (what === 'make' && second) fs.writeFileSync(second, make(first));
  else if (what === 'save') save(path.resolve(first || path.join(port, 'build')));
  else throw new Error('Usage: node pc/tools/demo-data.mjs make <size> <demo.tar> | save [builds folder]');
}
