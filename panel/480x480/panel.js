// The panel's page (panel.html): runs HomeTiles, copies the changed part of
// its picture to the canvas once per animation frame (platform/web/
// output_web.cpp) and reports the pointer. A demo page shows it in a frame.
//
// The panel's data folder lives in the browser (IndexedDB), one per screen
// size: what a visitor changes stays until they reset it. A new one starts
// from demo.tar, a panel's data folder with the demo dashboard.
'use strict';

const here = new URL('.', document.currentScript.src);
const format = here.pathname.split('/').filter(Boolean).pop() || 'panel';
// The docs' Tiles page (panel.html?doku=1, web/doku.js) runs a panel with the
// docs dashboard (doku.tar): a folder per tile type, in a data folder of its
// own beside the demo panel's.
const docs = new URLSearchParams(location.search).has('doku');
const dataDir = '/data-' + format + (docs ? '-doku' : '');
// Seeding (web/seed.html): a fresh folder from base.tar in memory only; the
// seed page imports the demo dashboard and takes the folder as demo.tar.
const seeding = new URLSearchParams(location.search).has('seed');
const canvas = document.getElementById('panel');
const context = canvas.getContext('2d');
const logLines = [];
let resetting = false;

// Each line with the seconds since the page started, for the start's timing.
function log(text) {
  logLines.push((performance.now() / 1000).toFixed(2).padStart(6) + ' ' + String(text));
  if (logLines.length > 600) logLines.shift();
}
// The demo Bridge and home log with console; keep those lines too.
for (const level of ['log', 'warn', 'error']) {
  const original = console[level].bind(console);
  console[level] = (...args) => { log(args.join(' ')); original(...args); };
}
window.htLog = logLines;

function tellParent(type, extra = {}) {
  if (window.parent !== window) window.parent.postMessage({ source: 'hometiles-panel', type, format, ...extra }, location.origin);
}

// Read by hometiles.js.
var Module = {
  print: log,
  printErr: log,
  preRun: [mountData],
  onRuntimeInitialized: start,
  onAbort: (what) => tellParent('stopped', { text: String(what) }),
  htNet: () => panelNet.pump(),
  htRestart: () => restart(),
  htBridgeMessage: (...args) => demoBridge.message(...args),
  mainScriptUrlOrBlob: new URL('hometiles.js', here).href,
  locateFile: (path) => new URL(path, here).href,
};

if (!window.crossOriginIsolated || typeof SharedArrayBuffer === 'undefined') {
  tellParent('unsupported', { secure: window.isSecureContext, isolated: window.crossOriginIsolated });
}

// ---- The data folder ----

