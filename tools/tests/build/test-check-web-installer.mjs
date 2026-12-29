// The check before the site goes online (tools/check-web-installer.mjs): it
// takes the names of release.json through the installer's own functions, so an
// installer that refuses the packed factory image stops the publication (#209:
// it was online for three days, no board could be installed for the first time).
import assert from 'node:assert/strict';
import {createHash} from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';
import {gzipSync} from 'node:zlib';
import {fileURLToPath} from 'node:url';
import {checkInstaller} from '../../check-web-installer.mjs';
import * as real from '../../../docs/assets/javascripts/installer-contract.mjs';

const root = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../../..');
const profiles = [{key: 'one'}, {key: 'two'}];
const image = text => Buffer.from(text.repeat(50));
const asset = (file, bytes, packed) => ({file, size: bytes.length, sha256: createHash('sha256').update(bytes).digest('hex'), ...(packed ? {packed: file + '.gz'} : {})});
const site = change => {
  const files = {}, devices = profiles.map(({key}) => {
    const factory = image(key + ' whole '), update = image(key + ' app ');
    files[`firmware/latest/${key}_factory.bin.gz`] = gzipSync(factory);
    files[`firmware/latest/${key}.bin`] = update;
    return {key, factory: asset(`${key}_factory.bin`, factory, true), update: asset(`${key}.bin`, update)};
  });
  const index = {tag: 'v1.2.3', devices};
  change?.(index, files);
  files['firmware/latest/release.json'] = Buffer.from(JSON.stringify(index));
  return async name => { if (!files[name]) throw new Error(`${name}: HTTP 404`); return new Response(files[name]); };
};
// The installer's own functions; only what reads a real firmware image is left out.
const contract = {...real, validateFirmwareDescriptor() {}, buildFlashPlan: () => ({parts: [1]})};
const check = (read, own = contract) => checkInstaller({read, contract: own, profiles});

assert.deepEqual(await check(site()), {tag: 'v1.2.3', boards: 2, failed: []});
// The installer of v0.9.12 and v0.9.13.
const old = {...contract, resolveSameOriginAsset(url, name) {
  if (!/^[A-Za-z0-9._-]+\.bin$/.test(name)) throw new Error('Unsafe firmware asset name.');
  return new URL(name, url);
}};
assert.deepEqual((await check(site(), old)).failed, ['one first installation: Unsafe firmware asset name.', 'two first installation: Unsafe firmware asset name.']);
assert.deepEqual((await check(site((index, files) => { delete files['firmware/latest/two.bin']; }))).failed, ['two update: firmware/latest/two.bin: HTTP 404']);
assert.deepEqual((await check(site((index, files) => { files['firmware/latest/one_factory.bin.gz'] = gzipSync(image('one other ')); }))).failed, ['one first installation: another SHA-256']);
assert.deepEqual((await check(site(index => { index.devices.pop(); }))).failed, ['two: not in release.json']);
assert.equal((await check(site(index => { index.devices = []; index.partial = true; }))).failed.length, 1, 'an empty list is no success');

// It runs on the finished site, right before the publication.
const workflow = fs.readFileSync(path.join(root, '.github/workflows/docs.yml'), 'utf8').replace(/\r\n/g, '\n');
const at = text => { const i = workflow.indexOf(text); assert.ok(i > 0, text); return i; };
assert.ok(at('prepare-web-installer.mjs --output site/firmware/latest') < at('run: node tools/check-web-installer.mjs site') &&
  at('run: node tools/check-web-installer.mjs site') < at('ghp-import --no-jekyll --push'), 'checked before it goes online');
console.log('ok - a site whose installer does not work for every board is not published');
