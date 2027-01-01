// The panel's Web Admin, reached from the page. The demo page's service worker
// (sw.js) passes every request of the Web Admin frame to this page; it goes
// to the panel's web server over the panel's own sockets (net.js) and the
// answer goes back. The demo panel has a Web Admin password (demo_bridge.cpp):
// this page signs in with it exactly as the login page does (assets/auth.js)
// and keeps the session, so the visitor never types it.
'use strict';

const panelHttp = (() => {
  const encoder = new TextEncoder();
  const decoder = new TextDecoder();
  const PASSWORD = 'demo';
  const sessionKey = 'hometiles-admin-session-' + format;
  let cookie = localStorage.getItem(sessionKey) || '';
  let signingIn = null;

  const toHex = (bytes) => Array.from(bytes, (b) => b.toString(16).padStart(2, '0')).join('');
  const fromHex = (text) => new Uint8Array(String(text).match(/../g).map((h) => parseInt(h, 16)));
  function concat(parts) {
    const out = new Uint8Array(parts.reduce((n, p) => n + p.length, 0));
    let at = 0;
    for (const p of parts) { out.set(p, at); at += p.length; }
    return out;
  }
  function headEnd(bytes) {
    for (let i = 0; i + 3 < bytes.length; i++) {
      if (bytes[i] === 13 && bytes[i + 1] === 10 && bytes[i + 2] === 13 && bytes[i + 3] === 10) return i;
    }
    return -1;
  }
  function parseHead(bytes, end) {
    const lines = decoder.decode(bytes.subarray(0, end)).split('\r\n');
    const [, status, statusText] = /^HTTP\/1\.[01] (\d{3}) ?(.*)$/.exec(lines[0]) || [0, '502', 'Bad Gateway'];
    const headers = lines.slice(1).map((line) => {
      const at = line.indexOf(':');
      return [line.slice(0, at).trim().toLowerCase(), line.slice(at + 1).trim()];
    }).filter(([name]) => name);
    return { status: Number(status), statusText, headers };
  }
  const header = (headers, name) => (headers.find(([key]) => key === name) || [])[1];
  function dechunk(body) {
    const parts = [];
    let at = 0;
    for (;;) {
      let end = at;
      while (end + 1 < body.length && !(body[end] === 13 && body[end + 1] === 10)) end++;
      const size = parseInt(decoder.decode(body.subarray(at, end)), 16);
      if (!size) break;
      parts.push(body.subarray(end + 2, end + 2 + size));
      at = end + 2 + size + 2;
    }
    return concat(parts);
  }
  // Whether an answer is whole: by its length or the last chunk.
  function whole(bytes) {
    const end = headEnd(bytes);
    if (end < 0) return false;
    const head = parseHead(bytes, end);
    const length = header(head.headers, 'content-length');
    if (length !== undefined) return bytes.length - end - 4 >= Number(length);
    if (/chunked/i.test(header(head.headers, 'transfer-encoding') || '')) {
      const tail = decoder.decode(bytes.subarray(Math.max(end, bytes.length - 7)));
      return /(^|\r\n)0\r\n\r\n$/.test(tail);
    }
    return false;
  }

  // One request on its own connection; resolves with the whole answer.
  function exchange(raw) {
    return new Promise((resolve, reject) => {
      const chunks = [];
      let connection = null, done = false, tries = 0;
      const finish = () => {
        if (done) return;
        done = true;
        if (connection) connection.close();
        resolve(concat(chunks));
      };
      const attempt = () => {
        // Before HomeTiles runs there is nothing to connect to.
        if (!window.htRunning) { setTimeout(attempt, 200); return; }
        connection = panelNet.open(80, {
          data(bytes) { chunks.push(bytes); if (whole(concat(chunks))) finish(); },
          closed: finish,
        });
        if (connection) { connection.send(raw); return; }
        // The panel's web server starts a little after the picture.
        if (++tries > 150) reject(new Error('The panel has no web server'));
        else setTimeout(attempt, 200);
      };
      attempt();
    });
  }

  function remember(headers) {
    for (const [name, value] of headers) {
      if (name !== 'set-cookie' || !/^ht_session=/.test(value)) continue;
      const pair = value.split(';')[0];
      cookie = /max-age=0/i.test(value) || pair === 'ht_session=' ? '' : pair;
      if (cookie) localStorage.setItem(sessionKey, cookie);
      else localStorage.removeItem(sessionKey);
    }
  }

  const SKIPPED = /^(host|connection|cookie|content-length|accept-encoding|keep-alive|transfer-encoding|upgrade|origin|referer|sec-.*|upgrade-insecure-requests|user-agent)$/i;

  async function request(method, path, headers = [], body = null, inner = false) {
    const lines = [`${method} ${path} HTTP/1.1`, 'Host: ' + location.host, 'Connection: close', 'Accept-Encoding: gzip'];
    for (const [name, value] of headers) if (!SKIPPED.test(name)) lines.push(`${name}: ${value}`);
    if (cookie) lines.push('Cookie: ' + cookie);
    if (body && body.length) lines.push('Content-Length: ' + body.length);
    else if (method !== 'GET' && method !== 'HEAD') lines.push('Content-Length: 0');
    const head = encoder.encode(lines.join('\r\n') + '\r\n\r\n');
    const bytes = await exchange(body && body.length ? concat([head, body]) : head);
    const end = headEnd(bytes);
    if (end < 0) return { status: 502, statusText: 'Bad Gateway', headers: [], body: new Uint8Array(0) };
    const answer = parseHead(bytes, end);
    let content = bytes.subarray(end + 4);
    if (/chunked/i.test(header(answer.headers, 'transfer-encoding') || '')) content = dechunk(content);
    if (/gzip/i.test(header(answer.headers, 'content-encoding') || '') && content.length) {
      const stream = new Blob([content]).stream().pipeThrough(new DecompressionStream('gzip'));
      content = new Uint8Array(await new Response(stream).arrayBuffer());
    }
    answer.headers = answer.headers.filter(([name]) => !/^(content-encoding|content-length|transfer-encoding|connection)$/.test(name));
    answer.body = content;
    remember(answer.headers);
    if (!inner && await needsSignIn(method, path, answer)) {
      await signIn();
      return request(method, path, headers, body, true);
    }
    return answer;
  }

  // The login page instead of Web Admin, or an API that asks for a session.
  async function needsSignIn(method, path, answer) {
    if (answer.status === 401) return true;
    if (method !== 'GET' || answer.status !== 200 || !/text\/html/.test(header(answer.headers, 'content-type') || '')) return false;
    if (!/^\/(\?.*)?$/.test(path)) return false;
    return !decoder.decode(answer.body).includes('name="hometiles-csrf"');
  }

  function signIn() {
    if (signingIn) return signingIn;
    signingIn = (async () => {
      const challengeAnswer = await request('GET', '/api/auth/challenge', [['Accept', 'application/json']], null, true);
      const challenge = JSON.parse(decoder.decode(challengeAnswer.body) || '{}');
      if (!challenge.enabled) return;
      const material = await crypto.subtle.importKey('raw', encoder.encode(PASSWORD), 'PBKDF2', false, ['deriveBits']);
      const key = await crypto.subtle.deriveBits({ name: 'PBKDF2', hash: 'SHA-256', salt: fromHex(challenge.salt),
        iterations: challenge.iter }, material, 256);
      const mac = await crypto.subtle.importKey('raw', key, { name: 'HMAC', hash: 'SHA-256' }, false, ['sign']);
      const proof = new Uint8Array(await crypto.subtle.sign('HMAC', mac, fromHex(challenge.nonce)));
      const answer = await request('POST', '/api/auth/login', [['Content-Type', 'application/json']],
        encoder.encode(JSON.stringify({ nonce: challenge.nonce, proof: toHex(proof) })), true);
      console.log('[AdminProxy] Signed in: ' + answer.status);
    })().catch((error) => console.error('[AdminProxy] Sign-in failed: ' + error.message)).finally(() => { signingIn = null; });
    return signingIn;
  }

  // Requests of the Web Admin frame, from the service worker.
  if (navigator.serviceWorker) {
    navigator.serviceWorker.addEventListener('message', async (event) => {
      const m = event.data;
      if (!m || m.type !== 'hometiles-http' || !event.ports[0]) return;
      const port = event.ports[0];
      try {
        const answer = await request(m.method, m.path, m.headers || [], m.body ? new Uint8Array(m.body) : null);
        const body = answer.body.slice().buffer;
        port.postMessage({ status: answer.status, statusText: answer.statusText, headers: answer.headers, body }, [body]);
      } catch (error) {
        port.postMessage({ status: 502, statusText: 'Bad Gateway', headers: [['content-type', 'text/plain; charset=utf-8']],
          body: encoder.encode(String(error.message || error)).buffer });
      }
    });
    navigator.serviceWorker.startMessages();
  }

  // The CSRF token of the session, as the Web Admin page carries it.
  async function csrf() {
    const page = await request('GET', '/', [['Accept', 'text/html']]);
    const match = /name="hometiles-csrf" content="([0-9a-f]+)"/.exec(decoder.decode(page.body));
    return match ? match[1] : '';
  }

  // Light or dark, the way the Web Admin's theme switch sets it.
  const themeKey = 'hometiles-theme-' + format;
  async function toggleTheme() {
    const next = localStorage.getItem(themeKey) === '1' ? '0' : '1';
    const answer = await request('POST', '/api/display/theme', [['Content-Type', 'application/x-www-form-urlencoded'],
      ['X-HomeTiles-CSRF', await csrf()]], encoder.encode('theme=' + next));
    if (answer.status === 200) localStorage.setItem(themeKey, next);
    else console.warn('[AdminProxy] Theme: ' + answer.status);
  }

  return { request, signIn, toggleTheme };
})();