let demoData = null;
function unpack(bytes, root) {
  const FS = Module.FS, text = new TextDecoder();
  const field = (at, length) => text.decode(bytes.subarray(at, at + length)).replace(/\0[\s\S]*$/, '');
  for (let at = 0; at + 512 <= bytes.length;) {
    const name = field(at, 100);
    if (!name) break;
    const size = parseInt(field(at + 124, 12), 8) || 0;
    const type = String.fromCharCode(bytes[at + 156] || 48);
    const prefix = field(at + 345, 155);
    const path = (root + '/' + (prefix ? prefix + '/' : '') + name.replace(/^\.\//, '')).replace(/\/$/, '');
    if (type === '5') FS.mkdirTree(path);
    else if (type === '0') {
      FS.mkdirTree(path.slice(0, path.lastIndexOf('/')));
      FS.writeFile(path, bytes.subarray(at + 512, at + 512 + size));
    }
    at += 512 + Math.ceil(size / 512) * 512;
  }
}

function mountData() {
  const FS = Module.FS;
  Module.ENV.HOMETILES_DATA = dataDir;
  FS.mkdir(dataDir);
  if (seeding) {
    if (demoData) unpack(demoData, dataDir);
    return;
  }
  FS.mount(Module.IDBFS, { autoPersist: true }, dataDir);
  Module.addRunDependency('panel-data');
  FS.syncfs(true, (error) => {
    // Whatever happens here, HomeTiles starts afterwards.
    try {
      prepareData(error);
    } catch (problem) {
      log('[Page] The stored panel could not be prepared: ' + problem);
    }
    Module.removeRunDependency('panel-data');
  });
}

function prepareData(error) {
  const FS = Module.FS;
  if (error) log('[Page] The stored panel could not be read: ' + error);
  // A stored panel from other demo data (an older demo, or one that started
  // before this size had its data) starts again from this one. Which demo
  // data it came from is kept in its own folder (beside files/ and nvs/,
  // which HomeTiles reads), so both are stored together: kept for all tabs
  // in localStorage, the mark could disagree with a folder another tab of
  // this size stored, or with a page closed before its folder was stored.
  const markFile = dataDir + '/demo-data';
  const stored = FS.readdir(dataDir).filter((name) => name !== '.' && name !== '..' && name !== 'demo-data');
  const mark = demoData ? fingerprint(demoData) : '';
  let storedMark = '';
  try { storedMark = FS.readFile(markFile, { encoding: 'utf8' }); } catch (missing) {}
  if (stored.length && mark && storedMark !== mark) {
    for (const name of stored) wipe(dataDir + '/' + name);
    stored.length = 0;
    localStorage.removeItem('hometiles-theme-' + format);
    log('[Page] The demo data changed: a new demo panel');
  }
  if (!stored.length && demoData) {
    unpack(demoData, dataDir);
    log('[Page] A new demo panel');
  }
  if (mark && storedMark !== mark) FS.writeFile(markFile, mark);
  // The mark of older versions of this page.
  localStorage.removeItem('hometiles-demo-data-' + format);
}

// The data folder as a tar (ustar), for the seed page.
function tarOf(root) {
  const FS = Module.FS, encoder = new TextEncoder(), parts = [];
  function header(name, size, type) {
    const h = new Uint8Array(512);
    const put = (at, length, text) => h.set(encoder.encode(text).subarray(0, length), at);
    let prefix = '';
    if (name.length > 100) { const cut = name.lastIndexOf('/', name.length - 2); prefix = name.slice(0, cut); name = name.slice(cut + 1); }
    put(0, 100, name);
    put(100, 8, type === '5' ? '0000755\0' : '0000644\0');
    put(108, 8, '0000000\0');
    put(116, 8, '0000000\0');
    put(124, 12, size.toString(8).padStart(11, '0') + '\0');
    put(136, 12, Math.floor(Date.now() / 1000).toString(8).padStart(11, '0') + '\0');
    put(148, 8, '        ');
    put(156, 1, type);
    put(257, 6, 'ustar\0');
    put(263, 2, '00');
    put(345, 155, prefix);
    let sum = 0;
    for (const b of h) sum += b;
    put(148, 8, sum.toString(8).padStart(6, '0') + '\0 ');
    parts.push(h);
  }
  function walk(dir, rel) {
    for (const name of FS.readdir(dir).sort()) {
      if (name === '.' || name === '..') continue;
      const path = dir + '/' + name, stat = FS.stat(path);
      if (FS.isDir(stat.mode)) { header(rel + name + '/', 0, '5'); walk(path, rel + name + '/'); continue; }
      const data = FS.readFile(path);
      header(rel + name, data.length, '0');
      parts.push(data);
      if (data.length % 512) parts.push(new Uint8Array(512 - (data.length % 512)));
    }
  }
  walk(root, './');
  parts.push(new Uint8Array(1024));
  const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
  let at = 0;
  for (const p of parts) { out.set(p, at); at += p.length; }
  return out;
}

// FNV-1a over the demo data and its length.
function fingerprint(bytes) {
  let hash = 2166136261;
  for (let i = 0; i < bytes.length; i++) hash = Math.imul(hash ^ bytes[i], 16777619);
  return (hash >>> 0).toString(16) + '-' + bytes.length;
}

function wipe(path) {
  const FS = Module.FS;
  if (FS.isDir(FS.stat(path).mode)) {
    for (const name of FS.readdir(path)) if (name !== '.' && name !== '..') wipe(path + '/' + name);
    FS.rmdir(path);
  } else {
    FS.unlink(path);
  }
}

function save(then) {
  if (resetting || seeding) { if (then) then(); return; }
  Module.FS.syncfs(false, (error) => {
    if (error) log('[Page] The panel could not be stored: ' + error);
    if (then) then();
  });
}

// HomeTiles restarts (esp_restart): store the folder, load the page again.
function restart() {
  tellParent('restarting');
  save(() => location.reload());
}

// Back to the demo panel: the stored folder is emptied, the page loads again
// and starts from the demo data. The folder's database stays: a second tab
// with this size keeps it open, so deleting it waited for that tab, and this
// panel's next start waited for the deletion and never came (2026-12-20).
function reset() {
  localStorage.removeItem('hometiles-demo-data-' + format);
  localStorage.removeItem('hometiles-theme-' + format);
  tellParent('restarting');
  const FS = Module.FS;
  // The mark goes first: without it the next start takes nothing of what is
  // left and unpacks the demo data. The panel still runs and writes while its
  // folder is emptied, so emptying may stop halfway; with the mark still
  // there, that half-empty folder was taken for the demo panel and the setup
  // showed (2026-12-20).
  try { FS.unlink(dataDir + '/demo-data'); } catch (missing) {}
  for (const name of FS.readdir(dataDir)) {
    if (name === '.' || name === '..') continue;
    try { wipe(dataDir + '/' + name); } catch (problem) { log('[Page] Not emptied: ' + name + ': ' + problem); }
  }
  FS.syncfs(false, (error) => {
    if (error) log('[Page] The emptied panel could not be stored: ' + error);
    // Nothing the running panel writes from here on is stored.
    resetting = true;
    location.reload();
  });
}

window.addEventListener('message', (event) => {
  if (event.origin !== location.origin || !event.data || event.data.source !== 'hometiles-demo') return;
  if (event.data.type === 'reset') reset();
  if (event.data.type === 'restart') restart();
  if (event.data.type === 'theme') panelHttp.toggleTheme();
  if (event.data.type === 'capture') {
    const bytes = tarOf(dataDir);
    event.source.postMessage({ source: 'hometiles-panel', type: 'data', bytes }, location.origin, [bytes.buffer]);
  }
});
document.addEventListener('visibilitychange', () => { if (document.hidden && Module.FS) save(); });

// Asked of the server every time (an unchanged file costs a 304): a copy
// the browser kept from an older or half-written demo.tar would match the
// stored panel's fingerprint and keep that panel for good.
fetch(new URL(seeding ? 'base.tar' : docs ? 'doku.tar' : 'demo.tar', here), { cache: 'no-cache' }).then((answer) => (answer.ok ? answer.arrayBuffer() : null)).catch(() => null).then((bytes) => {
  if (bytes) demoData = new Uint8Array(bytes);
  const script = document.createElement('script');
  script.src = new URL('hometiles.js', here).href;
  document.body.appendChild(script);
});

// ---- Sound ----

// The panel's speaker (platform/web/i2s_web.cpp) writes into a ring of mono
// 16-bit samples; the page plays it at the speaker's rate. A browser lets a
// page sound only after a touch, so it starts with the first one.
let sound = null;
function startSound() {
  if (sound) {
    if (sound.ctx.state === 'suspended') sound.ctx.resume();
    return;
  }
  const Context = window.AudioContext || window.webkitAudioContext;
  if (!Context || !Module._ht_web_audio_ring) return;
  const SIZE = 65536;
  const ring = Module._ht_web_audio_ring();
  const counters = (ring + SIZE * 2) >> 2;
  const ctx = new Context();
  const node = ctx.createScriptProcessor(2048, 0, 1);
  let played = null, fraction = 0;
  node.onaudioprocess = (event) => {
    const out = event.outputBuffer.getChannelData(0);
    // The build exports the 8- and 32-bit views of its memory.
    const samples = new Int16Array(Module.HEAPU8.buffer, ring, SIZE);
    const written = Atomics.load(Module.HEAP32, counters) >>> 0;
    const rate = (Module.HEAP32[counters + 1] >>> 0) || 16000;
    // From the newest when it starts or fell a second behind.
    if (played === null || ((written - played) >>> 0) > rate) played = written;
    const step = rate / ctx.sampleRate;
    for (let i = 0; i < out.length; i++) {
      if (((written - played) >>> 0) < 2) { out[i] = 0; continue; }
      const a = samples[played & (SIZE - 1)], b = samples[(played + 1) & (SIZE - 1)];
      out[i] = (a + (b - a) * fraction) / 32768;
      fraction += step;
      while (fraction >= 1) { fraction -= 1; played = (played + 1) >>> 0; }
    }
  };
  node.connect(ctx.destination);
  sound = { ctx, node };
}

// ---- Picture and pointer ----

function start() {
  window.htRunning = true;
  const rect = Module._malloc(16);
  let frames = 0;
  let readyTold = false;

  function draw() {
    const width = Module._ht_web_width();
    if (width) {
      const height = Module._ht_web_height();
      if (canvas.width !== width || canvas.height !== height) {
        canvas.width = width;
        canvas.height = height;
        // The upright layout or back: the demo page turns its frame.
        if (readyTold) tellParent('screen', { w: width, h: height });
      }
      const pixels = Module._ht_web_take(rect);
      if (pixels) {
        const [x, y, w, h] = Module.HEAP32.subarray(rect >> 2, (rect >> 2) + 4);
        const image = context.createImageData(w, h);
        image.data.set(Module.HEAPU8.subarray(pixels, pixels + w * h * 4));
        context.putImageData(image, x, y);
        ++frames;
      }
    }
    requestAnimationFrame(draw);
  }
  requestAnimationFrame(draw);
  window.htFrames = () => frames;

  // The page shows the panel once it has values: a moment after the demo
  // Bridge linked (before that every tile reads "--").
  const shown = setInterval(() => {
    if (!frames || !demoBridge.session) return;
    clearInterval(shown);
    setTimeout(() => {
      tellParent('ready', { width: canvas.width, height: canvas.height });
      tellParent('screen', { w: canvas.width, h: canvas.height });
      readyTold = true;
    }, 300);
  }, 100);

  let down = false;
  function report(event, pressed) {
    const box = canvas.getBoundingClientRect();
    const x = Math.round((event.clientX - box.left) * canvas.width / box.width);
    const y = Math.round((event.clientY - box.top) * canvas.height / box.height);
    Module._ht_web_pointer(x, y, pressed ? 1 : 0);
  }
  canvas.addEventListener('pointerdown', (event) => {
    down = true;
    canvas.setPointerCapture(event.pointerId);
    report(event, true);
    startSound();
    event.preventDefault();
  });
  canvas.addEventListener('pointermove', (event) => { if (down) report(event, true); });
  const release = (event) => { if (down) { down = false; report(event, false); } };
  canvas.addEventListener('pointerup', release);
  canvas.addEventListener('pointercancel', release);
  canvas.addEventListener('contextmenu', (event) => event.preventDefault());
}
