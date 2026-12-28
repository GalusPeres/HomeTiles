// The prebuilt objects under tools/ (esp-hosted, FatFs, the CSI driver, TFLM)
// name the folders they were compiled in, and some of those names end up in
// the firmware. This puts a neutral path of the same length in their place, so
// no offset, section or symbol moves:
//   C:/Users/<name>/Documents/Arduino/... -> C:/build/________________________/...
// Run it after an object was built anew; test-no-private-paths.mjs checks it.
//   node tools/neutral-build-paths.mjs [--check] [file ...]   (default: every tracked .obj and .a)
import {spawnSync} from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..');
// The user's folder and what lies between it and the sources: a temporary
// folder or the Arduino folder.
const PRIVATE = /([A-Za-z]:([\\/]))Users[\\/][^\\/\0"' ]+[\\/](?:AppData[\\/]Local[\\/]Temp[\\/](?:[\w.-]+[\\/])*?scratchpad[\\/]|Documents[\\/]Arduino[\\/])?/g;

export function neutralPaths(data) {
  const text = data.toString('latin1');
  let count = 0;
  const neutral = text.replace(PRIVATE, (whole, drive, slash) => {
    const rest = whole.length - drive.length;
    ++count;
    // Shorter than "build/x/": fill the name alone.
    return drive + (rest >= 8 ? 'build' + slash + '_'.repeat(rest - 7) + slash : '_'.repeat(rest - 1) + slash);
  });
  return {count, data: Buffer.from(neutral, 'latin1')};
}

if (import.meta.url === pathToFileURL(process.argv[1] || '').href) {
  const args = process.argv.slice(2), check = args.includes('--check');
  const named = args.filter(arg => arg !== '--check');
  const files = named.length ? named : spawnSync('git', ['ls-files', '*.obj', '*.a'], {cwd: root, encoding: 'utf8'}).stdout
    .split('\n').filter(Boolean).map(file => path.join(root, file));
  let left = 0;
  for (const file of files) {
    const before = fs.readFileSync(file), {count, data} = neutralPaths(before);
    if (!count) continue;
    if (data.length !== before.length) throw new Error(`${file}: another length`);
    left += count;
    if (!check) fs.writeFileSync(file, data);
    console.log(`${path.relative(root, file)}: ${count} path(s)${check ? '' : ' replaced'}`);
  }
  if (check && left) process.exit(1);
}
