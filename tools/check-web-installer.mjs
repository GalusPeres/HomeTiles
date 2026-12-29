// Walks the web installer's way for every board, up to the first byte it would
// write: with the site's own modules, the files the site serves and the names
// its release.json gives them. The docs workflow runs it before it publishes;
// a site on which one board cannot be installed does not go online (from
// v0.9.12 on the installer refused every first installation, #209).
//   node tools/check-web-installer.mjs <built site folder | https://site/>
import {createHash} from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import {pathToFileURL} from 'node:url';

const MODULES = ['installer-contract.mjs', 'device-profiles.mjs'];

// `read(name)` gives a file of the site as a Response, `contract` and
// `profiles` are the site's modules. One line per board and mode that fails.
export async function checkInstaller({read, contract, profiles, origin = 'https://site.example'}) {
  const indexUrl = new URL('firmware/latest/release.json', origin + '/');
  const index = await (await read('firmware/latest/release.json')).json();
  const failed = [];
  if (!index.devices?.length) failed.push('release.json names no board');
  for (const profile of profiles) {
    if (!index.partial && !index.devices.some(device => device.key === profile.key)) failed.push(`${profile.key}: not in release.json`);
  }
  for (const device of index.devices || []) {
    const profile = profiles.find(one => one.key === device.key);
    for (const mode of ['factory', 'update']) {
      try {
        const asset = device[mode];
        // As installer.mjs downloadFirmware() does it.
        const url = contract.resolveSameOriginAsset(indexUrl, asset.packed || asset.file, origin);
        const response = await read(url.pathname.slice(1));
        const bytes = asset.packed ? await contract.unpackGzip(response) : new Uint8Array(await response.arrayBuffer());
        if (bytes.length !== asset.size) throw new Error(`${bytes.length} bytes, not ${asset.size}`);
        if (createHash('sha256').update(bytes).digest('hex') !== asset.sha256) throw new Error('another SHA-256');
        contract.validateFirmwareDescriptor(bytes, profile.metadataDeviceKey || profile.key, mode === 'factory' ? 0x10000 : 0,
          {siliconVariant: profile.siliconVariant || '', allowLegacySilicon: profile.acceptsLegacyDescriptor === true, chipRevision: null});
        if (mode === 'factory' && !contract.buildFlashPlan('factory', bytes).parts.length) throw new Error('nothing to flash');
      } catch (error) {
        failed.push(`${device.key} ${mode === 'factory' ? 'first installation' : 'update'}: ${error.message}`);
      }
    }
  }
  return {tag: index.tag, boards: index.devices?.length || 0, failed};
}

if (import.meta.url === pathToFileURL(process.argv[1] || '').href) {
  const site = process.argv[2];
  if (!site) throw new Error('Usage: node tools/check-web-installer.mjs <built site folder | https://site/>');
  const online = /^https?:/.test(site);
  const read = async name => {
    if (!online) return new Response(fs.readFileSync(path.join(site, name)));
    const url = new URL(name, site.replace(/\/*$/, '/'));
    url.searchParams.set('t', String(Date.now()));  // past the site's cache
    const response = await fetch(url, {cache: 'no-store'});
    if (!response.ok) throw new Error(`${name}: HTTP ${response.status}`);
    return response;
  };
  // The site's modules import each other by their names, so they lie together.
  const folder = fs.mkdtempSync(path.join(os.tmpdir(), 'hometiles-installer-'));
  try {
    for (const name of MODULES) fs.writeFileSync(path.join(folder, name), await (await read(`assets/javascripts/${name}`)).text());
    const [contract, catalog] = await Promise.all(MODULES.map(name => import(pathToFileURL(path.join(folder, name)).href)));
    const {tag, boards, failed} = await checkInstaller({read, contract, profiles: catalog.DEVICE_PROFILES,
      origin: online ? new URL(site).origin : undefined});
    for (const line of failed) console.error(`FAIL ${line}`);
    console.log(`[web-installer] ${tag}: ${boards} boards, ${failed.length ? failed.length + ' ways do not work' : 'first installation and update work on every one'}`);
    if (failed.length) process.exitCode = 1;
  } finally {
    fs.rmSync(folder, {recursive: true, force: true});
  }
}
