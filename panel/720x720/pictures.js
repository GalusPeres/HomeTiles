// Pictures of the demo's Bridge, drawn in the page: the songs' covers, the
// cameras' stills on Camera tiles (docs-dev/images.md) and the live picture
// of the Camera popup (camera_stream.cpp). They reach the panel as the
// Bridge's do: a picture topic gets "HTIMG1 <key> <w>x<h>\n" and a baseline
// JPEG of exactly that size; a stream runs over a connection of its own
// (tcp-ack-v1: the panel names its token, the Bridge answers with a hello,
// then sends each JPEG in chunks the panel acknowledges).
'use strict';

const demoPictures = (() => {
  const encoder = new TextEncoder();
  const decoder = new TextDecoder();
  const ADDRESS = '192.168.1.10';
  const STREAM_PORT = 8141;
  const STREAM_FPS = 8;
  const TILE_FPS = 15;
  // One message of the link stays below 64 KiB; like the Bridge, the quality
  // goes down (88 to 46) until a picture fits.
  const MESSAGE_LIMIT = 60000;
  const STREAM_LIMIT = 250000;
  const CAMERAS = { 'camera.garden': 'GARDEN', 'camera.front_door': 'FRONT DOOR' };

  let house = null;  // {prefix, scene(date), song(entity), publish(topic, bytes), reply(json)}
  const wanted = new Map();  // picture topic -> {domain, entity, w, h, every, timer}
  const tokens = new Map();  // stream token -> {entity, w, h, fps, rotate, chunk}
  const live = new Set();    // running streams (stop())

  // ---- Small helpers ----

  function random(seed) {
    let a = seed >>> 0;
    return () => {
      a = (a + 0x6d2b79f5) >>> 0;
      let t = a;
      t = Math.imul(t ^ (t >>> 15), t | 1);
      t ^= t + Math.imul(t ^ (t >>> 7), t | 61);
      return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
    };
  }
  // The picture's key: 16 lowercase hex digits.
  function keyOf(input) {
    const bytes = typeof input === 'string' ? encoder.encode(input) : input;
    let a = 0x811c9dc5, b = 0x9e3779b9;
    for (let i = 0; i < bytes.length; i++) {
      a = Math.imul(a ^ bytes[i], 16777619);
      b = Math.imul(b ^ bytes[i], 2246822519) ^ (b >>> 13);
    }
    return (a >>> 0).toString(16).padStart(8, '0') + (b >>> 0).toString(16).padStart(8, '0');
  }
  const mix = (a, b, f) => a + (b - a) * f;
  const shade = (c, f, to = [0, 0, 0]) => `rgb(${c.map((v, i) => Math.round(mix(to[i], v, f))).join(',')})`;
  const grey = (v) => [v, v, v];
  const clamp01 = (v) => Math.max(0, Math.min(1, v));

  async function jpegOf(canvas, limit) {
    let bytes = null;
    for (let q = 0.88; q >= 0.45; q -= 0.07) {
      const blob = await canvas.convertToBlob({ type: 'image/jpeg', quality: q });
      bytes = new Uint8Array(await blob.arrayBuffer());
      if (bytes.length <= limit) break;
    }
    return bytes;
  }
  function concat(a, b) {
    const out = new Uint8Array(a.length + b.length);
    out.set(a);
    out.set(b, a.length);
    return out;
  }

  // Sensor grain, laid over a picture at a random place.
  let grainTile = null;
  function grain(g, w, h, amount, seed) {
    if (!grainTile) {
      grainTile = new OffscreenCanvas(256, 256);
      const c = grainTile.getContext('2d');
      const image = c.createImageData(256, 256), r = random(97);
      for (let i = 0; i < image.data.length; i += 4) {
        const v = 128 + (r() - 0.5) * 255;
        image.data[i] = image.data[i + 1] = image.data[i + 2] = v;
        image.data[i + 3] = 255;
      }
      c.putImageData(image, 0, 0);
    }
    const r = random(seed);
    g.save();
    g.globalAlpha = amount;
    g.globalCompositeOperation = 'overlay';
    g.translate(-Math.floor(r() * 256), -Math.floor(r() * 256));
    g.fillStyle = g.createPattern(grainTile, 'repeat');
    g.fillRect(0, 0, w + 256, h + 256);
    g.restore();
  }
  function vignette(g, w, h, strength) {
    const v = g.createRadialGradient(w / 2, h / 2, Math.min(w, h) * 0.3, w / 2, h / 2, Math.hypot(w, h) * 0.6);
    v.addColorStop(0, 'rgba(0,0,0,0)');
    v.addColorStop(1, `rgba(0,0,0,${strength})`);
    g.fillStyle = v;
    g.fillRect(0, 0, w, h);
  }
  // The camera's own lettering: date and time top right, its name bottom right.
  function osd(g, w, h, name, d) {
    const size = Math.max(9, Math.round(Math.min(h * 0.05, w * 0.032)));
    const pad = (n) => String(n).padStart(2, '0');
    const stamp = `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())} ${pad(d.getHours())}:${pad(d.getMinutes())}:${pad(d.getSeconds())}`;
    g.font = `600 ${size}px ui-monospace, Menlo, Consolas, monospace`;
    g.textAlign = 'right';
    const x = w - size * 0.8;
    for (const [text, y, base] of [[stamp, size * 0.7, 'top'], [name, h - size * 0.7, 'bottom']]) {
      g.textBaseline = base;
      g.fillStyle = 'rgba(0,0,0,0.6)';
      g.fillText(text, x + 1, y + 1);
      g.fillStyle = 'rgba(255,255,255,0.92)';
      g.fillText(text, x, y);
    }
    g.textAlign = 'left';
  }

  // ---- Covers: one picture per song ----

  const COVERS = [
    // Clair de Lune: the moon over still water.
    (g, s, r) => {
      const sky = g.createLinearGradient(0, 0, 0, s);
      sky.addColorStop(0, '#081429');
      sky.addColorStop(0.6, '#1f3c6e');
      sky.addColorStop(0.6, '#0d1d39');
      sky.addColorStop(1, '#050b18');
      g.fillStyle = sky;
      g.fillRect(0, 0, s, s);
      for (let i = 0; i < 60; i++) {
        g.fillStyle = `rgba(255,255,255,${0.15 + r() * 0.6})`;
        g.fillRect(r() * s, r() * s * 0.55, s / 260 + r() * s / 300, s / 260 + r() * s / 300);
      }
      const mx = s * 0.64, my = s * 0.3, mr = s * 0.105;
      const glow = g.createRadialGradient(mx, my, mr * 0.9, mx, my, mr * 4.5);
      glow.addColorStop(0, 'rgba(255,240,205,0.32)');
      glow.addColorStop(1, 'rgba(255,240,205,0)');
      g.fillStyle = glow;
      g.fillRect(0, 0, s, s);
      g.fillStyle = '#f5ecd0';
      g.beginPath();
      g.arc(mx, my, mr, 0, Math.PI * 2);
      g.fill();
      for (let i = 0; i < 16; i++) {
        const y = s * 0.62 + i * s * 0.021, half = mr * (1.5 - i * 0.07) * (0.6 + r() * 0.6);
        g.fillStyle = `rgba(245,236,208,${0.55 - i * 0.03})`;
        g.fillRect(mx - half + (r() - 0.5) * mr * 0.5, y, half * 2, Math.max(1, s * 0.006));
      }
      return 'light';
    },
    // Gymnopédie No. 1: three columns in a calm, warm light.
    (g, s, r) => {
      const bg = g.createLinearGradient(0, 0, 0, s);
      bg.addColorStop(0, '#f1e7d6');
      bg.addColorStop(1, '#e2d2b8');
      g.fillStyle = bg;
      g.fillRect(0, 0, s, s);
      g.fillStyle = '#c8643c';
      g.beginPath();
      g.arc(s * 0.7, s * 0.27, s * 0.075, 0, Math.PI * 2);
      g.fill();
      g.fillStyle = '#cdbb9d';
      g.fillRect(0, s * 0.7, s, s * 0.3);
      for (let i = 0; i < 3; i++) {
        const x = s * (0.18 + i * 0.16), top = s * (0.34 + (i === 1 ? -0.04 : 0));
        g.fillStyle = '#b9a586';
        g.fillRect(x + s * 0.018, top, s * 0.05, s * 0.36);
        g.fillStyle = '#fbf5ea';
        g.fillRect(x, top, s * 0.05, s * 0.36);
        g.fillRect(x - s * 0.012, top - s * 0.02, s * 0.074, s * 0.02);
        g.fillRect(x - s * 0.012, s * 0.7 - s * 0.02, s * 0.074, s * 0.02);
      }
      void r;
      return 'dark';
    },
    // Nocturne Op. 9 No. 2: piano keys under a night sky.
    (g, s, r) => {
      const bg = g.createLinearGradient(0, 0, s, s);
      bg.addColorStop(0, '#2b0d27');
      bg.addColorStop(1, '#6a1f45');
      g.fillStyle = bg;
      g.fillRect(0, 0, s, s);
      for (let i = 0; i < 45; i++) {
        g.fillStyle = `rgba(255,226,236,${0.15 + r() * 0.55})`;
        g.beginPath();
        g.arc(r() * s, r() * s * 0.5, s / 400 + r() * s / 250, 0, Math.PI * 2);
        g.fill();
      }
      const top = s * 0.6, keys = 10, kw = s / keys;
      g.fillStyle = '#f3efe7';
      g.fillRect(0, top, s, s - top);
      g.fillStyle = '#c9c1b5';
      for (let i = 1; i < keys; i++) g.fillRect(i * kw - 0.5, top, 1, s - top);
      g.fillStyle = '#1a1416';
      for (let i = 0; i < keys - 1; i++) {
        if (i % 7 === 2 || i % 7 === 6) continue;
        g.fillRect((i + 0.68) * kw, top, kw * 0.62, (s - top) * 0.6);
      }
      return 'dark';
    },
    // Arabesque No. 1: golden lines that curl over green water.
    (g, s, r) => {
      const bg = g.createLinearGradient(0, 0, 0, s);
      bg.addColorStop(0, '#0f3b3d');
      bg.addColorStop(1, '#1d6b63');
      g.fillStyle = bg;
      g.fillRect(0, 0, s, s);
      g.lineCap = 'round';
      for (let i = 0; i < 7; i++) {
        g.strokeStyle = `rgba(226,196,120,${0.35 + i * 0.08})`;
        g.lineWidth = s * (0.006 + i * 0.0015);
        g.beginPath();
        const y = s * (0.2 + i * 0.08);
        g.moveTo(-s * 0.1, y);
        g.bezierCurveTo(s * 0.3, y - s * (0.25 + r() * 0.1), s * 0.55, y + s * (0.3 + r() * 0.1), s * 1.1, y - s * 0.05);
        g.stroke();
      }
      return 'light';
    },
  ];
  async function coverMessage(song, size) {
    const canvas = new OffscreenCanvas(size, size);
    const g = canvas.getContext('2d');
    const r = random(song.index * 7919 + 3);
    const tone = COVERS[song.index % COVERS.length](g, size, r);
    // The composer, as a label prints it.
    const surname = song.artist.split(' ').pop().toUpperCase();
    g.font = `600 ${Math.max(8, Math.round(size * 0.058))}px system-ui, sans-serif`;
    if ('letterSpacing' in g) g.letterSpacing = `${Math.max(1, Math.round(size * 0.014))}px`;
    g.textBaseline = 'alphabetic';
    g.fillStyle = tone === 'dark' ? 'rgba(70,52,36,0.8)' : 'rgba(255,255,255,0.85)';
    g.fillText(surname, size * 0.08, size * 0.92);
    return concat(encoder.encode(`HTIMG1 ${song.key} ${size}x${size}\n`), await jpegOf(canvas, MESSAGE_LIMIT));
  }

  // ---- Cameras ----

  // Colours of the day and grey values of the infrared night.
  const DAY = {
    far: [[52, 78, 44], [76, 72, 62]], lawnFar: [[112, 146, 70], [126, 128, 92]], lawnNear: [[66, 104, 38], [88, 98, 60]],
    hedge: [[38, 66, 34], [54, 66, 46]], crown: [[80, 116, 50], null], wall: [122, 86, 54], roof: [62, 60, 64],
    path: [172, 168, 160], joint: [126, 122, 116], trunk: [226, 224, 218], branch: [96, 86, 76],
  };
  const IR = {
    far: grey(72), lawnFar: grey(150), lawnNear: grey(196), hedge: grey(170), crown: grey(186), wall: grey(112),
    roof: grey(58), path: grey(178), joint: grey(120), trunk: grey(210), branch: grey(132),
  };
  function skyOf(s) {
    const c = s.condition;
    if (c === 'sunny' || c === 'clear-night') return [[78, 134, 200], [186, 214, 238]];
    if (c === 'partlycloudy') return [[96, 144, 198], [196, 218, 236]];
    if (c === 'cloudy' || c === 'fog' || c === 'snowy') return [[146, 156, 166], [196, 202, 208]];
    return [[104, 112, 122], [160, 168, 176]];
  }

  // The garden from the house: lawn, a path to the shed, a hedge, a birch,
  // the sky of the weather and the hour; at night in infrared.
  function garden(g, w, h, d, s, t) {
    const ir = s.day < 0.12, season = s.winter ? 1 : 0;
    const f = ir ? 1 : 0.3 + 0.7 * s.day;  // daylight
    const col = (name) => (ir ? IR[name] : Array.isArray(DAY[name][0]) ? DAY[name][season] || DAY[name][0] : DAY[name]);
    const paint = (name, k = 1) => shade(col(name), ir ? k : f * k);
    const horizon = h * 0.43;
    const r = random(5);

    // Sky, with the evening's glow near the horizon.
    const sky = g.createLinearGradient(0, 0, 0, horizon);
    if (ir) {
      sky.addColorStop(0, '#0c0c0c');
      sky.addColorStop(1, '#262626');
    } else {
      const [top, low] = skyOf(s);
      sky.addColorStop(0, shade(top, f));
      sky.addColorStop(1, shade(s.dusk > 0 ? low.map((v, i) => mix(v, [244, 170, 110][i], s.dusk * 0.7)) : low, f));
    }
    g.fillStyle = sky;
    g.fillRect(0, 0, w, horizon + 2);
    if (!ir && s.condition !== 'sunny') {
      const count = s.condition === 'partlycloudy' ? 5 : 9, alpha = s.condition === 'partlycloudy' ? 0.75 : 0.5;
      for (let i = 0; i < count; i++) {
        const x = ((r() * 1.4 * w + t * w * (0.004 + r() * 0.004)) % (1.4 * w)) - 0.2 * w;
        const y = horizon * (0.15 + r() * 0.55), cw = w * (0.12 + r() * 0.16);
        const cloud = g.createRadialGradient(x, y, 0, x, y, cw);
        const tone = shade(s.condition === 'rainy' ? [150, 156, 162] : [246, 246, 248], f);
        cloud.addColorStop(0, tone.replace('rgb', 'rgba').replace(')', `,${alpha})`));
        cloud.addColorStop(1, tone.replace('rgb', 'rgba').replace(')', ',0)'));
        g.fillStyle = cloud;
        g.save();
        g.translate(x, y);
        g.scale(1, 0.35);
        g.translate(-x, -y);
        g.fillRect(x - cw, y - cw, cw * 2, cw * 2);
        g.restore();
      }
    }

    // The trees behind the garden.
    g.fillStyle = paint('far');
    g.beginPath();
    g.moveTo(0, horizon + 4);
    for (let x = 0; x <= w + 10; x += w / 48) g.lineTo(x, horizon - h * (0.04 + 0.05 * r()) - (x > w * 0.25 && x < w * 0.5 ? h * 0.04 : 0));
    g.lineTo(w, horizon + 4);
    g.fill();

    // The lawn, lighter far away, with the mower's stripes in summer.
    const lawn = g.createLinearGradient(0, horizon, 0, h);
    lawn.addColorStop(0, paint('lawnFar'));
    lawn.addColorStop(1, paint('lawnNear'));
    g.fillStyle = lawn;
    g.fillRect(0, horizon, w, h - horizon);
    if (!s.winter && !ir) {
      g.fillStyle = 'rgba(255,255,255,0.05)';
      for (let i = 0; i < 6; i += 2) {
        g.beginPath();
        g.moveTo(w * (0.1 + i * 0.15), horizon);
        g.lineTo(w * (0.25 + i * 0.15), horizon);
        g.lineTo(w * (-0.1 + i * 0.45), h);
        g.lineTo(w * (-0.4 + i * 0.45), h);
        g.fill();
      }
    }
    if ((s.frost || s.condition === 'snowy') && !ir) {
      g.fillStyle = s.condition === 'snowy' ? 'rgba(236,240,246,0.72)' : 'rgba(235,240,245,0.28)';
      g.fillRect(0, horizon, w, h - horizon);
    }

    // The hedge on the left.
    g.fillStyle = paint('hedge');
    g.beginPath();
    g.moveTo(0, horizon - h * 0.05);
    for (let i = 0; i <= 8; i++) g.quadraticCurveTo(w * (i * 0.03 + 0.015), horizon - h * (0.09 + 0.02 * r()) + i * h * 0.025, w * (i + 1) * 0.03, horizon - h * 0.04 + i * h * 0.03);
    g.lineTo(w * 0.27, h * 0.7);
    g.lineTo(0, h * 0.78);
    g.fill();

    // The shed at the back on the right.
    const sx = w * 0.62, sw = w * 0.2, base = horizon + h * 0.075, sh = h * 0.15;
    g.fillStyle = paint('wall');
    g.fillRect(sx, base - sh, sw, sh);
    g.fillStyle = paint('wall', 0.8);
    for (let x = sx; x < sx + sw; x += sw / 9) g.fillRect(x, base - sh, Math.max(1, w * 0.002), sh);
    g.fillStyle = paint('roof');
    g.beginPath();
    g.moveTo(sx - sw * 0.06, base - sh);
    g.lineTo(sx + sw / 2, base - sh - h * 0.07);
    g.lineTo(sx + sw * 1.06, base - sh);
    g.fill();
    g.fillStyle = paint('wall', 0.55);
    g.fillRect(sx + sw * 0.38, base - sh * 0.78, sw * 0.24, sh * 0.78);

    // The path from the terrace to the shed, in stone slabs.
    g.fillStyle = paint('path');
    g.beginPath();
    g.moveTo(w * 0.36, h);
    g.lineTo(w * 0.6, h);
    g.lineTo(sx + sw * 0.56, base);
    g.lineTo(sx + sw * 0.44, base);
    g.fill();
    g.strokeStyle = paint('joint');
    g.lineWidth = Math.max(1, h * 0.004);
    for (let i = 1; i < 9; i++) {
      const k = Math.pow(i / 9, 1.8), y = mix(base, h, k);
      g.beginPath();
      g.moveTo(mix(sx + sw * 0.44, w * 0.36, k), y);
      g.lineTo(mix(sx + sw * 0.56, w * 0.6, k), y);
      g.stroke();
    }

    // The lamp beside the path, lit with the garden path light.
    const lx = w * 0.62, ly = h * 0.6;
    g.fillStyle = ir ? '#303030' : shade([40, 40, 44], f);
    g.fillRect(lx, ly, Math.max(2, w * 0.006), h * 0.16);
    if (s.pathLight && s.day < 0.6) {
      const glow = g.createRadialGradient(lx, ly, 0, lx, ly, h * 0.22);
      glow.addColorStop(0, ir ? 'rgba(255,255,255,0.9)' : 'rgba(255,214,150,0.95)');
      glow.addColorStop(0.15, ir ? 'rgba(255,255,255,0.35)' : 'rgba(255,190,110,0.35)');
      glow.addColorStop(1, 'rgba(255,190,110,0)');
      g.fillStyle = glow;
      g.fillRect(lx - h * 0.22, ly - h * 0.22, h * 0.44, h * 0.44);
    }

    // The birch in front on the right, its crown moving in the wind.
    const tx = w * 0.86, sway = Math.sin(t * 1.1) * w * 0.004 * (0.4 + s.wind / 25);
    g.fillStyle = paint('trunk');
    g.beginPath();
    g.moveTo(tx - w * 0.018, h);
    g.lineTo(tx - w * 0.01 + sway * 0.3, h * 0.18);
    g.lineTo(tx + w * 0.01 + sway * 0.3, h * 0.18);
    g.lineTo(tx + w * 0.022, h);
    g.fill();
    g.fillStyle = ir ? '#555' : shade([60, 56, 50], f);
    for (let i = 0; i < 9; i++) g.fillRect(tx - w * 0.012, h * (0.3 + i * 0.07), w * (0.01 + r() * 0.012), h * 0.008);
    if (s.winter) {
      g.strokeStyle = paint('branch');
      g.lineWidth = Math.max(1, w * 0.003);
      for (let i = 0; i < 14; i++) {
        const y = h * (0.12 + i * 0.035), dir = i % 2 ? 1 : -1;
        g.beginPath();
        g.moveTo(tx + sway * 0.4, y + h * 0.06);
        g.quadraticCurveTo(tx + dir * w * 0.05 + sway, y, tx + dir * w * (0.08 + r() * 0.06) + sway * 1.5, y - h * 0.05);
        g.stroke();
      }
    } else {
      for (let i = 0; i < 26; i++) {
        const cx = tx + (r() - 0.5) * w * 0.2 + sway * (1 + r()), cy = h * (0.05 + r() * 0.32), cr = w * (0.025 + r() * 0.035);
        g.fillStyle = paint('crown', 0.75 + r() * 0.35);
        g.beginPath();
        g.arc(cx, cy, cr, 0, Math.PI * 2);
        g.fill();
      }
    }

    // Rain, a little different in every picture.
    if (s.condition === 'snowy') {
      const flakes = random(Math.floor(t * 8) + 3);
      g.fillStyle = 'rgba(255,255,255,0.8)';
      for (let i = 0; i < 160; i++) {
        g.beginPath();
        g.arc(flakes() * w, flakes() * h, Math.max(1, h * (0.002 + flakes() * 0.004)), 0, Math.PI * 2);
        g.fill();
      }
    }
    if (s.condition === 'rainy' || s.condition === 'lightning-rainy') {
      const drops = random(Math.floor(t * 8) + 1);
      g.strokeStyle = ir ? 'rgba(255,255,255,0.35)' : 'rgba(220,228,236,0.35)';
      g.lineWidth = 1;
      for (let i = 0; i < 140; i++) {
        const x = drops() * w, y = drops() * h;
        g.beginPath();
        g.moveTo(x, y);
        g.lineTo(x - w * 0.006, y + h * 0.04);
        g.stroke();
      }
    }

    // The infrared lamp lights what is near.
    if (ir) {
      const lamp = g.createRadialGradient(w * 0.5, h * 1.1, h * 0.2, w * 0.5, h * 1.1, h * 1.25);
      lamp.addColorStop(0, 'rgba(0,0,0,0)');
      lamp.addColorStop(1, 'rgba(0,0,0,0.75)');
      g.fillStyle = lamp;
      g.fillRect(0, 0, w, h);
    }
    vignette(g, w, h, ir ? 0.5 : 0.32);
    grain(g, w, h, ir ? 0.22 : 0.06, Math.floor(t * 8) + 7);
    if (ir) {
      g.save();
      g.globalCompositeOperation = 'saturation';
      g.fillStyle = '#808080';
      g.fillRect(0, 0, w, h);
      g.restore();
    }
    osd(g, w, h, CAMERAS['camera.garden'], d);
  }

  // The front door from the doorbell: plaster, the door, the house number, a
  // mat and a plant. The porch lamp lights it warm when it is on; without it
  // the camera sees in infrared at night.
  function frontDoor(g, w, h, d, s, t) {
    const lamp = s.porch && s.day < 0.6;
    const ir = s.day < 0.12 && !lamp;
    const f = ir ? 1 : lamp ? Math.max(0.55, s.day) : 0.38 + 0.62 * s.day;
    const warm = lamp ? [255, 214, 160] : [255, 255, 255];
    const tone = (c, k = 1) => {
      const base = ir ? grey(Math.round(c[0] * 0.3 + c[1] * 0.59 + c[2] * 0.11)) : c.map((v, i) => v * mix(1, warm[i] / 255, 0.6));
      return shade(base, f * k);
    };
    const r = random(9);

    g.fillStyle = tone([206, 200, 188]);
    g.fillRect(0, 0, w, h);
    for (let i = 0; i < 700; i++) {
      g.fillStyle = r() < 0.5 ? 'rgba(0,0,0,0.035)' : 'rgba(255,255,255,0.04)';
      g.fillRect(r() * w, r() * h * 0.82, 2, 2);
    }
    // The floor and the step.
    g.fillStyle = tone([150, 146, 140]);
    g.fillRect(0, h * 0.82, w, h * 0.18);
    g.fillStyle = tone([120, 116, 110]);
    for (let x = 0; x < w; x += w / 7) g.fillRect(x, h * 0.82, 1, h * 0.18);
    // The door in its frame, with a glass strip and a long handle.
    const dx = w * 0.37, dw = w * 0.26, top = h * 0.06, bottom = h * 0.82;
    g.fillStyle = tone([236, 234, 228]);
    g.fillRect(dx - w * 0.02, top - h * 0.03, dw + w * 0.04, bottom - top + h * 0.03);
    g.fillStyle = tone([54, 58, 62]);
    g.fillRect(dx, top, dw, bottom - top);
    g.fillStyle = ir ? '#3a3a3a' : lamp ? 'rgba(255,196,120,0.55)' : shade([150, 170, 186], f * 0.8);
    g.fillRect(dx + dw * 0.16, top + h * 0.06, dw * 0.12, bottom - top - h * 0.12);
    g.fillStyle = tone([190, 192, 194]);
    g.fillRect(dx + dw * 0.8, top + (bottom - top) * 0.36, Math.max(2, dw * 0.04), (bottom - top) * 0.3);
    // The house number and the porch lamp.
    g.font = `700 ${Math.round(h * 0.09)}px system-ui, sans-serif`;
    g.textBaseline = 'middle';
    g.fillStyle = tone([60, 60, 62]);
    g.fillText('12', dx + dw + w * 0.07, h * 0.34);
    const lx = dx - w * 0.1, ly = h * 0.3;
    g.fillStyle = tone([46, 46, 48]);
    g.fillRect(lx - w * 0.015, ly - h * 0.05, w * 0.03, h * 0.1);
    if (lamp) {
      const glow = g.createRadialGradient(lx, ly, 0, lx, ly, h * 0.6);
      glow.addColorStop(0, 'rgba(255,226,170,0.95)');
      glow.addColorStop(0.08, 'rgba(255,200,130,0.45)');
      glow.addColorStop(1, 'rgba(255,190,110,0)');
      g.fillStyle = glow;
      g.fillRect(0, 0, w, h);
    }
    // The mat, a plant in a pot.
    g.fillStyle = tone([66, 60, 52]);
    g.beginPath();
    g.moveTo(dx + dw * 0.05, h * 0.86);
    g.lineTo(dx + dw * 0.95, h * 0.86);
    g.lineTo(dx + dw * 1.05, h * 0.97);
    g.lineTo(dx - dw * 0.05, h * 0.97);
    g.fill();
    const px = dx + dw + w * 0.12;
    g.fillStyle = tone([170, 94, 62]);
    g.beginPath();
    g.moveTo(px - w * 0.05, h * 0.7);
    g.lineTo(px + w * 0.05, h * 0.7);
    g.lineTo(px + w * 0.038, h * 0.86);
    g.lineTo(px - w * 0.038, h * 0.86);
    g.fill();
    const sway = Math.sin(t * 0.9) * w * 0.002 * (0.4 + s.wind / 25);
    for (let i = 0; i < 18; i++) {
      g.fillStyle = tone(s.winter ? [64, 92, 58] : [62, 118, 52], 0.75 + r() * 0.4);
      g.beginPath();
      g.ellipse(px + (r() - 0.5) * w * 0.1 + sway, h * (0.5 + r() * 0.2), w * 0.018, h * 0.05, (r() - 0.5) * 1.6, 0, Math.PI * 2);
      g.fill();
    }
    if (ir) {
      const falloff = g.createRadialGradient(w / 2, h * 0.55, h * 0.15, w / 2, h * 0.55, h * 0.95);
      falloff.addColorStop(0, 'rgba(0,0,0,0)');
      falloff.addColorStop(1, 'rgba(0,0,0,0.7)');
      g.fillStyle = falloff;
      g.fillRect(0, 0, w, h);
    }
    vignette(g, w, h, 0.55);
    grain(g, w, h, ir ? 0.22 : 0.07, Math.floor(t * 8) + 11);
    osd(g, w, h, CAMERAS['camera.front_door'], d);
  }

  // One picture of a camera at time d (`t`: seconds, for what moves).
  function drawCamera(entity, w, h, d, rotate = 0) {
    const canvas = new OffscreenCanvas(w, h);
    const g = canvas.getContext('2d');
    const s = house.scene(d);
    const t = d.getTime() / 1000;
    const turned = rotate === 90 || rotate === 270;
    const pw = turned ? h : w, ph = turned ? w : h;
    if (rotate) {
      g.translate(w / 2, h / 2);
      g.rotate((rotate * Math.PI) / 180);
      g.translate(-pw / 2, -ph / 2);
    }
    (entity === 'camera.front_door' ? frontDoor : garden)(g, pw, ph, d, s, t);
    return canvas;
  }

  // ---- Picture topics ----

  const TOPIC = /^(media_player|camera|image)\/([a-z0-9_]+)\/image\/(\d+)x(\d+)(?:\/fit|\/original)?(?:\/on-[0-9a-f]{6})?(?:\/(?:(\d+)s|(live)))?$/;
  let queue = Promise.resolve();
  // Pictures are drawn one after the other, so a page full of tiles does not
  // hold the page.
  function later(work) {
    queue = queue.then(work).catch((error) => console.error('[DemoPictures] ' + error.stack));
    return queue;
  }
  function send(topic) {
    const p = wanted.get(topic);
    if (!p) return;
    later(async () => {
      if (!wanted.has(topic)) return;
      if (p.domain === 'media_player') {
        const song = house.song(p.entity);
        if (!song) return;
        house.publish(topic, await coverMessage(song, p.w));
      } else if (CAMERAS[p.entity]) {
        const jpeg = await jpegOf(drawCamera(p.entity, p.w, p.h, new Date()), MESSAGE_LIMIT);
        house.publish(topic, concat(encoder.encode(`HTIMG1 ${keyOf(jpeg)} ${p.w}x${p.h}\n`), jpeg));
      }
    });
  }

  // A Camera tile's video, paced as the Bridge does it (tile_video.py): two
  // pictures are on their way at most, the panel names the topic for each one
  // it has shown (shown()), and one that says nothing for 3 s gets another.
  async function video(topic, p) {
    const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
    let number = 0;
    while (wanted.get(topic) === p) {
      if (p.onTheWay >= 2) {
        await Promise.race([new Promise((resolve) => { p.room = resolve; }), sleep(3000)]);
        if (p.onTheWay >= 2) p.onTheWay = 1;
        continue;
      }
      const due = performance.now() + 1000 / TILE_FPS;
      const jpeg = await jpegOf(drawCamera(p.entity, p.w, p.h, new Date()), MESSAGE_LIMIT);
      if (wanted.get(topic) !== p) return;
      number += 1;
      p.onTheWay += 1;
      house.show(topic, concat(encoder.encode(`HTIMG1 ${number.toString(16).padStart(16, '0')} ${p.w}x${p.h}\n`), jpeg));
      await sleep(Math.max(0, due - performance.now()));
    }
  }

  // ---- The Camera popup's stream ----

  function hello(status, chunk) {
    const out = new Uint8Array(8);
    out.set(encoder.encode('HTC1'));
    new DataView(out.buffer).setUint16(4, status);
    new DataView(out.buffer).setUint16(6, chunk);
    return out;
  }
  function frameHeader(type, sequence, length) {
    const out = new Uint8Array(16);
    out.set(encoder.encode('HTF1'));
    out[4] = type;
    new DataView(out.buffer).setUint32(8, sequence);
    new DataView(out.buffer).setUint32(12, length);
    return out;
  }

  function serveStream(link) {
    let pending = new Uint8Array(0), stream = null, sequence = 0, sent = 0, timer = null, ended = false;
    const run = { stop };
    function stop(tell = true) {
      if (ended) return;
      ended = true;
      clearTimeout(timer);
      live.delete(run);
      if (tell) {
        link.send(frameHeader(3, sequence + 1, 0));
        link.close();
      }
    }
    async function next() {
      if (ended) return;
      const began = performance.now();
      const jpeg = await jpegOf(drawCamera(stream.entity, stream.w, stream.h, new Date(), stream.rotate), STREAM_LIMIT);
      if (ended) return;
      sequence += 1;
      sent = jpeg.length;
      link.send(concat(frameHeader(1, sequence, jpeg.length), jpeg));
      stream.due = began + 1000 / stream.fps;
    }
    return {
      data(bytes) {
        pending = concat(pending, bytes);
        if (!stream) {
          const end = pending.indexOf(10);
          if (end < 0) return;
          const line = decoder.decode(pending.subarray(0, end));
          pending = pending.slice(end + 1);
          const token = /^HTCAM\/1 ([0-9a-f]+)$/.exec(line);
          stream = token && tokens.get(token[1]);
          if (!stream) {
            console.log('[DemoPictures] Stream refused: unknown token');
            link.send(hello(1, 0));
            link.close();
            ended = true;
            return;
          }
          tokens.delete(token[1]);
          live.add(run);
          stream.run = run;
          link.send(hello(0, stream.chunk));
          console.log(`[DemoPictures] Stream of ${stream.entity}: ${stream.w}x${stream.h} at ${stream.fps} FPS`);
          next();
        }
        // The panel acknowledges every chunk; after the last one of a
        // picture the next follows at the stream's rate.
        while (pending.length >= 12) {
          const view = new DataView(pending.buffer, pending.byteOffset, 12);
          const total = view.getUint32(8);
          const seq = view.getUint32(4);
          pending = pending.slice(12);
          if (seq === sequence && total >= sent && !ended) {
            clearTimeout(timer);
            timer = setTimeout(next, Math.max(0, stream.due - performance.now()));
          }
        }
      },
      closed() {
        stop(false);
      },
    };
  }

  function camera(json) {
    const entity = String(json.entity_id || '');
    const command = String(json.command || '');
    if (command === 'close') {
      for (const run of [...live]) run.stop();
      return true;
    }
    if (command === 'frame') return true;
    if (command !== 'open') return false;
    if (!CAMERAS[entity]) {
      house.reply({ entity_id: entity, status: 'error', error: 'unknown_camera', protocol_version: 1 });
      return true;
    }
    const full = json.view === 'full';
    const w = Math.max(64, Math.min(1280, Number(json.width) || 752)) & ~7;
    const h = Math.max(16, Math.min(1280, Number(json.height) || 424)) & ~1;
    const fps = Math.max(1, Math.min(STREAM_FPS, Number(json.fps) || STREAM_FPS));
    const chunk = Math.max(1024, Math.min(32768, Number(json.chunk) || 8192));
    const token = Array.from(crypto.getRandomValues(new Uint8Array(12)), (b) => b.toString(16).padStart(2, '0')).join('');
    for (const run of [...live]) run.stop();
    tokens.clear();
    tokens.set(token, { entity, w, h, fps, chunk, rotate: full ? Number(json.rotate) || 0 : 0 });
    house.reply({ entity_id: entity, status: 'ready', url: `tcp://${ADDRESS}:${STREAM_PORT}/${token}`, width: w, height: h,
      fps, transport: 'tcp-ack-v1', framing: 'ack-jpeg-v1', protocol_version: 1, kind: 'live', view: full ? 'full' : 'popup' });
    return true;
  }

  panelNet.serve(STREAM_PORT, (link) => serveStream(link), ADDRESS);

  return {
    CAMERAS,
    keyOf,
    attach(demoHouse) { house = demoHouse; },
    // The panel subscribed a topic: a picture topic gets its picture, a
    // camera's again every few seconds while it stays subscribed.
    subscribed(topic) {
      if (!house || !topic.startsWith(house.prefix + '/')) return;
      const m = TOPIC.exec(topic.slice(house.prefix.length + 1));
      if (!m) return;
      const [, domain, object, w, h, every, isLive] = m;
      const old = wanted.get(topic);
      if (old) clearInterval(old.timer);
      const p = { domain, entity: `${domain}.${object}`, w: Number(w), h: Number(h), timer: null };
      wanted.set(topic, p);
      if (isLive && CAMERAS[p.entity]) {
        p.onTheWay = 0;
        video(topic, p).catch((error) => console.error('[DemoPictures] ' + error.stack));
        return;
      }
      send(topic);
      if (domain === 'camera') p.timer = setInterval(() => send(topic), (Number(every) || 10) * 1000);
    },
    unsubscribed(topic) {
      const p = wanted.get(topic);
      if (!p) return;
      clearInterval(p.timer);
      wanted.delete(topic);
    },
    // The panel has shown a picture of a tile's video, or thrown it away.
    shown(topic) {
      const p = wanted.get(topic);
      if (!p || p.onTheWay === undefined) return;
      p.onTheWay = Math.max(0, p.onTheWay - 1);
      if (p.room) p.room();
    },
    // A new song: its cover in every size a panel shows.
    songChanged(entity) {
      for (const [topic, p] of wanted) if (p.entity === entity) send(topic);
    },
    // The camera's look changed (a light on the picture): new stills now.
    cameraChanged() {
      for (const [topic, p] of wanted) if (p.domain === 'camera' && p.onTheWay === undefined) send(topic);
    },
    camera,
    // The link ended: nothing more is sent.
    reset() {
      for (const p of wanted.values()) clearInterval(p.timer);
      wanted.clear();
      tokens.clear();
      for (const run of [...live]) run.stop(false);
    },
  };
})();
