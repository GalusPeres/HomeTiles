// The demo site's service worker.
//  - The panel's Web Admin: every request that is none of the site's own
//    files (site/, panel/) goes to the page that runs the panel (panel.html,
//    http.js), which asks the panel's web server and returns its answer. So
//    the real Web Admin works in a frame beside the panel.
//  - A host that cannot send the two cross-origin headers (GitHub Pages)
//    gets them added to the site's own files; HomeTiles' threads need them.
//    A host that sends them itself is left alone.
'use strict';

self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('activate', (event) => event.waitUntil(self.clients.claim()));

const scope = new URL(self.registration.scope).pathname;
const own = (path) => path === scope + 'sw.js' || /^(site|panel|shots)\//.test(path.slice(scope.length));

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

// The size the demo page shows (several panels may run, one per size); kept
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

// The page that runs the shown panel; it may still be loading (both frames
// start together), so it is looked for again for a while.
async function panelClient() {
  const shown = await activeFormat();
  for (let tries = 0; tries < 120; tries++) {
    const all = await self.clients.matchAll({ type: 'window', includeUncontrolled: true });
    const panels = all.filter((client) => /\/panel\/\d+x\d+\/panel\.html$/.test(new URL(client.url).pathname));
    const mine = panels.find((client) => shown && new URL(client.url).pathname.startsWith('/panel/' + shown + '/'));
    if (mine) return mine;
    // One panel only: it is the one. With several, the shown one may still
    // be loading, so it is waited for a moment.
    if (panels.length === 1 || (panels.length && (!shown || tries > 8))) return panels[panels.length - 1];
    await new Promise((resolve) => setTimeout(resolve, 250));
  }
  return null;
}

function plain(status, text) {
  return new Response(text, { status, headers: isolated({ 'Content-Type': 'text/plain; charset=utf-8' }) });
}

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

self.addEventListener('fetch', (event) => {
  const url = new URL(event.request.url);
  if (url.origin !== self.location.origin || !url.pathname.startsWith(scope)) return;
  if (!own(url.pathname)) { event.respondWith(toPanel(event.request)); return; }
  // A host that sends the two headers itself (then this worker's own script
  // came with them too): the browser loads the site's files without this
  // worker. Fetching them here a second time only added a place to fail (in
  // Chrome that fetch failed for the page and the panel's page, 2026-12-20).
  if (self.crossOriginIsolated) return;
  event.respondWith(passOn(event.request));
});
