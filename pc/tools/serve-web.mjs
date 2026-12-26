// Serves the browser builds and a page that shows them, to this computer only.
//   node tools/serve-web.mjs [builds] [port] [cert.pem key.pem [https port]] [site]
//     builds: the folder with web-<width>x<height> (default build), port 8796
//   /panel/<width>x<height>/  one build (panel.html runs it)
//   /site/                    the page around it (the demo page), if given
//   /sw.js                    web/sw.js: passes the Web Admin's requests to the panel
// The two cross-origin headers are what lets a page share memory between its
// threads; without them the browser refuses to start HomeTiles. Everything
// else is the panel's own Web Admin, which the service worker answers.
//
// A phone needs https for the same: with a certificate and its key the pages
// are also served to the local network.
import { createServer } from 'node:http';
import { createServer as createSecureServer } from 'node:https';
import { createReadStream, mkdirSync, readFileSync, statSync, writeFileSync } from 'node:fs';
import { dirname, extname, join, normalize, resolve } from 'node:path';
import { fileURLToPath } from 'node:url';

const builds = resolve(process.argv[2] || 'build');
const port = Number(process.argv[3] || 8796);
const certificate = process.argv[4], key = process.argv[5];
const securePort = Number(process.argv[6] || port + 1);
const site = process.argv[7] ? resolve(process.argv[7]) : null;
const worker = join(dirname(fileURLToPath(import.meta.url)), '..', 'web', 'sw.js');
const types = {
  '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.mjs': 'text/javascript',
  '.wasm': 'application/wasm', '.data': 'application/octet-stream', '.json': 'application/json',
  '.css': 'text/css', '.png': 'image/png', '.svg': 'image/svg+xml', '.woff2': 'font/woff2', '.jpg': 'image/jpeg',
  '.tar': 'application/x-tar',
};

function fileFor(path) {
  if (path === '/sw.js') return worker;
  const match = /^\/panel\/(\d+x\d+)(\/.*)$/.exec(path);
  if (match) {
    const base = join(builds, 'web-' + match[1]);
    const file = normalize(join(base, match[2]));
    return file.startsWith(base) ? file : null;
  }
  if (site && path.startsWith('/site/')) {
    const file = normalize(join(site, path.slice(5)));
    return file.startsWith(site) ? file : null;
  }
  return null;
}

function store(request, response, file) {
  const chunks = [];
  request.on('data', (chunk) => chunks.push(chunk));
  request.on('end', () => {
    writeFileSync(file, Buffer.concat(chunks));
    console.log(`Stored ${file}`);
    response.writeHead(204).end();
  });
}

function answer(request, response) {
  const path = decodeURIComponent(new URL(request.url, 'http://localhost').pathname);
  // web/seed.html stores the demo data of a size it prepared (demo.tar), or
  // the docs dashboard's (doku.tar).
  const seeded = /^\/panel\/(\d+x\d+)\/(demo|doku)\.tar$/.exec(path);
  const local = ['127.0.0.1', '::1', '::ffff:127.0.0.1'].includes(request.socket.remoteAddress);
  if (request.method === 'PUT' && seeded && local) {
    store(request, response, join(builds, 'web-' + seeded[1], seeded[2] + '.tar'));
    return;
  }
  // Pictures of the panels for the site (taken from their canvas), in build/shots.
  const shot = /^\/shots\/([a-z0-9-]+\.png)$/.exec(path);
  if (request.method === 'PUT' && shot && local) {
    mkdirSync(join(builds, 'shots'), { recursive: true });
    store(request, response, join(builds, 'shots', shot[1]));
    return;
  }
  if (path === '/' && site) {
    response.writeHead(302, { Location: '/site/index.html' }).end();
    return;
  }
  let file = fileFor(path);
  try {
    if (!file) throw new Error('outside');
    if (statSync(file).isDirectory()) file = join(file, 'index.html');
    const size = statSync(file).size;
    response.writeHead(200, {
      'Content-Type': types[extname(file)] || 'application/octet-stream',
      'Content-Length': size,
      'Cross-Origin-Opener-Policy': 'same-origin',
      'Cross-Origin-Embedder-Policy': 'require-corp',
      'Cross-Origin-Resource-Policy': 'same-origin',
      // Asked of the server every time, but kept while a page loads:
      // with no-store the docs pages fetched their style sheets and fonts
      // twice and lost their look for a moment on every reload.
      'Cache-Control': 'no-cache',
    });
    createReadStream(file).pipe(response);
  } catch {
    response.writeHead(404, { 'Cross-Origin-Embedder-Policy': 'require-corp' }).end('Not found');
  }
}

createServer(answer).listen(port, '127.0.0.1', () => console.log(`HomeTiles in the browser on http://127.0.0.1:${port}/ (${builds})`));
if (certificate && key) {
  createSecureServer({ cert: readFileSync(certificate), key: readFileSync(key) }, answer)
    .listen(securePort, '0.0.0.0', () => console.log(`Local network: https on port ${securePort}`));
}
