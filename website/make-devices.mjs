// The panels of the docs (docs/index.md, "Device Support") as start/devices.js
// for the start page: name, chip, size, resolution, status, shop link and the
// support note, so the site shows exactly what the docs say.
//   node website/make-devices.mjs           writes it
//   node website/make-devices.mjs --check   fails when it is out of date
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath, pathToFileURL } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const md = fs.readFileSync(path.resolve(here, '../docs/index.md'), 'utf8');

const text = (html) => html.replace(/<[^>]+>/g, '').replace(/&amp;/g, '&').replace(/&lt;/g, '<').replace(/&gt;/g, '>').trim();

// The support notes: <div class="ht-device-note" id="device-note-N" ...>.
const notes = new Map();
for (const m of md.matchAll(/<div class="ht-device-note" id="(device-note-\d+)"[^>]*>([\s\S]*?)<\/div>\s*(?=<div class="ht-device-note"|\n\n|$)/g)) {
  const body = m[2];
  const paragraphs = [...body.matchAll(/<p(?: class="([^"]*)")?>([\s\S]*?)<\/p>/g)];
  const note = paragraphs.filter((p) => p[1] !== 'ht-device-note-links').map((p) => text(p[2])).join(' ');
  const linkBlock = paragraphs.find((p) => p[1] === 'ht-device-note-links');
  const links = linkBlock ? [...linkBlock[2].matchAll(/<a href="([^"]+)">([^<]+)<\/a>/g)].map((a) => ({ href: a[1], text: a[2] })) : [];
  notes.set(m[1], { note, links });
}

const devices = [];
let chip = '';
for (const line of md.split('\n')) {
  const heading = /^### (ESP32-[A-Z0-9]+)/.exec(line);
  if (heading) { chip = heading[1]; continue; }
  if (!chip || !line.startsWith('| ') || line.startsWith('| Model') || line.startsWith('| ---')) continue;
  const cells = line.split(' | ').map((c) => c.replace(/^\| ?| ?\|$/g, '').trim());
  if (cells.length < 4) continue;
  const [name, display, state, link] = cells;
  const size = /^([\d.]+)" \/ (\d+)×(\d+)$/.exec(display);
  if (!size) continue;
  const status = text(state).split(/\s+/)[0];
  const noteId = /popovertarget="(device-note-\d+)"/.exec(state);
  const href = /\]\(([^)]+)\)/.exec(link);
  const extra = (noteId && notes.get(noteId[1])) || { note: '', links: [] };
  devices.push({ name, chip, inch: Number(size[1]), w: Number(size[2]), h: Number(size[3]), status,
    link: href ? href[1] : '', note: extra.note, links: extra.links });
}

