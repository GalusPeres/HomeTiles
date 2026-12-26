// The display picker of the site: size and product of a display, with the
// display drawn large and to scale beside the choice. Used by the start
// page; the displays come from the docs (devices.js, made by make-devices.mjs).
const Picker = (() => {
  const SIZES = [
    { inch: 10.1, w: 1280, h: 800 },
    { inch: 8, w: 1280, h: 800 },
    { inch: 7, w: 1024, h: 600 },
    { inch: 5, w: 1280, h: 720 },
    { inch: 4.3, w: 800, h: 480 },
    { inch: 4, w: 720, h: 720, also: [3.95] },
  ];
  // Real home screens per resolution, with the corner the tiles keep at the
  // screen edge (tile radius plus one grid gap), as in the demo.
  const SHOTS = { '1280x800': 47, '1024x600': 45, '1280x720': 52, '800x480': 34, '720x720': 52, '480x480': 34 };
  const RANK = { Tested: 0, Partial: 1, Experimental: 2, Pending: 3 };
  // Links to a maker's own page; the docs also link datasheets and issues.
  const SHOP = /(^|\.)(waveshare\.(com|net)|guition\.com|m5stack\.com|elecrow\.com)$/;
  const VERSION = /\s+([Vv]\d+(?:\.\d+)?)$/;
  const esc = (s) => String(s).replace(/[&<>"]/g, (c) => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c]);
  const best = (list) => list.slice().sort((a, b) => RANK[a.status] - RANK[b.status])[0];

  // One entry per product. The docs list a board once per ESP32-P4 chip
  // revision, which the flasher reads when it connects, and once per board
  // version, which is printed on the label and stays the buyer's choice.
  function group(devices) {
    const list = [];
    for (const d of devices) {
      const parts = d.name.replace(/\s*\(P4(?: v3\.x| pre-v3)?\)$/, '').split(/\s*\/\s*/);
      const brand = parts[0].split(' ')[0];
      for (const [i, part] of parts.entries()) {
        let name = i ? brand + ' ' + part : part;
        const v = name.match(VERSION);
        if (v) name = name.slice(0, v.index);
        let p = list.find((x) => x.chip === d.chip &&
          (x.name === name || x.name.startsWith(name + ' ') || name.startsWith(x.name + ' ')));
        if (!p) list.push(p = { name, chip: d.chip, inch: d.inch, w: d.w, h: d.h, devices: [], versions: [] });
        if (name.length > p.name.length) p.name = name;
        p.devices.push(d);
        if (v) {
          let version = p.versions.find((x) => x.label === v[1]);
          if (!version) p.versions.push(version = { label: v[1], devices: [] });
          version.devices.push(d);
        }
      }
    }
    for (const p of list) {
      p.status = best(p.devices).status;
      for (const v of p.versions) v.status = best(v.devices).status;
      p.versions.sort((a, b) => a.label.localeCompare(b.label, 'en', { numeric: true }));
      const page = p.devices.find((d) => d.link && SHOP.test(new URL(d.link).host));
      p.link = page ? page.link : '';
    }
    return list.sort((a, b) => RANK[a.status] - RANK[b.status] || a.name.localeCompare(b.name));
  }
  // What a visitor chooses, as in the docs installer: every one of its
  // profiles (PROFILES, made by make-devices.mjs from device-profiles.mjs),
  // shown per board; a board with several profiles asks for the version on
  // its label or for its ESP32-P4 revision. Each choice is one profile.
  function boards(profiles) {
    const list = [];
    for (const profile of profiles) {
      let p = list.find((x) => x.name === profile.product);
      if (!p) list.push(p = { name: profile.product, chip: profile.chip, inch: profile.inch, w: profile.w, h: profile.h, profiles: [], link: '' });
      p.profiles.push(profile);
      try { if (!p.link && profile.link && SHOP.test(new URL(profile.link).host)) p.link = profile.link; } catch {}
    }
    for (const p of list) {
      p.status = best(p.profiles).status;
      p.profile = p.profiles.length === 1 ? p.profiles[0] : null;
      p.versions = p.profiles.length < 2 ? [] : p.profiles
        .map((profile) => ({ label: profile.variant, status: profile.status, profile }))
        .sort((a, b) => a.label.localeCompare(b.label, 'en', { numeric: true }));
      p.ask = p.profiles.some((profile) => /v3\.[01]/.test(profile.variant)) ? 'ESP32-P4 revision:' : 'Version on its label:';
      // A page for every board: the maker's shop page, else the docs' page.
      p.page = p.link || (p.profiles.find((profile) => profile.link) || {}).link || '';
    }
    return list.sort((a, b) => RANK[a.status] - RANK[b.status] || a.name.localeCompare(b.name));
  }
  const products = (size) => boards(PROFILES.filter((x) => x.inch === size.inch || (size.also || []).includes(x.inch)));
  // Everything the docs installer can flash: its profiles.
  // Panels, not installer profiles: versions and chip revisions of one
  // panel count once.
  const count = () => new Set(SIZES.flatMap((s) => products(s).map((x) => x.name))).size;

  // Glass width relative to the 10.1 inch screen, which fills the stage.
  const BIG = 10.1 * 1280 / Math.hypot(1280, 800);
  const BEZEL = 0.014;

  // The picker: the stage on one side, size and model on the other.
  // on.size(size) and on.product(product, version) report the choices.
  function mount(root, on) {
    root.innerHTML = '<div class="pk-stage"><span class="pk-ghost"><em>10.1″</em></span><span class="pk-dev"><img alt=""></span></div>' +
      '<div class="pk-side"><label>Size</label><div class="pk-seg">' +
      SIZES.map((s, i) => '<button data-i="' + i + '">' + s.inch + '″</button>').join('') +
      '</div><label>Model</label><div class="pk-models"></div></div>';
    const dev = root.querySelector('.pk-dev'), img = dev.querySelector('img');
    const ghost = root.querySelector('.pk-ghost'), models = root.querySelector('.pk-models');

    // A screen without a picture (the upright 480 x 800 one) keeps the last.
    function draw(inch, w, h) {
      const corner = SHOTS[w + 'x' + h];
      if (!corner) return;
      const f = inch * w / Math.hypot(w, h) / BIG;
      const inner = corner / w * (f - 2 * BEZEL);
      dev.style.setProperty('--f', f.toFixed(4));
      dev.style.setProperty('--r', (inner + BEZEL).toFixed(4));
      img.style.setProperty('--r', inner.toFixed(4));
      img.src = 'img/home-' + w + 'x' + h + '.png';
      ghost.classList.toggle('off', f > 0.99);
    }

    function pickSize(i) {
      const size = SIZES[i];
      for (const b of root.querySelectorAll('.pk-seg button')) b.classList.toggle('on', +b.dataset.i === i);
      draw(size.inch, size.w, size.h);
      const list = products(size);
      models.innerHTML = list.map((p, n) => {
        const meta = ['<span class="tag ' + p.status + '">' + p.status + '</span>' + p.chip];
        if (p.versions.length > 1) meta.push('version on the label');
        if (p.link) meta.push('<a href="' + esc(p.link) + '" target="_blank" rel="noopener">Product page ↗</a>');
        const choose = p.versions.length > 1
          ? p.versions.map((v, j) => '<button class="btn sec" data-v="' + j + '">' + esc(v.label) + '</button>').join('')
          : '<button class="btn sec">This one</button>';
        return '<div class="pk-model" data-n="' + n + '"><div class="name"><b>' + esc(p.name) + '</b><small>' + meta.join(' · ') +
          '</small></div><span class="act">' + choose + '</span></div>';
      }).join('');
      for (const row of models.querySelectorAll('.pk-model')) {
        const p = list[+row.dataset.n];
        for (const b of row.querySelectorAll('button')) b.onclick = () => {
          const version = b.dataset.v === undefined ? null : p.versions[+b.dataset.v];
          for (const r of models.querySelectorAll('.pk-model')) {
            const tag = r.querySelector('.tag'), status = r === row && version ? version.status : list[+r.dataset.n].status;
            r.classList.toggle('on', r === row);
            tag.className = 'tag ' + status;
            tag.textContent = status;
          }
          for (const x of models.querySelectorAll('button')) x.classList.toggle('on', x === b);
          draw(p.inch, p.w, p.h);
          on.product(p, version);
        };
      }
      on.size(size);
    }
    for (const b of root.querySelectorAll('.pk-seg button')) b.onclick = () => pickSize(+b.dataset.i);
    pickSize(0);
  }

  return { SIZES, group, products, count, mount, esc };
})();
