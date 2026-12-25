// The live demo's service worker, at the top of the server (/sw.js).
//  - The panel's Web Admin runs in a frame beside the demo panel: the frame's
//    page and every request it makes go to the page that runs the panel
//    (panel.html, http.js), which asks the panel's own web server.
//  - HomeTiles runs in threads. A browser allows them only to pages that came
//    with two headers, which GitHub Pages cannot send: this worker adds them to
//    the start page and the panel's files. The first visit's page came before
//    the worker, so the start page loads once more then.
// Everything else on this server is none of its business and is left alone.
'use strict';

self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('activate', (event) => event.waitUntil(self.clients.claim()));

const pathOf = (url) => new URL(url).pathname;
const isPanel = (path) => path.startsWith('/panel/');
// The start page at the site's addresses (the last one is the local preview).
const isStart = (path) => /^\/(HomeTiles\/|site\/neu\/)?(index\.html)?$/.test(path);

function isolated(headers) {
  const out = new Headers(headers);
  out.set('Cross-Origin-Opener-Policy', 'same-origin');
  out.set('Cross-Origin-Embedder-Policy', 'require-corp');
  out.set('Cross-Origin-Resource-Policy', 'same-origin');
  return out;
}

async function passOn(request) {
  const response = await fetch(request);
  if (response.type === 'opaque' || response.type === 'opaqueredirect' || response.status === 0) return response;
  if ([101, 204, 205, 304].includes(response.status)) return response;
  if (response.headers.get('Cross-Origin-Embedder-Policy')) return response;
  return new Response(response.body, { status: response.status, statusText: response.statusText, headers: isolated(response.headers) });
}

// The size the start page shows (several panels may run, one per size); kept
// in the cache too, since the browser may stop and restart this worker.
let active = null;
self.addEventListener('message', (event) => {
  if (!event.data || event.data.type !== 'hometiles-active' || !/^\d+x\d+$/.test(event.data.format)) return;
  active = event.data.format;
  // The page loads the Web Admin once this worker has the new size.
  if (event.ports[0]) event.ports[0].postMessage(active);
  event.waitUntil(caches.open('hometiles-demo').then((cache) => cache.put('/__active', new Response(active))));
});
async function activeFormat() {
  if (active) return active;
  const stored = await caches.open('hometiles-demo').then((cache) => cache.match('/__active')).catch(() => null);
  if (stored) active = await stored.text();
  return active;
}

const runningPanels = async () => (await self.clients.matchAll({ type: 'window', includeUncontrolled: true }))
  .filter((client) => /^\/panel\/\d+x\d+\/panel\.html$/.test(pathOf(client.url)));

// The page that runs the shown panel; it may still be loading (both frames
// start together), so it is looked for again for a while.
async function panelClient() {
  const shown = await activeFormat();
  for (let tries = 0; tries < 120; tries++) {
    const panels = await runningPanels();
    const mine = panels.find((client) => shown && pathOf(client.url).startsWith('/panel/' + shown + '/'));
    if (mine) return mine;
    // One panel only: it is the one. With several, the shown one may still
    // be loading, so it is waited for a moment.
    if (panels.length === 1 || (panels.length && (!shown || tries > 8))) return panels[panels.length - 1];
    await new Promise((resolve) => setTimeout(resolve, 250));
  }
  return null;
}

const plain = (status, text) =>
  new Response(text, { status, headers: isolated({ 'Content-Type': 'text/plain; charset=utf-8' }) });

async function toPanel(request) {
  const panel = await panelClient();
  if (!panel) return plain(503, 'The demo panel is not running.');
  const url = new URL(request.url);
  const body = ['GET', 'HEAD'].includes(request.method) ? null : await request.arrayBuffer();
  const answer = await new Promise((resolve) => {
    const channel = new MessageChannel();
    const timer = setTimeout(() => resolve(null), 45000);
    channel.port1.onmessage = (event) => { clearTimeout(timer); resolve(event.data); };
    panel.postMessage({ type: 'hometiles-http', method: request.method, path: url.pathname + url.search,
      headers: [...request.headers], body }, body ? [channel.port2, body] : [channel.port2]);
  });
  if (!answer) return plain(504, 'The demo panel did not answer.');
  const headers = isolated(answer.headers.filter(([name]) => name !== 'set-cookie'));
  // An address of the panel itself becomes one on this site.
  const location = headers.get('Location');
  if (location) {
    const target = new URL(location, url);
    headers.set('Location', target.pathname + target.search);
  }
  const empty = [101, 204, 205, 304].includes(answer.status) || request.method === 'HEAD';
  return new Response(empty ? null : answer.body, { status: answer.status, statusText: answer.statusText || '', headers });
}

// Who asks: 'admin' (the Web Admin's frame), 'panel' (a panel's page or one of
// its threads) or 'other'. Remembered for the next request of the same page; a
// restarted worker finds it out again.
const kinds = new Map();
async function kindOf(id) {
  if (kinds.has(id)) return kinds.get(id);
  const client = id ? await self.clients.get(id) : null;
  const kind = !client ? 'other' : isPanel(pathOf(client.url)) ? 'panel'
    : client.frameType === 'nested' && (await runningPanels()).length ? 'admin' : 'other';
  if (client) kinds.set(id, kind);
  return kind;
}
const answerFor = (kind, request) => (kind === 'admin' ? toPanel(request) : kind === 'panel' ? passOn(request) : fetch(request));

self.addEventListener('fetch', (event) => {
  const { request } = event;
  const url = new URL(request.url);
  if (url.origin !== self.location.origin || url.pathname === '/sw.js') return;
  if (request.mode === 'navigate') {
    const { pathname } = url;
    if (isPanel(pathname) || (request.destination === 'document' && isStart(pathname))) {
      // A host that sends the headers itself (the local preview) needs no help.
      if (!self.crossOriginIsolated) event.respondWith(passOn(request));
      return;
    }
    // A frame that shows none of the panels is the Web Admin's.
    if (request.destination !== 'iframe') return;
    event.respondWith(runningPanels().then((panels) => {
      if (!panels.length) return fetch(request);
      if (event.resultingClientId) kinds.set(event.resultingClientId, 'admin');
      return toPanel(request);
    }));
    return;
  }
  const kind = kinds.get(event.clientId);
  if (kind === 'other' || (kind === 'panel' && self.crossOriginIsolated)) return;
  event.respondWith(kind ? answerFor(kind, request) : kindOf(event.clientId).then((found) => answerFor(found, request)));
});