// What can be flashed: the installer's profiles (docs installer,
// device-profiles.mjs), each one choosable on the site as in the installer.
// Each profile's board on the site (product), how its boards differ
// (variant: the version on the label or the ESP32-P4 revision) and its row
// in the docs table (size, resolution, status, product page). Every profile
// and every docs row must appear here: the script stops otherwise.
const { DEVICE_PROFILES } = await import(pathToFileURL(path.resolve(here, '../docs/assets/javascripts/device-profiles.mjs')).href);
const OLD = 'before v3.0', NEW = 'v3.1 or newer';
const MAP = {
  m5stacks_tab5: ['M5Stack Tab5', '', 'M5Stack Tab5'],
  waveshare_4b: ['Waveshare 4B / 86 Panel', OLD, 'Waveshare LCD-4B (P4)', 'Waveshare 86 Panel ETH-2RO'],
  waveshare_4b_rev3: ['Waveshare 4B / 86 Panel', NEW, 'Waveshare LCD-4B / 86 Panel (P4 v3.x)'],
  waveshare_touch_lcd_4_3: ['Waveshare Touch LCD 4.3', OLD, 'Waveshare LCD-4.3 (P4)'],
  waveshare_touch_lcd_4_3_rev3: ['Waveshare Touch LCD 4.3', NEW, 'Waveshare LCD-4.3 (P4 v3.x)'],
  waveshare_touch_lcd_5: ['Waveshare Touch LCD 5', OLD, 'Waveshare LCD-5 (P4 pre-v3)'],
  waveshare_touch_lcd_5_rev3: ['Waveshare Touch LCD 5', NEW, 'Waveshare LCD-5 (P4 v3.x)'],
  waveshare_touch_lcd_8: ['Waveshare Touch LCD 8', OLD, 'Waveshare LCD-8 (P4)'],
  waveshare_touch_lcd_8_rev3: ['Waveshare Touch LCD 8', NEW, 'Waveshare LCD-8 (P4 v3.x)'],
  guition_jc8012p4a1: ['Guition JC8012P4A1', 'V1', 'Guition JC8012P4A1 V1'],
  guition_jc8012p4a1_v2: ['Guition JC8012P4A1', 'V2', 'Guition JC8012P4A1 V2'],
  guition_jc8012p4a1_v3: ['Guition JC8012P4A1', 'V3', 'Guition JC8012P4A1 V3'],
  guition_esp32_4848s040: ['Guition ESP32-4848S040C_I', '', 'Guition ESP32-4848S040C_I'],
  waveshare_touch_lcd_7: ['Waveshare Touch LCD 7', OLD, 'Waveshare LCD-7 (P4)'],
  waveshare_touch_lcd_7_rev3: ['Waveshare Touch LCD 7', NEW, 'Waveshare LCD-7 (P4 v3.x)'],
  waveshare_touch_lcd_10_1: ['Waveshare Touch LCD 10.1', OLD, 'Waveshare LCD-10.1 (P4)'],
  waveshare_touch_lcd_10_1_rev3: ['Waveshare Touch LCD 10.1', NEW, 'Waveshare LCD-10.1 (P4 v3.x)'],
  guition_jc1060p470c: ['Guition JC1060P470C', 'V1', 'Guition JC1060P470C V1'],
  guition_jc1060p470c_v2: ['Guition JC1060P470C', 'V2 (New Panel)', 'Guition JC1060P470C V2'],
  guition_jc1060p470c_v3: ['Guition JC1060P470C', 'V3', 'Guition JC1060P470C V3'],
  waveshare_touch_lcd_7b: ['Waveshare Touch LCD 7B / 7B-C', OLD, 'Waveshare 7B/7B-C (P4 pre-v3)'],
  waveshare_touch_lcd_7b_rev3: ['Waveshare Touch LCD 7B / 7B-C', NEW, 'Waveshare 7B/7B-C (P4 v3.x)'],
  guition_jc1060f570c: ['Guition JC1060F570C', '', 'Guition JC1060F570C'],
  guition_jc4880p443_portrait: ['Guition JC4880P443', OLD, 'Guition JC4880P443'],
  guition_jc4880p443_portrait_rev3: ['Guition JC4880P443', NEW, 'Guition JC4880P443 (P4 v3.x)'],
  waveshare_s3_touch_lcd_4: ['Waveshare ESP32-S3 Touch LCD 4 (Rev 4.0)', '', 'Waveshare LCD-4 Rev 4.0 (S3)'],
  waveshare_s3_touch_lcd_5b: ['Waveshare ESP32-S3 Touch LCD 5B', '', 'Waveshare LCD-5B (S3)'],
  waveshare_s3_touch_lcd_7: ['Waveshare ESP32-S3 Touch LCD 7', '', 'Waveshare LCD-7 (S3)'],
  waveshare_s3_touch_lcd_7b: ['Waveshare ESP32-S3 Touch LCD 7B', '', 'Waveshare LCD-7B (S3)'],
  waveshare_s3_touch_lcd_4b: ['Waveshare ESP32-S3 Touch LCD 4B', '', 'Waveshare LCD-4B (S3)'],
  golden_security_gs_t3e_v2: ['Golden Security GS-T3E', 'v2 (PCB v2.3)', 'Golden Security GS-T3E v2'],
  golden_security_gs_t3e_v24: ['Golden Security GS-T3E', 'v2.4 (PCB v2.4)', 'Golden Security GS-T3E v2.4'],
  // Board versions first (V1.0 has another WiFi wiring), then the newer chip.
  elecrow_crowpanel_10_1_v10: ['Elecrow CrowPanel Advanced 10.1', 'V1.0', 'Elecrow CrowPanel Advanced 10.1 V1.0'],
  elecrow_crowpanel_10_1: ['Elecrow CrowPanel Advanced 10.1', 'V1.1+', 'Elecrow CrowPanel Advanced 10.1'],
  elecrow_crowpanel_10_1_rev3: ['Elecrow CrowPanel Advanced 10.1', NEW, 'Elecrow CrowPanel Advanced 10.1 (P4 v3.x)'],
  btt_panda_touch: ['BIGTREETECH Panda Touch', '', 'BIGTREETECH Panda Touch'],
  panlee_zx3d95ce01s: ['Panlee ZX3D95CE01S', '', 'Panlee ZX3D95CE01S'],
  avatto_ha_xs01: ['AVATTO HA-XS01', '', 'AVATTO HA-XS01'],
};
const used = new Set();
const profiles = DEVICE_PROFILES.map((profile) => {
  const entry = MAP[profile.key];
  if (!entry) throw new Error('No site entry for the installer profile ' + profile.key);
  const [product, variant, ...rows] = entry;
  const docs = rows.map((name) => devices.find((d) => d.name === name));
  if (docs.some((d) => !d)) throw new Error('No docs row ' + rows.join(' / ') + ' for ' + profile.key);
  rows.forEach((name) => used.add(name));
  const row = docs[0];
  return { key: profile.key, label: profile.label, check: profile.hardwareCheck, product, variant,
    chip: row.chip, inch: row.inch, w: row.w, h: row.h, status: row.status, link: docs.map((d) => d.link).find(Boolean) || '' };
});
const unused = devices.filter((d) => !used.has(d.name)).map((d) => d.name);
if (unused.length) throw new Error('Docs rows without an installer profile: ' + unused.join(', '));
if (Object.keys(MAP).length !== DEVICE_PROFILES.length) throw new Error('The site lists profiles the installer does not have');

const target = path.join(here, 'start/devices.js');
const made = '// Made by website/make-devices.mjs from docs/index.md and the installer\'s device-profiles.mjs.\n' +
  'const DEVICES = ' + JSON.stringify(devices) + ';\nconst PROFILES = ' + JSON.stringify(profiles) + ';\n';
if (process.argv.includes('--check')) {
  if (fs.readFileSync(target, 'utf8').replace(/\r\n/g, '\n') !== made) throw new Error('website/start/devices.js is out of date: node website/make-devices.mjs');
} else fs.writeFileSync(target, made);
console.log(devices.length + ' docs rows, ' + profiles.length + ' installer profiles');
