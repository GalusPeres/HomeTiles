// The demo home behind the demo Bridge (bridge.js): a family house in central
// Europe whose values follow the visitor's clock and the time of year (no sun
// power at night, heating in winter, lights on in the evening). It sends what
// the HomeTiles Bridge sends (formats of custom_components/tab5_lvgl) and
// answers the panel's commands the way Home Assistant would change the
// entities. Entities are those of the docs dashboard (ha-dummy-sim
// doku-config.mjs).
'use strict';

const demoHouse = (() => {
  const PREFIX = 'ha/statestream';
  const DAY = 86400000;
  let link = null;           // {id, base, deviceId}
  const entities = new Map(); // entity id -> {domain, name, icon, ...state}

  // ---- Time and weather model ----

  const clamp = (v, lo, hi) => Math.min(hi, Math.max(lo, v));
  const round = (v, d = 0) => Math.round(v * 10 ** d) / 10 ** d;
  const hourOf = (d) => d.getHours() + d.getMinutes() / 60;
  const dayOfYear = (d) => Math.floor((d - new Date(d.getFullYear(), 0, 1)) / DAY) + 1;
  // A repeatable number 0..1 per text (the same day looks the same for everyone).
  function seed(text) {
    let h = 2166136261;
    for (const c of text) h = Math.imul(h ^ c.charCodeAt(0), 16777619);
    return ((h >>> 0) % 100000) / 100000;
  }
  const dateKey = (d) => `${d.getFullYear()}-${d.getMonth() + 1}-${d.getDate()}`;

  // Munich-like latitude: day length 8.3 h in December, 16 h in June.
  function sun(d) {
    const length = 12.1 + 3.9 * Math.sin((2 * Math.PI * (dayOfYear(d) - 80)) / 365);
    const offset = -d.getTimezoneOffset() / 60;  // 1 in winter, 2 in summer (CET/CEST)
    const noon = 12.2 + (offset - 1);
    return { rise: noon - length / 2, set: noon + length / 2 };
  }
  // Monthly low/high air temperatures and the sun's clear-sky peak (kW, 9 kWp).
  const CLIMATE = [[-3, 3, 2.3], [-3, 5, 3.4], [0, 10, 5.0], [4, 15, 6.2], [8, 19, 6.8], [12, 23, 7.1],
    [14, 25, 7.0], [13, 25, 6.4], [10, 20, 5.2], [6, 14, 3.6], [1, 8, 2.2], [-2, 4, 1.9]];
  const WINTER = (d) => [10, 11, 0, 1, 2].includes(d.getMonth());
  const CONDITIONS_WINTER = ['cloudy', 'partlycloudy', 'fog', 'partlycloudy', 'cloudy', 'snowy', 'sunny', 'rainy'];
  const CONDITIONS_SUMMER = ['sunny', 'partlycloudy', 'sunny', 'cloudy', 'partlycloudy', 'lightning-rainy', 'rainy', 'sunny'];
  function condition(d) {
    const list = WINTER(d) ? CONDITIONS_WINTER : CONDITIONS_SUMMER;
    return list[Math.floor(seed('weather ' + dateKey(d)) * list.length)];
  }
  const CLOUD = { sunny: 1, partlycloudy: 0.72, cloudy: 0.42, fog: 0.3, rainy: 0.25, snowy: 0.2, 'lightning-rainy': 0.3 };
  function dayTemps(d) {
    const [lo, hi] = CLIMATE[d.getMonth()];
    const shift = (seed('temp ' + dateKey(d)) - 0.5) * 5;
    return { low: round(lo + shift, 0), high: round(hi + shift, 0) };
  }
  // Repeatable noise: a hash per whole step of `period` and a smooth step
  // between neighbours, so a value at a time is the same on every call and
  // for every visitor (history and the live state agree).
  function hash(key, n) {
    let h = 2166136261 ^ n;
    for (let i = 0; i < key.length; i++) h = Math.imul(h ^ key.charCodeAt(i), 16777619);
    h = Math.imul(h ^ (h >>> 15), 2246822507);
    h = Math.imul(h ^ (h >>> 13), 3266489909);
    return ((h ^ (h >>> 16)) >>> 0) / 4294967296;
  }
  function noise(key, t, period) {
    const x = t / period, i = Math.floor(x), f = x - i, s = f * f * (3 - 2 * f);
    return hash(key, i) * (1 - s) + hash(key, i + 1) * s;
  }
  const wobble = (key, t, period, amplitude) => (noise(key, t, period) - 0.5) * 2 * amplitude;
  const between = (h, a, b) => h >= a && h < b;
  // A time that moves a little from day to day (hours).
  const vary = (key, d, span) => (hash(key + dateKey(d), 7) - 0.5) * span;

  function outdoor(d) {
    const { low, high } = dayTemps(d);
    const h = hourOf(d), t = d.getTime();
    const f = h < 6 ? 0 : h < 15 ? (1 - Math.cos((Math.PI * (h - 6)) / 9)) / 2 : (1 + Math.cos((Math.PI * (h - 15)) / 15)) / 2;
    return round(low + (high - low) * f + wobble('air', t, 40 * 60000, 0.35) + wobble('front', t, 5 * 3600000, 0.8), 1);
  }
  // Clear sky times the clouds of the day's weather: on a partly cloudy day
  // clouds pass in short dips, an overcast day stays low and uneven.
  function clouds(d) {
    const c = condition(d), t = d.getTime();
    if (c === 'sunny') return 0.96 - 0.07 * noise('haze', t, 9 * 60000);
    if (c === 'partlycloudy') {
      const pass = noise('cloud', t, 13 * 60000);
      const dip = pass > 0.5 ? Math.min(1, (pass - 0.5) / 0.18) : 0;
      return 0.94 - dip * (0.45 + 0.35 * noise('depth', t, 29 * 60000));
    }
    if (c === 'cloudy') return 0.24 + 0.22 * noise('overcast', t, 21 * 60000);
    return 0.08 + 0.12 * noise('grey', t, 26 * 60000);
  }
  function solar(d) {
    const { rise, set } = sun(d);
    const h = hourOf(d);
    if (h <= rise || h >= set) return 0;
    const clear = CLIMATE[d.getMonth()][2] * 1000 * Math.pow(Math.sin((Math.PI * (h - rise)) / (set - rise)), 1.3);
    return Math.max(0, Math.round(clear * clouds(d)));
  }
  // Fridge and freezer: the compressor runs for a while, then rests.
  function cycle(key, t, onMinutes, offMinutes, watts) {
    const period = (onMinutes + offMinutes) * 60000;
    const phase = ((t + hash(key, 0) * period) % period) / period;
    return phase < onMinutes / (onMinutes + offMinutes) ? watts : 3;
  }
  // When the machines run on day d (hours): wash, the second wash, dryer,
  // dishwasher; they move a little from day to day.
  function runs(d) {
    const wash = 9 + vary('wash', d, 1.2), wash2 = 16 + vary('wash2', d, 1.5);
    return { wash, wash2, dry: wash + 2.4, dishes: 19.6 + vary('dishes', d, 1), cook: 18 + vary('cook', d, 0.8),
      tea: 6.7 + vary('tea', d, 0.6) };
  }
  // The appliances' watts at time d.
  function appliances(d) {
    const h = hourOf(d), t = d.getTime(), r = runs(d);
    const washer = (start) => between(h, start, start + 0.3) ? 1950 + 80 * noise('heat', t, 60000)
      : between(h, start + 0.3, start + 2.1) ? 90 + 330 * noise('drum', t, 70000)
      : between(h, start + 2.1, start + 2.3) ? 420 + 200 * noise('spin', t, 40000) : 0;
    return {
      fridge: cycle('fridge', t, 17, 29, 88),
      freezer: cycle('freezer', t, 23, 34, 112),
      washer: Math.round(washer(r.wash) || washer(r.wash2)),
      dryer: between(h, r.dry, r.dry + 1.5) ? Math.round(700 + 350 * noise('dryer', t, 3 * 60000)) : 0,
      oven: between(h, r.cook, r.cook + 1.1) ? Math.round(900 + 1100 * noise('hob', t, 4 * 60000)) : 0,
      dishwasher: between(h, r.dishes, r.dishes + 0.33) ? 2050 : between(h, r.dishes + 0.33, r.dishes + 1.6) ? 75
        : between(h, r.dishes + 1.6, r.dishes + 1.8) ? 1900 : 0,
      kettle: between(h, r.tea, r.tea + 0.05) ? 2150 : 0,
    };
  }
  function load(d) {
    const h = hourOf(d), t = d.getTime();
    let w = 105 + (WINTER(d) ? 65 : 10) + 18 * noise('standby', t, 7 * 60000);  // network, standby, heating pumps
    if (between(h, 6.4, 8.3)) w += 140 + 160 * noise('morning', t, 6 * 60000);    // lights, radio, coffee
    if (between(h, 11.8, 13)) w += 90 + 120 * noise('noon', t, 8 * 60000);
    if (between(h, 9, 17)) w += 45 * noise('laptop', t, 25 * 60000);
    if (between(h, 16.8, 23.2)) w += 170 + 140 * noise('evening', t, 12 * 60000);  // lights, TV
    const a = appliances(d);
    for (const k in a) w += a[k];
    return Math.round(w);
  }

  // ---- Doors and motion ----

  // The front door opens when people leave and come home and for the mail;
  // the hall's motion sensor sees them walk by (it stays on a minute or two
  // after the last movement), at night rarely. Each day has its own times.
  // Windows: [from hour, to hour, events, shortest s, longest s].
  const DOOR_DAY = [[7.1, 7.9, 3, 15, 70], [11, 14.5, 1, 25, 80], [15.2, 17.9, 3, 12, 50], [18.2, 20.4, 2, 12, 45]];
  const DOOR_FREE_DAY = [[9.5, 11.5, 2, 20, 80], [13, 16, 2, 15, 60], [17.5, 20, 2, 12, 45]];
  const MOTION = [[0, 6.3, 1, 60, 140], [6.3, 8.6, 16, 50, 150], [8.6, 12, 5, 45, 120], [12, 13.6, 7, 45, 120],
    [13.6, 16, 4, 45, 120], [16, 22.6, 26, 45, 150], [22.6, 24, 3, 45, 120]];
  const eventDays = new Map();
  function eventsOfDay(id, midnight) {
    const key = id + ' ' + midnight;
    if (eventDays.has(key)) return eventDays.get(key);
    const d = new Date(midnight);
    const weekend = d.getDay() === 0 || d.getDay() === 6;
    const plan = id === 'binary_sensor.front_door' ? (weekend ? DOOR_FREE_DAY : DOOR_DAY) : MOTION;
    const list = [];
    plan.forEach(([from, to, count, shortest, longest], w) => {
      const n = Math.max(0, Math.round(count * (0.7 + 0.6 * hash(key + w, 1))));
      for (let i = 0; i < n; i++) {
        const at = midnight + (from + (to - from) * hash(key + w, 10 + i)) * 3600000;
        list.push([at, at + (shortest + (longest - shortest) * hash(key + w, 100 + i)) * 1000]);
      }
    });
    list.sort((a, b) => a[0] - b[0]);
    // Overlapping times are one long event.
    const merged = [];
    for (const [a, b] of list) {
      if (merged.length && a <= merged[merged.length - 1][1]) merged[merged.length - 1][1] = Math.max(merged[merged.length - 1][1], b);
      else merged.push([a, b]);
    }
    if (eventDays.size > 200) eventDays.clear();
    eventDays.set(key, merged);
    return merged;
  }
  // The events between two times (ms), up to now.
  function eventsBetween(id, from, to) {
    const out = [];
    const day = new Date(from);
    day.setHours(0, 0, 0, 0);
    for (let m = day.getTime() - DAY; m < to; m += DAY) {
      const midnight = new Date(m);
      midnight.setHours(0, 0, 0, 0);
      for (const [a, b] of eventsOfDay(id, midnight.getTime())) if (b > from && a < to) out.push([a, b]);
    }
    return out;
  }
  function binaryNow(id, now = Date.now()) {
    const recent = eventsBetween(id, now - 2 * DAY, now).filter(([a]) => a <= now);
    const last = recent[recent.length - 1];
    if (!last) return { on: false, changed: now - 3600000 };
    return last[1] > now ? { on: true, changed: last[0] } : { on: false, changed: last[1] };
  }
  const BINARY_STATES = ['off', 'on', 'unknown', 'unavailable'];
  // Home Assistant's history of an on/off sensor in the Bridge's form
  // (binary_history.py): its segments, the newest changes and the day or
  // week as 768 two-bit cells.
  function binaryHistoryResponse(request) {
    const e = entities.get(String(request.entity_id || ''));
    const hours = Number(request.hours) === 168 ? 168 : 24;
    const limit = clamp(Math.round(Number(request.max_transitions) || 48), 2, 96);
    const end = Math.floor(Date.now() / 1000), start = end - hours * 3600;
    if (!e || e.domain !== 'binary_sensor') {
      return { version: 1, kind: 'binary', entity_id: String(request.entity_id || ''), error: 'unknown_entity' };
    }
    const transitions = [];
    for (const [a, b] of eventsBetween(e.id, start * 1000, end * 1000)) {
      if (a / 1000 > start) transitions.push([Math.floor(a / 1000), 'on']);
      if (b / 1000 < end) transitions.push([Math.floor(b / 1000), 'off']);
    }
    const initial = binaryNow(e.id, start * 1000).on ? 'on' : 'off';
    const exact = [];
    let segStart = start, state = initial;
    for (const [at, next] of transitions) {
      if (at > segStart) exact.push({ start: segStart, end: at, state });
      segStart = at;
      state = next;
    }
    if (segStart < end) exact.push({ start: segStart, end, state });
    // The cells: "on" wins a cell, so a short opening is never lost.
    const POINTS = 768, span = end - start;
    const codes = new Array(POINTS).fill(2), rank = new Array(POINTS).fill(0);
    const PRIORITY = { off: 1, unknown: 2, unavailable: 3, on: 4 };
    for (const s of exact) {
      const first = Math.max(0, Math.min(POINTS - 1, Math.floor(((s.start - start) * POINTS) / span)));
      const last = Math.max(first, Math.min(POINTS - 1, Math.floor(((s.end - start) * POINTS - 1) / span)));
      for (let i = first; i <= last; i++) {
        if (PRIORITY[s.state] > rank[i]) { codes[i] = BINARY_STATES.indexOf(s.state); rank[i] = PRIORITY[s.state]; }
      }
    }
    let hex = '';
    for (let i = 0; i < POINTS; i += 4) {
      const byte = (codes[i] << 6) | (codes[i + 1] << 4) | (codes[i + 2] << 2) | codes[i + 3];
      hex += byte.toString(16).padStart(2, '0');
    }
    let segments = exact;
    if (exact.length > limit) {
      segments = [];
      for (let b = 0; b < limit; b++) {
        const p0 = Math.floor((b * POINTS) / limit), p1 = Math.max(p0 + 1, Math.floor(((b + 1) * POINTS) / limit));
        let best = codes[p0];
        for (let i = p0; i < p1; i++) if (PRIORITY[BINARY_STATES[codes[i]]] > PRIORITY[BINARY_STATES[best]]) best = codes[i];
        const s0 = start + Math.floor((span * b) / limit), s1 = start + Math.floor((span * (b + 1)) / limit);
        const st = BINARY_STATES[best];
        if (segments.length && segments[segments.length - 1].state === st) segments[segments.length - 1].end = s1;
        else segments.push({ start: s0, end: s1, state: st });
      }
    }
    const now = binaryNow(e.id);
    return { version: 1, kind: 'binary', entity_id: e.id, hours, range_start: start, range_end: end, history_available: true,
      current: now.on ? 'on' : 'off', available: true, device_class: e.device_class, last_changed: Math.floor(now.changed / 1000),
      timeline_points: POINTS, timeline_encoding: '2bit-hex', timeline_data: hex, timeline_complete: true, segments,
      activity: transitions.slice(-limit).map(([timestamp, s]) => ({ timestamp, state: s })) };
  }

  // ---- The rooms, step by step ----

  // Five weeks in steps of five minutes, extended as time goes on: each room
  // heats with its radiator while the thermostat calls for it (it switches
  // 0.2 K below and above its target) and cools towards the outdoor air;
  // people, cooking and the sun warm it. Humidity and CO2 follow the people,
  // the cooking, the night and the airing in the morning and the evening.
  const STEP = 5 * 60000;
  const ROOMS = {
    living_room: { day: 21.5, night: 19, from: 6, to: 22.5, people: [[6.6, 8.2, 2], [17.2, 23, 3]], humid: 44, sun: 0.05 },
    bedroom: { day: 19, night: 18, from: 6.2, to: 21.5, people: [[22.8, 24, 2], [0, 6.4, 2]], humid: 48, sun: 0.02 },
    office: { day: 21, night: 18.5, from: 7.5, to: 18.5, people: [[8.5, 12, 1], [13, 17.5, 1]], humid: 41, sun: 0.03 },
    kids_room: { day: 20.5, night: 19, from: 6.5, to: 20.5, people: [[15, 19.5, 1], [20, 24, 1], [0, 6.6, 1]], humid: 46, sun: 0.03 },
  };
  const overrides = {};  // room -> [{at, target}] set from the panel
  const sims = {};
  function presence(room, d) {
    const h = hourOf(d);
    return ROOMS[room].people.reduce((n, [a, b, c]) => n + (between(h, a, b) ? c : 0), 0);
  }
  function targetOf(room, d) {
    const r = ROOMS[room], h = hourOf(d);
    let target = between(h, r.from, r.to) ? r.day : r.night;
    for (const o of overrides[room] || []) if (o.at <= d.getTime()) target = o.target;
    return target;
  }
  function airing(room, d) {
    const h = hourOf(d);
    return (room === 'bedroom' && between(h, 6.5, 6.7)) || (room === 'living_room' && (between(h, 7.8, 7.95) || between(h, 21.6, 21.8)));
  }
  // All rooms together, so the weather, the sun and the appliances are worked
  // out once per step.
  let world = null;
  function simulate(room, until) {
    if (!world) {
      const start = Math.floor((Date.now() - 32 * DAY) / STEP) * STEP;
      world = { start, length: 1 };
      for (const name of Object.keys(ROOMS)) {
        sims[name] = { start, temp: [ROOMS[name].night], heat: [0], humid: [ROOMS[name].humid], co2: [450] };
      }
    }
    const began = performance.now(), last = world.start + (world.length - 1) * STEP;
    let steps = 0;
    for (let t = last + STEP; t <= until; t += STEP) {
      const d = new Date(t), out = outdoor(d), winter = WINTER(d), sunWatts = solar(d), oven = appliances(d).oven > 0;
      for (const name of Object.keys(ROOMS)) {
        const s = sims[name], r = ROOMS[name], i = s.temp.length - 1, people = presence(name, d), open = airing(name, d);
        let temp = s.temp[i], heat = s.heat[i];
        if (winter) {
          const target = targetOf(name, d);
          if (temp < target - 0.2) heat = 1;
          else if (temp > target + 0.2) heat = 0;
        } else heat = 0;
        const cooking = name === 'living_room' && oven;
        temp += heat * 0.085 - (0.0019 + (open ? 0.012 : 0) + 0.0005 * noise('draught' + name, t, 40 * 60000)) * (temp - out)
          + people * 0.006 + (cooking ? 0.012 : 0) + r.sun * sunWatts / 12000;
        if (!winter) temp += (22.5 + 0.3 * (out - 20) - temp) * 0.02;
        const humidTarget = r.humid + people * 1.6 + (cooking ? 7 : 0) - (open ? 9 : 0) + wobble('rh' + name, t, 50 * 60000, 1.2);
        const humid = s.humid[i] + (humidTarget - s.humid[i]) * (open ? 0.35 : 0.07);
        // An empty room settles a little above the outdoor air (furniture, plants, the neighbours' flats).
        const co2 = s.co2[i] + people * 11 - (open ? 0.45 : 0.045) * (s.co2[i] - (open ? 425 : 470)) + wobble('co2' + name, t, 20 * 60000, 3);
        s.temp.push(temp); s.heat.push(heat); s.humid.push(humid); s.co2.push(co2);
      }
      world.length++;
      steps++;
    }
    if (steps > 500) console.log(`[DemoHouse] Rooms simulated: ${steps} steps in ${Math.round(performance.now() - began)} ms`);
    return sims[room];
  }
  // A room's value at time d (temp, heat, humid or co2), between its steps.
  function roomAt(room, key, d) {
    const t = d.getTime(), s = simulate(room, t);
    const x = Math.max(0, (t - s.start) / STEP), i = Math.min(Math.floor(x), s.temp.length - 1);
    const j = Math.min(i + 1, s.temp.length - 1), f = x - Math.floor(x);
    return s[key][i] + (s[key][j] - s[key][i]) * f;
  }
  // A new target from the panel: the room follows from now on.
  function setTarget(room, target) {
    const now = Date.now();
    (overrides[room] = overrides[room] || []).push({ at: now, target });
    if (!world) return;
    const keepSteps = Math.max(1, Math.min(world.length, Math.floor((now - world.start) / STEP) + 1));
    world.length = keepSteps;
    for (const s of Object.values(sims)) for (const k of ['temp', 'heat', 'humid', 'co2']) s[k].length = keepSteps;
  }

  // A day from midnight to `until` in quarter hours: kWh per hour for every
  // source and appliance. The battery (10 kWh) charges from spare sun power
  // and covers the house when the sun does not; the grid takes the rest.
  const KEYS = ['solar_south', 'solar_west', 'grid_in', 'grid_out', 'batt_in', 'batt_out', 'home', 'fridge', 'washer',
    'dryer', 'oven', 'dishwasher'];
  const days = new Map();
  const ENERGY = [
    { id: 'sensor.solar_south_energy', category: 'solar', sign: 1, name: 'Solar south', key: 'solar_south', icon: 'solar-panel' },
    { id: 'sensor.solar_west_energy', category: 'solar', sign: 1, name: 'Solar west', key: 'solar_west', icon: 'solar-panel' },
    { id: 'sensor.grid_energy_import', category: 'grid', sign: 1, name: 'Grid import', key: 'grid_in', icon: 'transmission-tower-import' },
    { id: 'sensor.grid_energy_export', category: 'grid', sign: -1, name: 'Grid export', key: 'grid_out', icon: 'transmission-tower-export' },
    { id: 'sensor.battery_energy_out', category: 'battery', sign: 1, name: 'Battery discharge', key: 'batt_out', icon: 'battery-arrow-down' },
    { id: 'sensor.battery_energy_in', category: 'battery', sign: -1, name: 'Battery charge', key: 'batt_in', icon: 'battery-arrow-up' },
    { id: 'sensor.fridge_energy', category: 'device', sign: 1, name: 'Fridge', key: 'fridge', icon: 'fridge' },
    { id: 'sensor.oven_energy', category: 'device', sign: 1, name: 'Oven', key: 'oven', icon: 'stove' },
    { id: 'sensor.washing_machine_energy', category: 'device', sign: 1, name: 'Washing machine', key: 'washer', icon: 'washing-machine' },
    { id: 'sensor.dryer_energy', category: 'device', sign: 1, name: 'Dryer', key: 'dryer', icon: 'tumble-dryer' },
    { id: 'sensor.dishwasher_energy', category: 'device', sign: 1, name: 'Dishwasher', key: 'dishwasher', icon: 'dishwasher' },
  ];
  const TOTALS = { solar: 'Solar total', grid: 'Grid total', battery: 'Battery total', device: 'Devices total' };
  const ELECTRIC = ['solar', 'grid', 'battery'];
  function houseDay(until) {
    const midnight = new Date(until);
    midnight.setHours(0, 0, 0, 0);
    const step = 900000;
    const end = Math.floor(until.getTime() / step) * step;
    const key = midnight.getTime() + ':' + end;
    if (days.has(key)) return days.get(key);
    let soc = WINTER(midnight) ? 0.34 : 0.52, batteryW = 0, gridW = 0;
    const hours = Object.fromEntries(KEYS.map((k) => [k, new Array(24).fill(0)]));
    for (let t = midnight.getTime(); t <= end; t += step) {
      const at = new Date(t), hour = at.getHours();
      const pv = solar(at), house = load(at), a = appliances(at);
      let battery = 0;  // + discharging, - charging
      if (pv > house) battery = -Math.min(pv - house, 3800, (0.97 - soc) * 40000);
      else battery = Math.min(house - pv, 3500, Math.max(0, (soc - 0.1) * 40000));
      soc = clamp(soc - battery / 40000, 0.05, 0.98);
      const grid = house - pv - battery;
      const add = (k, w) => { hours[k][hour] += w / 4000; };
      add('solar_south', pv * 0.62); add('solar_west', pv * 0.38);
      add(grid > 0 ? 'grid_in' : 'grid_out', Math.abs(grid));
      add(battery > 0 ? 'batt_out' : 'batt_in', Math.abs(battery));
      add('home', house);
      for (const k of ['fridge', 'washer', 'dryer', 'oven', 'dishwasher']) add(k, a[k]);
      batteryW = battery; gridW = grid;
    }
    const day = { hours, soc: Math.round(soc * 100), batteryW: Math.round(batteryW / 10) * 10, gridW: Math.round(gridW / 10) * 10 };
    if (days.size > 400) days.clear();
    days.set(key, day);
    return day;
  }
  const energyDay = (d) => houseDay(d);

  // ---- The entities ----

  const evening = (d) => { const h = hourOf(d), s = sun(d); return h >= s.set - 0.5 && h < 23.2; };
  const night = (d) => { const h = hourOf(d); return h >= 23.2 || h < 6.2; };
  const morning = (d) => { const h = hourOf(d); return h >= 6.2 && h < 8.2; };
  function kelvinRgb(kelvin) {
    const t = kelvin / 100;
    const c = (v) => clamp(Math.round(v), 0, 255);
    const r = t <= 66 ? 255 : c(329.698727446 * Math.pow(t - 60, -0.1332047592));
    const g = c(t <= 66 ? 99.4708025861 * Math.log(t) - 161.1195681661 : 288.1221695283 * Math.pow(t - 60, -0.0755148492));
    const b = t >= 66 ? 255 : t <= 19 ? 0 : c(138.5177312231 * Math.log(t - 10) - 305.0447927307);
    return [r, g, b];
  }
  function rgbHs([r, g, b]) {
    const max = Math.max(r, g, b), min = Math.min(r, g, b);
    let h = 0;
    if (max !== min) {
      if (max === r) h = ((g - b) / (max - min)) * 60;
      else if (max === g) h = (2 + (b - r) / (max - min)) * 60;
      else h = (4 + (r - g) / (max - min)) * 60;
    }
    return [round(((h % 360) + 360) % 360, 1), round(max ? ((max - min) / max) * 100 : 0, 1)];
  }
  function hsRgb([h, s]) {
    const f = (n) => { const k = (n + h / 60) % 6; return 255 * (1 - (s / 100) * Math.max(0, Math.min(k, 4 - k, 1))); };
    return [Math.round(f(5)), Math.round(f(3)), Math.round(f(1))];
  }

  function add(id, fields) {
    const domain = id.split('.')[0];
    if (fields.at && !fields.value) fields.value = () => fields.at(new Date());
    entities.set(id, { id, domain, ...fields });
  }
  // A light: on with brightness (%) and Kelvin, or a color (hue, saturation).
  function light(id, name, on, brightness = 70, kelvin = 2700, hs = null, icon = '') {
    add(id, { name, icon, on, brightness, kelvin, hs, modes: hs ? ['color_temp', 'hs'] : ['color_temp'] });
  }

  function populate(d) {
    const ev = evening(d), mo = morning(d), dark = ev || night(d);
    const winter = WINTER(d);
    // Each sensor's value at a time (`at`); its state is the value now. The
    // rooms come from the simulation above.
    const sensor = (id, fields) => add(id, fields);
    const room = (slug, key, digits) => (at) => round(roomAt(slug, key, at), digits);
    for (const [slug, label] of [['living_room', 'Living room'], ['bedroom', 'Bedroom'], ['office', 'Office'], ['kids_room', 'Kids room']]) {
      sensor(`sensor.${slug}_temperature`, { name: label + ' temperature', unit: '°C', icon: 'thermometer', at: room(slug, 'temp', 1) });
      sensor(`sensor.${slug}_humidity`, { name: label + ' humidity', unit: '%', icon: 'water-percent', at: room(slug, 'humid', 0) });
    }
    sensor('sensor.outdoor_temperature', { name: 'Outdoor temperature', unit: '°C', icon: 'thermometer', at: (at) => outdoor(at) });
    sensor('sensor.outdoor_humidity', { name: 'Outdoor humidity', unit: '%', icon: 'water-percent',
      at: (at) => Math.round(clamp((winter ? 88 : 64) - 1.6 * (outdoor(at) - dayTemps(at).low) + wobble('ohum', at.getTime(), 45 * 60000, 3), 35, 99)) });
    sensor('sensor.wind_speed', { name: 'Wind speed', unit: 'km/h', icon: 'weather-windy',
      at: (at) => Math.round(6 + 9 * seed('wind ' + dateKey(at)) + 7 * noise('gust', at.getTime(), 4 * 60000)) });
    sensor('sensor.living_room_co2', { name: 'Living room CO2', unit: 'ppm', icon: 'molecule-co2', at: room('living_room', 'co2', 0) });
    sensor('sensor.pv_power', { name: 'Solar power', unit: 'W', icon: 'solar-power', at: (at) => solar(at) });
    sensor('sensor.house_power', { name: 'House power', unit: 'W', icon: 'home-lightning-bolt', at: (at) => load(at) });
    sensor('sensor.grid_power', { name: 'Grid power', unit: 'W', icon: 'transmission-tower', at: (at) => energyDay(at).gridW });
    sensor('sensor.battery_power', { name: 'Battery power', unit: 'W', icon: 'home-battery', at: (at) => energyDay(at).batteryW });
    sensor('sensor.battery_level', { name: 'Battery', unit: '%', icon: 'home-battery', at: (at) => energyDay(at).soc });
    sensor('sensor.home_battery', { name: 'Home battery', unit: '%', icon: 'battery-80', at: (at) => energyDay(at).soc });
    const run = (a, b) => (at) => { const h = hourOf(at); return h >= a && h < b ? Math.round(((h - a) / (b - a)) * 100) : 0; };
    sensor('sensor.washing_machine_progress', { name: 'Washing machine', unit: '%', icon: 'washing-machine',
      at: (at) => run(9, 11.5)(at) || run(16, 18.5)(at) });
    sensor('sensor.dryer_progress', { name: 'Dryer', unit: '%', icon: 'tumble-dryer', at: run(11.5, 13) });
    sensor('sensor.dishwasher_remaining', { name: 'Dishwasher', unit: 'min', icon: 'dishwasher',
      at: (at) => { const h = hourOf(at); return h >= 19.5 && h < 21.5 ? Math.round((21.5 - h) * 60) : 0; } });
    sensor('sensor.car_battery', { name: 'Car battery', unit: '%', icon: 'car-electric', at: () => 76 });
    sensor('sensor.garden_soil_moisture', { name: 'Soil moisture', unit: '%', icon: 'sprout',
      at: (at) => Math.round((winter ? 58 : 34) + 12 * noise('soil', at.getTime(), 2.5 * DAY)) });
    sensor('sensor.waste_collection_residual', { name: 'Residual waste', icon: 'trash-can', text: true, value: () => 'In 3 days' });
    sensor('sensor.waste_collection_recycling', { name: 'Recycling', icon: 'recycle', text: true, value: () => 'Tomorrow' });
    sensor('sensor.waste_collection_paper', { name: 'Paper', icon: 'newspaper-variant-outline', text: true, value: () => 'Today' });
    // The Energy dashboard's sources (energy meters, kWh since the day began).
    for (const source of ENERGY) {
      sensor(source.id, { name: source.name, unit: 'kWh', icon: source.icon,
        at: (at) => round(energyDay(at).hours[source.key].reduce((a, b) => a + b, 0), 2) });
    }

    add('binary_sensor.front_door', { name: 'Front door', device_class: 'door', ...binaryNow('binary_sensor.front_door') });
    add('binary_sensor.hall_motion', { name: 'Hall motion', device_class: 'motion', ...binaryNow('binary_sensor.hall_motion') });

    light('light.living_room', 'Living room', dark && !night(d), 65, 2700);
    light('light.ceiling', 'Ceiling', ev, 70, 2700);
    light('light.couch', 'Couch', ev, 35, 2400);
    light('light.floor_lamp', 'Floor lamp', ev, 45, 2500);
    light('light.led_strip', 'LED strip', ev, 60, 2700, [262, 72]);
    light('light.hallway', 'Hallway', mo, 50, 3000);
    light('light.kitchen', 'Kitchen', mo || (ev && hourOf(d) < 21), 90, 3500);
    light('light.dining', 'Dining', ev && hourOf(d) > 17.5 && hourOf(d) < 21, 60, 2700);
    light('light.bedroom', 'Bedroom', false, 40, 2400);
    light('light.kids_room', 'Kids room', ev && hourOf(d) < 20.5, 40, 2700, [330, 55]);
    light('light.bathroom', 'Bathroom', mo, 80, 4000);
    light('light.terrace', 'Terrace', false, 70, 2700);
    light('light.porch', 'Porch', ev, 50, 2700);
    light('light.garden_path', 'Garden path', ev, 60, 2700);
    light('light.desk', 'Desk lamp', false, 80, 4000);
    light('light.desk_half', 'Desk', false, 80, 4000);
    add('switch.coffee_machine', { name: 'Coffee machine', icon: 'coffee-maker', on: mo });
    add('switch.fountain', { name: 'Fountain', icon: 'fountain', on: !winter && !night(d) });
    add('switch.tv', { name: 'TV', icon: 'television', on: ev && hourOf(d) > 19.5 });

    const blinds = dark ? 0 : 100;
    add('cover.living_room_blinds', { name: 'Living room blinds', device_class: 'shutter', position: dark ? 15 : 100 });
    add('cover.bedroom_blinds', { name: 'Bedroom curtains', device_class: 'curtain', position: blinds });
    add('cover.office_blinds', { name: 'Office blinds', device_class: 'blind', position: blinds });
    add('cover.kids_room_blinds', { name: 'Kids room shade', device_class: 'shade', position: blinds });
    add('cover.garage_door', { name: 'Garage door', device_class: 'garage', position: 0 });

    // The thermostats show their room of the simulation (temperature, heating).
    for (const [slug, name] of [['living_room', 'Living room'], ['bedroom', 'Bedroom'], ['office', 'Office'], ['kids_room', 'Kids room']]) {
      add('climate.' + slug, { name, room: slug, mode: winter ? 'heat' : 'off' });
    }

    add('weather.home', { name: 'Home' });
    add('camera.garden', { name: 'Garden', value: 'idle' });
    add('camera.front_door', { name: 'Front door', value: 'idle' });
    add('media_player.living_room', { name: 'Living room speaker', playing: ev || hourOf(d) > 10, track: 0, position: 42,
      since: Date.now(), volume: 0.32, muted: false, shuffle: false, repeat: 'off', source: 'Music' });
    add('lock.front_door', { name: 'Front door', state: 'locked' });
    add('lock.back_door', { name: 'Back door', state: 'locked' });
    add('alarm_control_panel.home', { name: 'Alarm system', state: night(d) ? 'armed_night' : 'disarmed' });
    add('alarm_control_panel.garage', { name: 'Garage alarm', state: 'armed_away' });
    add('fan.bedroom', { name: 'Ceiling fan', on: !winter && ev, percentage: 33 });
    add('number.hot_water_temperature', { name: 'Hot water', icon: 'water-boiler', value: 48, min: 30, max: 60, step: 1, unit: '°C' });
    add('select.robot_vacuum_mode', { name: 'Vacuum mode', icon: 'robot-vacuum', value: 'Balanced', options: ['Quiet', 'Balanced', 'Turbo', 'Max'] });
    add('time.wake_up', { name: 'Wake-up', icon: 'alarm', value: '06:30:00' });
    for (const [id, name, icon] of [['scene.movie_night', 'Movie night', 'movie-open'], ['scene.dinner', 'Dinner', 'silverware-fork-knife'],
      ['scene.relax', 'Relax', 'sofa'], ['scene.good_night', 'Good night', 'weather-night'], ['scene.away', 'Away', 'home-export-outline'],
      ['scene.morning', 'Morning', 'weather-sunset-up']]) add(id, { name, icon });
  }

  // ---- Icons as Home Assistant reports them ----

  const ICONS = {
    'light.living_room': 'mdi:ceiling-light', 'light.ceiling': 'mdi:ceiling-light', 'light.couch': 'mdi:floor-lamp',
    'light.floor_lamp': 'mdi:floor-lamp', 'light.led_strip': 'mdi:led-strip-variant', 'light.hallway': 'mdi:wall-sconce-round',
    'light.kitchen': 'mdi:ceiling-light', 'light.dining': 'mdi:ceiling-light-multiple', 'light.bedroom': 'mdi:lamp',
    'light.kids_room': 'mdi:lightbulb', 'light.bathroom': 'mdi:lightbulb', 'light.terrace': 'mdi:outdoor-lamp',
    'camera.garden': 'mdi:cctv', 'camera.front_door': 'mdi:doorbell-video', 'light.porch': 'mdi:coach-lamp', 'light.garden_path': 'mdi:outdoor-lamp', 'light.desk': 'mdi:desk-lamp',
    'light.desk_half': 'mdi:desk-lamp', 'fan.bedroom': 'mdi:ceiling-fan',
  };
  const DOMAIN_ICONS = { light: 'mdi:lightbulb', switch: 'mdi:toggle-switch-variant', climate: 'mdi:thermostat',
    media_player: 'mdi:speaker', lock: 'mdi:lock', alarm_control_panel: 'mdi:shield-home', fan: 'mdi:fan' };
  const COVER_ICONS = { shutter: 'mdi:window-shutter', curtain: 'mdi:curtains', blind: 'mdi:blinds-horizontal',
    shade: 'mdi:roller-shade', garage: 'mdi:garage' };
  const BINARY_ICONS = { door: 'mdi:door-closed', motion: 'mdi:motion-sensor' };
  function iconOf(e) {
    if (e.icon) return e.icon.includes(':') ? e.icon : 'mdi:' + e.icon;
    return ICONS[e.id] || (e.domain === 'cover' && COVER_ICONS[e.device_class]) ||
      (e.domain === 'binary_sensor' && BINARY_ICONS[e.device_class]) || DOMAIN_ICONS[e.domain] || '';
  }

  // ---- Payloads in the Bridge's formats ----

  const objectId = (id) => id.slice(id.indexOf('.') + 1);
  const topicFor = (id, leaf = 'state') => `${PREFIX}/${id.split('.')[0]}/${objectId(id)}/${leaf}`;
  const PLAYLIST = [
    { title: 'Clair de Lune', artist: 'Claude Debussy', album: 'Suite bergamasque', duration: 312 },
    { title: 'Gymnopédie No. 1', artist: 'Erik Satie', album: 'Gymnopédies', duration: 205 },
    { title: 'Nocturne Op. 9 No. 2', artist: 'Frédéric Chopin', album: 'Nocturnes', duration: 271 },
    { title: 'Arabesque No. 1', artist: 'Claude Debussy', album: 'Deux arabesques', duration: 258 },
  ];
  // Home Assistant's media player features: pause, seek, volume, mute,
  // previous, next, on, off, play media, source, stop, play, shuffle, sound
  // mode, browse, repeat, grouping.
  const MEDIA_FEATURES = 1 | 2 | 4 | 8 | 16 | 32 | 128 | 256 | 512 | 2048 | 4096 | 16384 | 32768 | 65536 | 131072 | 262144 | 524288;
  const mediaState = (e) => (e.off ? 'off' : e.stopped ? 'idle' : e.playing ? 'playing' : 'paused');

  function lightPayload(e) {
    const p = { state: e.on ? 'on' : 'off', supported_color_modes: e.modes, min_color_temp_kelvin: 2000, max_color_temp_kelvin: 6500 };
    if (!e.on) return p;
    p.brightness_pct = e.brightness;
    if (e.hs) {
      p.color_mode = 'hs';
      p.hs_color = e.hs;
      p.rgb_color = hsRgb(e.hs);
    } else {
      p.color_mode = 'color_temp';
      p.color_temp_kelvin = e.kelvin;
      p.rgb_color = kelvinRgb(e.kelvin);
      p.hs_color = rgbHs(p.rgb_color);
    }
    p.color = '#' + p.rgb_color.map((v) => v.toString(16).padStart(2, '0').toUpperCase()).join('');
    return p;
  }
  function coverPayload(e) {
    const state = e.moving ? (e.target > e.position ? 'opening' : 'closing') : e.position > 0 ? 'open' : 'closed';
    return { state, available: true, current_position: Math.round(e.position), current_tilt_position: null,
      supported_features: 15, device_class: e.device_class, assumed_state: false };
  }
  function climatePayload(e) {
    const now = new Date();
    const current = round(roomAt(e.room, 'temp', now), 1), heating = roomAt(e.room, 'heat', now) >= 0.5;
    const action = e.mode === 'off' ? 'off' : heating ? 'heating' : 'idle';
    return { state: e.mode, available: true, hvac_action: action,
      hvac_modes: ['off', 'heat', 'auto'], current_temperature: current, temperature: targetOf(e.room, now),
      min_temp: 7, max_temp: 30, target_temp_step: 0.5, preset_mode: e.preset || 'comfort', preset_modes: ['none', 'eco', 'comfort', 'away'],
      supported_features: 1 | 16 | 128 | 256, temperature_unit: '°C' };
  }
  function mediaPosition(e) {
    const track = PLAYLIST[e.track];
    let pos = e.position + (e.playing ? (Date.now() - e.since) / 1000 : 0);
    while (pos >= track.duration) {
      pos -= track.duration;
      e.track = (e.track + 1) % PLAYLIST.length;
      e.position = 0;
      e.since = Date.now() - pos * 1000;
      return mediaPosition(e);
    }
    return Math.floor(pos);
  }
  const songKey = (index) => demoPictures.keyOf('cover ' + PLAYLIST[index].title);
  function mediaPayload(e) {
    const position = mediaPosition(e);
    const track = PLAYLIST[e.track];
    // Home Assistant's address of the artwork comes along; a panel on the
    // link shows the Bridge's picture with the key (pictures.js) instead.
    const key = songKey(e.track);
    if (e.off) {
      // No artwork: an empty key clears the cover (docs-dev/images.md).
      return { state: 'off', image_key: '', entity_picture: null, volume_level: e.volume, is_volume_muted: e.muted,
        supported_features: MEDIA_FEATURES,
        source_list: ['Music', 'Radio', 'TV', 'Bluetooth'], sound_mode_list: ['Stereo', 'Movie', 'Music', 'Night'] };
    }
    return { state: mediaState(e), image_key: key,
      entity_picture: `/api/media_player_proxy/${e.id}?cache=${key}`, media_title: track.title, media_artist: track.artist,
      media_album_name: track.album, app_name: 'Music', media_duration: track.duration, media_position: position,
      volume_level: e.volume, is_volume_muted: e.muted, supported_features: MEDIA_FEATURES, shuffle: e.shuffle,
      repeat: e.repeat, source: e.source, source_list: ['Music', 'Radio', 'TV', 'Bluetooth'],
      sound_mode: 'Stereo', sound_mode_list: ['Stereo', 'Movie', 'Music', 'Night'],
      group_candidates: [{ entity_id: 'media_player.kitchen', name: 'Kitchen', state: 'idle' },
        { entity_id: 'media_player.bathroom', name: 'Bathroom', state: 'off' }] };
  }
  function weatherPayload(now) {
    const pad = (n) => String(n).padStart(2, '0');
    const iso = (d) => `${d.getFullYear()}-${pad(d.getMonth() + 1)}-${pad(d.getDate())}`;
    const today = new Date(now);
    today.setHours(0, 0, 0, 0);
    const forecast = [], sunList = [], hourly = [];
    for (let i = 0; i < 7; i++) {
      const day = new Date(today.getTime() + i * DAY + 12 * 3600000);
      const t = dayTemps(day), c = condition(day);
      const wet = ['rainy', 'snowy', 'lightning-rainy'].includes(c);
      forecast.push({ datetime: `${iso(day)}T00:00:00`, date_local: iso(day), condition: c, temperature: t.high, templow: t.low,
        precipitation: wet ? round(1 + 6 * seed('rain ' + iso(day)), 1) : 0, precipitation_probability: wet ? 70 : c === 'cloudy' ? 20 : 5 });
      const s = sun(day);
      sunList.push({ d: iso(day), r: Math.round(s.rise * 60), s: Math.round(s.set * 60) });
    }
    const hour = new Date(now);
    hour.setMinutes(0, 0, 0);
    for (let i = 0; i < 168 && hour.getTime() + i * 3600000 < today.getTime() + 7 * DAY; i++) {
      const h = new Date(hour.getTime() + i * 3600000);
      const c = condition(h), s = sun(h), x = hourOf(h);
      const nightHour = x < s.rise || x > s.set;
      const wet = ['rainy', 'snowy', 'lightning-rainy'].includes(c) && (i * 7) % 5 < 2;
      hourly.push({ d: iso(h), h: h.getHours(), t: outdoor(h), c: nightHour && !wet ? 'clear-night' : c, p: wet ? 0.6 : 0, pp: wet ? 70 : 10 });
    }
    return { state: condition(now), name: 'Home', temperature: outdoor(now), humidity: WINTER(now) ? 86 : 61, pressure: 1016,
      wind_speed: Math.round(9 + 6 * seed('wind ' + dateKey(now))), units: { temperature: '°C', precipitation: 'mm' },
      forecast, forecast_hourly: hourly, sun: sunList };
  }
  function editablePayload(e) {
    const base = { version: 1, available: true, writable: true, session: 'd3m0' + '0'.repeat(28), revision: '0000000000000001',
      last_changed: Math.floor(Date.now() / 1000) - 3600 };
    if (e.domain === 'number') return { ...base, kind: 'number', state: String(e.value), min: e.min, max: e.max, step: e.step, mode: 'slider', unit: e.unit };
    if (e.domain === 'select') return { ...base, kind: 'select', state: e.value, options: e.options, options_complete: true };
    return { ...base, kind: 'time', state: e.value };
  }

  // Publishes an entity's state on every topic the Bridge uses for it.
  // The lights the cameras see.
  const CAMERA_LIGHTS = ['light.porch', 'light.garden_path'];
  // What the cameras see at time d: the daylight (0 night .. 1 day), the
  // evening glow, the weather and the lights.
  function sceneAt(d) {
    const { rise, set } = sun(d), h = hourOf(d);
    const day = clamp((h - rise + 0.5) / 1.2, 0, 1) * clamp((set + 0.5 - h) / 1.2, 0, 1);
    const dusk = clamp(1 - Math.min(Math.abs(h - set), Math.abs(h - rise)) / 1.2, 0, 1);
    const on = (id) => !!(entities.get(id) && entities.get(id).on);
    const wind = entities.get('sensor.wind_speed');
    return { day, dusk, condition: condition(d), winter: WINTER(d), frost: outdoor(d) < 1 && h < 11,
      wind: wind ? Number(wind.value()) : 10, porch: on('light.porch'), pathLight: on('light.garden_path') };
  }
  function publishEntity(e) {
    const bridge = demoBridge;
    switch (e.domain) {
      case 'sensor': {
        const v = e.value();
        bridge.publish(topicFor(e.id), String(v));
        break;
      }
      case 'binary_sensor':
        bridge.publish(topicFor(e.id), JSON.stringify({ state: e.on ? 'on' : 'off', available: true, device_class: e.device_class,
          last_changed: Math.floor(e.changed / 1000), icon: iconOf(e) }));
        break;
      case 'light':
        bridge.publish(topicFor(e.id), JSON.stringify(lightPayload(e)));
        if (CAMERA_LIGHTS.includes(e.id) && e.seen !== e.on) {
          if (e.seen !== undefined) demoPictures.cameraChanged();
          e.seen = e.on;
        }
        break;
      case 'switch':
        bridge.publish(topicFor(e.id), e.on ? 'on' : 'off');
        break;
      case 'cover':
        bridge.publish(topicFor(e.id), JSON.stringify(coverPayload(e)));
        break;
      case 'climate':
        bridge.publish(topicFor(e.id), JSON.stringify(climatePayload(e)));
        break;
      case 'camera':
        bridge.publish(topicFor(e.id), e.value);
        break;
      case 'media_player': {
        const p = mediaPayload(e);
        if (e.coverTrack !== e.track) {
          e.coverTrack = e.track;
          demoPictures.songChanged(e.id);
        }
        bridge.publish(topicFor(e.id, 'state_fast'), JSON.stringify(p));
        bridge.publish(topicFor(e.id), JSON.stringify(p));
        break;
      }
      case 'weather':
        bridge.publish(topicFor(e.id), condition(new Date()));
        bridge.publish(topicFor(e.id, 'weather'), JSON.stringify(weatherPayload(new Date())));
        break;
      case 'lock':
        bridge.publish(topicFor(e.id), e.state);
        bridge.publish(topicFor(e.id, 'detail'), JSON.stringify({ state: e.state, supported_features: 1, code_format: null,
          lock_code: false, unlock_code: false, unlock_allowed: true }));
        break;
      case 'alarm_control_panel':
        bridge.publish(topicFor(e.id), e.state);
        bridge.publish(topicFor(e.id, 'detail'), JSON.stringify({ state: e.state, supported_features: 1 | 2 | 4 | 32,
          code_format: null, arm_code: false, disarm_code: false, disarm_allowed: true }));
        break;
      case 'fan': {
        const p = { state: e.on ? 'on' : 'off', supported_features: 1 | 2 | 16 | 32, percentage: e.on ? e.percentage : 0,
          percentage_step: 33.33, preset_mode: null, preset_modes: [], oscillating: false, direction: 'forward' };
        bridge.publish(topicFor(e.id), JSON.stringify({ state: p.state, available: true, supported: true }));
        bridge.publish(topicFor(e.id, 'detail'), JSON.stringify(p));
        break;
      }
      case 'number': case 'select': case 'time':
        bridge.publish(topicFor(e.id), String(e.value));
        bridge.publish(topicFor(e.id, 'control'), JSON.stringify(editablePayload(e)));
        break;
    }
  }

  // tab5_lvgl/config/{id}/bridge/apply: lists and names, like
  // async_publish_config_to_device.
  function configPayload() {
    const of = (domain) => [...entities.values()].filter((e) => e.domain === domain);
    const ids = (domain) => of(domain).map((e) => e.id);
    const meta = (domain) => of(domain).map((e) => ({ entity_id: e.id, name: e.name, state: stateText(e), icon: iconOf(e) }));
    const sensors = of('sensor');
    return {
      device_id: link.deviceId,
      base_topic: link.base,
      ha_prefix: PREFIX,
      sensors: sensors.map((e) => e.id),
      configured_sensors: sensors.map((e) => e.id),
      sensor_meta: sensors.map((e) => ({ entity_id: e.id, unit: e.unit || '', name: e.name, value: String(e.value()),
        icon: iconOf(e), state_kind: e.text ? 'text' : 'number' })),
      binary_sensors: ids('binary_sensor'),
      binary_sensor_meta: of('binary_sensor').map((e) => ({ entity_id: e.id, name: e.name, state: e.on ? 'on' : 'off',
        available: true, device_class: e.device_class, last_changed: Math.floor(e.changed / 1000), icon: iconOf(e) })),
      weathers: ids('weather'),
      weather_meta: meta('weather'),
      lights: ids('light'),
      light_meta: meta('light'),
      switches: [...ids('switch')],
      switch_meta: meta('switch'),
      media_players: ids('media_player'),
      media_player_meta: meta('media_player'),
      climates: ids('climate'),
      climate_meta: meta('climate'),
      numbers: ids('number'),
      selects: ids('select'),
      datetimes: ids('time'),
      covers: ids('cover'),
      cover_meta: meta('cover'),
      editable_meta: [...meta('number'), ...meta('select'), ...meta('time')],
      cameras: ids('camera'),
      camera_meta: meta('camera'),
      images: [],
      image_meta: [],
      locks: ids('lock'),
      lock_meta: meta('lock'),
      alarm_panels: ids('alarm_control_panel'),
      alarm_panel_meta: meta('alarm_control_panel'),
      fans: ids('fan'),
      fan_meta: meta('fan'),
      vacuums: [],
      vacuum_meta: [],
      calendars: [],
      calendar_meta: [],
      scene_meta: of('scene').map((e) => ({ entity_id: e.id, name: e.name, icon: iconOf(e) })),
      scene_map: Object.fromEntries(of('scene').map((e) => [e.name.toLowerCase(), e.id])),
      energy: energyMeta(),
      entity_search: 9,
      tile_video: 1,
      push: 1,
    };
  }
  function stateText(e) {
    switch (e.domain) {
      case 'light': case 'switch': case 'fan': return e.on ? 'on' : 'off';
      case 'cover': return e.position > 0 ? 'open' : 'closed';
      case 'climate': return e.mode;
      case 'media_player': return mediaState(e);
      case 'lock': case 'alarm_control_panel': return e.state;
      case 'weather': return condition(new Date());
      default: return e.value !== undefined && typeof e.value !== 'function' ? String(e.value) : '';
    }
  }

  // ---- History and Energy (numeric_history.py, the energy request) ----

  const pad2 = (n) => String(n).padStart(2, '0');
  function isoLocal(d) {
    const offset = -d.getTimezoneOffset();
    return `${d.getFullYear()}-${pad2(d.getMonth() + 1)}-${pad2(d.getDate())}T${pad2(d.getHours())}:${pad2(d.getMinutes())}:00` +
      `${offset >= 0 ? '+' : '-'}${pad2(Math.floor(Math.abs(offset) / 60))}:${pad2(Math.abs(offset) % 60)}`;
  }
  function energyMeta() {
    const entries = ENERGY.map((s) => ({ id: s.id, category: s.category, sign: s.sign, name: s.name, unit: 'kWh' }));
    for (const [category, name] of Object.entries(TOTALS)) {
      if (ENERGY.filter((s) => s.category === category).length >= 2) {
        entries.push({ id: category + '_total', category, sign: 1, name, unit: 'kWh', is_total: true });
      }
    }
    entries.push({ id: 'consumption_total', category: 'consumption', sign: 1, name: 'Total consumption', unit: 'kWh', is_total: true });
    entries.push({ id: 'consumption_untracked', category: 'consumption', sign: 1, name: 'Untracked consumption', unit: 'kWh', is_total: true });
    return entries;
  }
  // kWh of one day per source (past days whole, today until now).
  function daySums(day, now) {
    const end = new Date(day);
    end.setHours(23, 59, 59, 0);
    const hours = houseDay(end < now ? end : now).hours;
    return Object.fromEntries(KEYS.map((k) => [k, hours[k].reduce((a, b) => a + b, 0)]));
  }
  function energyResponse(request) {
    const now = new Date();
    const period = ['day', 'week', 'month', 'year'].includes(request.period) ? request.period : 'day';
    const today = new Date(now);
    today.setHours(0, 0, 0, 0);
    let start = new Date(today), statPeriod = 'day', buckets = [];
    if (period === 'day') {
      statPeriod = 'hour';
      const hours = houseDay(now).hours;
      buckets = Array.from({ length: now.getHours() + 1 }, (_, h) => Object.fromEntries(KEYS.map((k) => [k, hours[k][h]])));
    } else if (period === 'week' || period === 'month') {
      if (period === 'week') {
        const first = Number.isInteger(request.week_start) ? request.week_start : 1;
        start.setDate(start.getDate() - ((start.getDay() - first + 7) % 7));
      } else {
        start.setDate(1);
      }
      for (const d = new Date(start); d <= today; d.setDate(d.getDate() + 1)) buckets.push(daySums(new Date(d), now));
    } else {
      statPeriod = 'month';
      start = new Date(now.getFullYear(), 0, 1);
      for (let m = 0; m <= now.getMonth(); m++) {
        const sum = Object.fromEntries(KEYS.map((k) => [k, 0]));
        for (const d = new Date(now.getFullYear(), m, 1); d.getMonth() === m && d <= today; d.setDate(d.getDate() + 1)) {
          const s = daySums(new Date(d), now);
          for (const k of KEYS) sum[k] += s[k];
        }
        buckets.push(sum);
      }
    }
    const r3 = (v) => Math.round(v * 1000) / 1000;
    const entries = ENERGY.map((s) => {
      const values = buckets.map((b) => r3(b[s.key]));
      return { id: s.id, category: s.category, sign: s.sign, values, total: r3(s.sign * values.reduce((a, b) => a + b, 0)),
        name: s.name, unit: 'kWh' };
    });
    const sumOf = (members) => buckets.map((_, i) => r3(members.reduce((a, m) => a + m.sign * m.values[i], 0)));
    for (const [category, name] of Object.entries(TOTALS)) {
      const members = entries.filter((e) => e.category === category);
      if (members.length < 2) continue;
      entries.push({ id: category + '_total', category, sign: 1, name, unit: 'kWh', values: sumOf(members),
        total: r3(members.reduce((a, m) => a + m.total, 0)), is_total: true });
    }
    const electric = entries.filter((e) => ELECTRIC.includes(e.category) && !e.is_total);
    const consumption = sumOf(electric);
    const consumptionTotal = r3(electric.reduce((a, m) => a + m.total, 0));
    entries.push({ id: 'consumption_total', category: 'consumption', sign: 1, name: 'Total consumption', unit: 'kWh',
      values: consumption, total: consumptionTotal, is_total: true });
    const devices = entries.filter((e) => e.category === 'device' && !e.is_total);
    entries.push({ id: 'consumption_untracked', category: 'consumption', sign: 1, name: 'Untracked consumption', unit: 'kWh',
      values: consumption.map((v, i) => r3(v - devices.reduce((a, m) => a + m.values[i], 0))),
      total: r3(consumptionTotal - devices.reduce((a, m) => a + m.total, 0)), is_total: true });
    return { period, stat_period: statPeriod, start: isoLocal(start), entries };
  }
  // A numeric graph: `points` buckets of `period_minutes` up to now, each the
  // value in its middle, the newest the current value.
  function historyResponse(request) {
    const e = entities.get(String(request.entity_id || ''));
    const points = clamp(Math.round(Number(request.points) || 0), 1, 2000);
    const period = clamp(Math.round(Number(request.period_minutes) || 5), 1, 1440) * 60000;
    const values = new Array(points).fill(null);
    const now = Date.now();
    if (e && e.at) {
      for (let i = 0; i < points; i++) {
        const middle = now - (points - i - 0.5) * period;
        values[i] = round(Number(e.at(new Date(middle))), 3);
      }
      values[points - 1] = round(Number(e.at(new Date(now))), 3);
    }
    const response = { entity_id: request.entity_id, hours: Number(request.hours) || 24,
      period_minutes: Number(request.period_minutes) || 5, stat: request.stat || 'mean', values };
    if (e) {
      if (e.unit) response.unit = e.unit;
      response.name = e.name;
      response.current = String(e.value ? e.value() : '');
    }
    return response;
  }

  // ---- Commands of the panel ----

  const later = (ms, f) => setTimeout(() => { try { f(); } catch (error) { console.error('[DemoHouse] ' + error.stack); } }, ms);
  const parse = (text) => { try { return JSON.parse(text); } catch { return null; } };
  const target = (json) => entities.get(String(json && (json.entity_id || json.entity) || '').trim());
  function command(json) {
    return String(json.state ?? json.command ?? json.action ?? json.service ?? '').toLowerCase().replace(/-/g, '_');
  }

  function onLight(json) {
    const e = target(json);
    if (!e || (e.domain !== 'light' && e.domain !== 'switch')) return false;
    const c = command(json);
    if (c === 'toggle') e.on = !e.on;
    else if (c === 'off' || c === 'turn_off') e.on = false;
    else e.on = true;
    if (e.domain === 'light') {
      if (json.brightness_pct != null) e.brightness = clamp(Math.round(Number(json.brightness_pct)), 1, 100);
      else if (json.brightness != null) e.brightness = clamp(Math.round(Number(json.brightness) / 2.55), 1, 100);
      const kelvin = json.color_temp_kelvin ?? json.kelvin;
      if (kelvin) { e.kelvin = clamp(Math.round(Number(kelvin)), 2000, 6500); e.hs = null; }
      if (Array.isArray(json.hs_color)) { e.hs = [Number(json.hs_color[0]), Number(json.hs_color[1])]; e.modes = ['color_temp', 'hs']; }
      const rgb = Array.isArray(json.rgb_color) ? json.rgb_color
        : typeof json.color === 'string' && /^#?[0-9a-f]{6}$/i.test(json.color)
          ? ((n) => [(n >> 16) & 255, (n >> 8) & 255, n & 255])(parseInt(json.color.replace('#', ''), 16)) : null;
      if (rgb) { e.hs = rgbHs(rgb.map(Number)); e.modes = ['color_temp', 'hs']; }
    }
    later(140, () => publishEntity(e));
    return true;
  }

  function moveCover(e) {
    if (e.timer) clearInterval(e.timer);
    e.moving = true;
    publishEntity(e);
    e.timer = setInterval(() => {
      const step = e.target > e.position ? 5 : -5;
      e.position = Math.abs(e.target - e.position) <= 5 ? e.target : e.position + step;
      if (e.position === e.target) { e.moving = false; clearInterval(e.timer); e.timer = null; }
      publishEntity(e);
    }, 400);
  }
  function onCover(json) {
    const e = target(json);
    if (!e || e.domain !== 'cover') return false;
    const c = command(json);
    if (json.position != null && !/stop/.test(c)) e.target = clamp(Math.round(Number(json.position)), 0, 100);
    else if (/open/.test(c)) e.target = 100;
    else if (/close/.test(c)) e.target = 0;
    else if (/stop/.test(c)) { if (e.timer) clearInterval(e.timer); e.timer = null; e.moving = false; later(100, () => publishEntity(e)); return true; }
    else if (c === 'toggle') e.target = e.position > 0 ? 0 : 100;
    else return false;
    later(150, () => moveCover(e));
    return true;
  }

  // The room follows a new target or mode from now on (the simulation).
  function onClimate(json) {
    const e = target(json);
    if (!e || e.domain !== 'climate') return false;
    const before = e.mode;
    if (json.hvac_mode) e.mode = String(json.hvac_mode) === 'off' ? 'off' : 'heat';
    const c = command(json);
    if (c === 'turn_off' || c === 'off') e.mode = 'off';
    if (c === 'turn_on' || c === 'on') e.mode = 'heat';
    if (json.preset_mode) e.preset = String(json.preset_mode);
    if (json.temperature != null) {
      e.target = clamp(round(Number(json.temperature) * 2, 0) / 2, 7, 30);
      if (e.mode !== 'off') setTarget(e.room, e.target);
    }
    if (e.mode === 'off' && before !== 'off') setTarget(e.room, 7);
    if (e.mode !== 'off' && before === 'off') setTarget(e.room, e.target || ROOMS[e.room].day);
    later(200, () => publishEntity(e));
    return true;
  }

  function onMedia(json) {
    const e = target(json) || entities.get('media_player.living_room');
    if (!e) return false;
    const position = mediaPosition(e);
    e.position = position;
    e.since = Date.now();
    const c = String(json.command ?? json.action ?? json.service ?? '').toLowerCase();
    const value = json.value ?? json.volume_level ?? json.volume ?? json.position ?? json.source;
    const wasOff = e.off;
    if (c !== 'turn_off') e.off = false;
    if (c === 'turn_on') e.stopped = wasOff ? true : e.stopped;
    else if (c === 'turn_off') { e.off = true; e.playing = false; e.stopped = false; }
    else if (/play_pause|playpause/.test(c)) { e.playing = !e.playing; e.stopped = false; }
    else if (/^(media_)?play$/.test(c)) { e.playing = true; e.stopped = false; }
    else if (/stop/.test(c)) { e.playing = false; e.stopped = true; e.position = 0; }
    else if (/pause/.test(c)) e.playing = false;
    else if (/next/.test(c)) { e.track = (e.track + 1) % PLAYLIST.length; e.position = 0; }
    else if (/prev/.test(c)) { e.track = (e.track + PLAYLIST.length - 1) % PLAYLIST.length; e.position = 0; }
    else if (/volume|vol/.test(c) && value != null) e.volume = clamp(Number(value) > 1 ? Number(value) / 100 : Number(value), 0, 1);
    else if (/mute/.test(c)) e.muted = value == null ? !e.muted : value === true || value === 1 || value === '1' || value === 'true';
    else if (/seek/.test(c) && value != null) e.position = clamp(Number(value), 0, PLAYLIST[e.track].duration - 1);
    else if (/shuffle/.test(c)) e.shuffle = typeof json.shuffle === 'boolean' ? json.shuffle : !e.shuffle;
    else if (/repeat/.test(c)) e.repeat = ['off', 'all', 'one'].includes(json.repeat) ? json.repeat : e.repeat === 'off' ? 'all' : 'off';
    else if (/source/.test(c) && value) e.source = String(value);
    else return false;
    later(150, () => publishEntity(e));
    return true;
  }

  function onValue(json) {
    const e = target(json);
    if (!e || !['number', 'select', 'time'].includes(e.domain)) return false;
    const value = json.value ?? json.state ?? json.option;
    if (value == null) return false;
    if (e.domain === 'number') e.value = clamp(Number(value), e.min, e.max);
    else if (e.domain === 'select' && e.options.includes(String(value))) e.value = String(value);
    else if (e.domain === 'time') e.value = String(value).length === 5 ? value + ':00' : String(value);
    later(150, () => publishEntity(e));
    return true;
  }

  function onFan(json) {
    const e = target(json);
    if (!e || e.domain !== 'fan') return false;
    const c = command(json);
    if (c === 'toggle') e.on = !e.on;
    else if (c === 'turn_off') e.on = false;
    else if (c === 'turn_on') e.on = true;
    if (json.percentage != null) { e.percentage = clamp(Number(json.percentage), 0, 100); e.on = e.percentage > 0; }
    later(150, () => publishEntity(e));
    return true;
  }

  // Lock and Alarm: the result on {base}/stat/lock|alarm, then the moving state.
  function onSecured(leaf, json) {
    const e = target(json);
    const answer = (status) => demoBridge.publish(`${link.base}/stat/${leaf}`, JSON.stringify({ entity_id: json.entity_id, id: json.id, status }), false);
    if (!e) { answer('unavailable'); return true; }
    const action = String(json.action || '');
    if (leaf === 'lock') {
      const next = { lock: 'locked', unlock: 'unlocked', open: 'open' }[action];
      if (!next) { answer('invalid'); return true; }
      answer('ok');
      e.state = action === 'lock' ? 'locking' : action === 'open' ? 'opening' : 'unlocking';
      publishEntity(e);
      later(1600, () => { e.state = next === 'open' ? 'unlocked' : next; publishEntity(e); });
    } else {
      const next = { arm_home: 'armed_home', arm_away: 'armed_away', arm_night: 'armed_night', arm_vacation: 'armed_vacation', disarm: 'disarmed' }[action];
      if (!next) { answer('invalid'); return true; }
      answer('ok');
      e.state = action === 'disarm' ? 'disarming' : 'arming';
      publishEntity(e);
      later(action === 'disarm' ? 900 : 3000, () => { e.state = next; publishEntity(e); });
    }
    return true;
  }

  // Scenes change several entities at once.
  const SCENES = {
    'scene.movie_night': { 'light.ceiling': false, 'light.couch': [20, 2200], 'light.led_strip': [35, null, [262, 80]], 'light.living_room': false,
      'cover.living_room_blinds': 0, 'switch.tv': true },
    'scene.dinner': { 'light.dining': [70, 2700], 'light.kitchen': [50, 3000], 'light.ceiling': [40, 2500] },
    'scene.relax': { 'light.couch': [40, 2400], 'light.floor_lamp': [35, 2400], 'light.ceiling': false, 'light.led_strip': [40, null, [30, 65]] },
    'scene.good_night': Object.fromEntries([...['light.living_room', 'light.ceiling', 'light.couch', 'light.floor_lamp', 'light.led_strip',
      'light.kitchen', 'light.dining', 'light.hallway', 'light.kids_room', 'light.bathroom', 'light.porch', 'light.garden_path'].map((id) => [id, false]),
      ['cover.living_room_blinds', 0], ['cover.bedroom_blinds', 0], ['switch.tv', false]]),
    'scene.away': Object.fromEntries([...entities.keys()].filter((id) => id.startsWith('light.')).map((id) => [id, false])),
    'scene.morning': { 'light.kitchen': [100, 4000], 'light.hallway': [60, 3500], 'switch.coffee_machine': true,
      'cover.living_room_blinds': 100, 'cover.bedroom_blinds': 100 },
  };
  function onScene(text) {
    const json = parse(text);
    const key = String(json && typeof json === 'object' ? json.entity_id || json.scene || '' : json ?? text).trim().toLowerCase();
    const id = entities.has(key) ? key : [...entities.values()].find((e) => e.domain === 'scene' && e.name.toLowerCase() === key)?.id;
    const plan = id === 'scene.away'
      ? Object.fromEntries([...entities.keys()].filter((x) => x.startsWith('light.')).map((x) => [x, false]))
      : SCENES[id];
    if (!plan) return false;
    let delay = 120;
    for (const [entity, value] of Object.entries(plan)) {
      const e = entities.get(entity);
      if (!e) continue;
      later(delay, () => {
        if (e.domain === 'cover') { e.target = value; moveCover(e); return; }
        if (value === false || value === true) e.on = value;
        else { e.on = true; e.brightness = value[0]; if (value[1]) { e.kelvin = value[1]; e.hs = null; } if (value[2]) e.hs = value[2]; }
        publishEntity(e);
      });
      delay += 60;
    }
    return true;
  }

  // ---- The Web Admin's entity search (entity_search.py) ----

  const LIST_DOMAINS = {
    sensors: ['sensor'], binary_sensors: ['binary_sensor'], numbers: ['number', 'input_number'],
    selects: ['select', 'input_select'], datetimes: ['time', 'date', 'datetime', 'input_datetime'], weathers: ['weather'],
    switches: ['light', 'switch', 'input_boolean', 'fan'], media: ['media_player'], climates: ['climate'], covers: ['cover'],
    cameras: ['camera'], images: ['image', 'camera'], locks: ['lock'], alarm_panels: ['alarm_control_panel'], fans: ['fan'],
    vacuums: ['vacuum'], calendars: ['calendar'], scenes: ['scene', 'script', 'button'],
  };
  const AREAS = [['living_room', 'Living room'], ['bedroom', 'Bedroom'], ['office', 'Office'], ['kids_room', 'Kids room'],
    ['kitchen', 'Kitchen'], ['dining', 'Kitchen'], ['bathroom', 'Bathroom'], ['hallway', 'Hallway'], ['hall', 'Hallway'],
    ['garden', 'Garden'], ['fountain', 'Garden'], ['terrace', 'Garden'], ['porch', 'Outside'], ['outdoor', 'Outside'],
    ['garage', 'Garage'], ['car', 'Garage'], ['front_door', 'Hallway'], ['back_door', 'Garage'], ['couch', 'Living room'],
    ['ceiling', 'Living room'], ['floor_lamp', 'Living room'], ['led_strip', 'Living room'], ['tv', 'Living room'],
    ['coffee', 'Kitchen'], ['dishwasher', 'Kitchen'], ['washing', 'Utility room'], ['dryer', 'Utility room'],
    ['hot_water', 'Utility room'], ['vacuum', 'Utility room'], ['desk', 'Office']];
  const areaOf = (id) => (AREAS.find(([key]) => id.includes(key)) || [null, ''])[1];
  function search(body) {
    const request = parse(body) || {};
    const domains = LIST_DOMAINS[request.list] || [];
    const words = String(request.q || '').toLowerCase().split(/\s+/).filter(Boolean);
    const offset = Math.max(0, Number(request.o) || 0);
    const found = [...entities.values()]
      .filter((e) => domains.includes(e.domain))
      .map((e) => ({ v: e.id, t: e.name, i: e.icon || '', a: areaOf(e.id), d: '' }))
      .filter((x) => words.every((w) => [x.t, x.v, x.a, x.d].join(' ').toLowerCase().includes(w)))
      .sort((a, b) => a.t.localeCompare(b.t) || a.v.localeCompare(b.v));
    const page = found.slice(offset, offset + 60);
    const more = found.length > offset + 60;
    const parts = [[]];
    let size = 80;
    for (const x of page) {
      const item = Object.fromEntries(Object.entries(x).filter(([, v]) => v));
      const bytes = new TextEncoder().encode(JSON.stringify(item)).length + 1;
      if (parts[parts.length - 1].length && size + bytes > 1900) { parts.push([]); size = 80; }
      parts[parts.length - 1].push(item);
      size += bytes;
    }
    parts.forEach((items, index) => demoBridge.data('entities', JSON.stringify({ id: request.id, p: index, n: parts.length,
      full: true, more, r: items })));
    return true;
  }

  // ---- Timers (voice_timer_contract.h, timer_host.py) ----

  const timers = new Map();  // id -> {id, total, ends, left, active, name, alarm}
  const ulid = () => Array.from(crypto.getRandomValues(new Uint8Array(13)), (b) => '0123456789ABCDEFGHJKMNPQRSTVWXYZ'[b & 31]).join('')
    + Date.now().toString(32).toUpperCase().slice(-13);
  const leftOf = (x) => (x.active ? Math.max(0, Math.ceil((x.ends - Date.now()) / 1000)) : x.left);
  function sendTimers() {
    const list = [...timers.values()].map((x) => ({ id: x.id, total: x.total, left: leftOf(x), active: x.active, ...(x.name ? { name: x.name } : {}) }));
    return demoBridge.data('assist', JSON.stringify({ v: 1, op: 'timers', timers: list }));
  }
  function arm(x) {
    clearTimeout(x.alarm);
    if (!x.active) return;
    x.alarm = setTimeout(() => {
      timers.delete(x.id);
      demoBridge.data('assist', JSON.stringify({ v: 1, op: 'timer_done', id: x.id, total: x.total, ...(x.name ? { name: x.name } : {}) }));
      sendTimers();
    }, Math.max(0, x.ends - Date.now()));
  }
  function onTimer(json) {
    const x = timers.get(String(json.id || ''));
    const seconds = clamp(Math.round(Number(json.seconds) || 0), 1, 86400);
    switch (json.op) {
      case 'start': {
        const timer = { id: ulid(), total: seconds, ends: Date.now() + seconds * 1000, left: seconds, active: true,
          name: typeof json.name === 'string' ? json.name.slice(0, 40) : '' };
        timers.set(timer.id, timer);
        arm(timer);
        break;
      }
      case 'pause': if (x && x.active) { x.left = leftOf(x); x.active = false; clearTimeout(x.alarm); } break;
      case 'resume': if (x && !x.active) { x.ends = Date.now() + x.left * 1000; x.active = true; arm(x); } break;
      case 'cancel': if (x) { clearTimeout(x.alarm); timers.delete(x.id); } break;
      case 'add':
        if (x) { x.total += seconds; if (x.active) { x.ends += seconds * 1000; arm(x); } else x.left += seconds; }
        break;
      case 'files': demoBridge.data('assist', JSON.stringify({ v: 1, op: 'timer_files', files: [] })); return true;
      case 'speak': case 'play_sound': return true;
      default: return false;
    }
    setTimeout(sendTimers, 120);
    return true;
  }

  // ---- Messages on the status card (panel_message_contract.h) ----

  const messages = [];  // newest first: {id, text, at, icon, color, src}
  function sendMessages(fresh) {
    const list = messages.map((m) => ({ id: m.id, text: m.text, age: Math.max(0, Math.round((Date.now() - m.at) / 1000)),
      ...(m.icon ? { icon: m.icon } : {}), ...(m.color ? { color: m.color } : {}), src: m.src || 'ha' }));
    return demoBridge.data('messages', JSON.stringify({ v: 1, op: 'messages', ...(fresh ? { new: fresh } : {}), messages: list }));
  }
  function addMessage(text, icon, color, ageSeconds = 0) {
    const id = 'm' + Date.now().toString(36) + Math.floor(Math.random() * 1e4).toString(36);
    messages.unshift({ id, text, icon, color, at: Date.now() - ageSeconds * 1000, src: 'ha' });
    messages.splice(8);
    return id;
  }
  function onMessages(json) {
    if (json.op === 'dismiss') { const i = messages.findIndex((m) => m.id === json.id); if (i >= 0) messages.splice(i, 1); }
    else if (json.op === 'clear') messages.splice(0);
    else return json.op === 'config' || json.op === 'rule';
    sendMessages();
    return true;
  }
  // The demo sends no messages by itself (they only got in the way); the
  // panel's own rules still make theirs.
  function startMessages() {
    messages.splice(0);
  }

  // The command channel exists a moment after the link: retried until it does.
  function whenChannel(send, tries = 20) {
    if (send() || tries <= 0) return;
    setTimeout(() => whenChannel(send, tries - 1), 500);
  }

  // ---- Live values ----

  let liveTimer = 0;
  function tick() {
    for (const e of entities.values()) {
      if (e.domain === 'binary_sensor') {
        const now = binaryNow(e.id);
        if (now.on !== e.on) { Object.assign(e, now); publishEntity(e); }
        continue;
      }
      if (e.domain === 'media_player') {
        const before = e.track;
        mediaPosition(e);
        if (e.track !== before) publishEntity(e);
        continue;
      }
      if (e.domain === 'climate') {
        const p = JSON.stringify(climatePayload(e));
        if (p !== e.last) { e.last = p; publishEntity(e); }
        continue;
      }
      if (e.domain !== 'sensor') continue;
      const v = String(e.value());
      if (v !== e.last) { e.last = v; publishEntity(e); }
    }
  }

  // The pictures of the Bridge (pictures.js): covers of the songs, cameras.
  demoPictures.attach({
    prefix: PREFIX,
    scene: sceneAt,
    song(id) {
      const e = entities.get(id);
      if (!e || e.domain !== 'media_player') return null;
      mediaPosition(e);
      const track = PLAYLIST[e.track];
      return { index: e.track, key: songKey(e.track), title: track.title, artist: track.artist };
    },
    publish: (topic, bytes) => demoBridge.publish(topic, bytes, true),
    show: (topic, bytes) => demoBridge.publish(topic, bytes, false),
    reply: (json) => demoBridge.data('camera', JSON.stringify(json)),
  });

  return {
    // The panel linked: the configuration, then every entity's state (all
    // retained, so each subscribe gets its value at once).
    linked(session) {
      link = session;
      demoPictures.reset();
      entities.clear();
      populate(new Date());
      SCENES['scene.away'] = Object.fromEntries([...entities.keys()].filter((id) => id.startsWith('light.')).map((id) => [id, false]));
      demoBridge.publish(`tab5_lvgl/config/${link.deviceId}/bridge/apply`, JSON.stringify(configPayload()));
      for (const e of entities.values()) publishEntity(e);
      for (const e of entities.values()) if (e.domain === 'sensor') e.last = String(e.value());
      clearInterval(liveTimer);
      liveTimer = setInterval(tick, 5000);
      startMessages();
      whenChannel(() => sendTimers() && sendMessages() &&
        demoBridge.data('assist', JSON.stringify({ v: 1, op: 'timer_files', files: [] })));
    },
    subscribed(topic) { demoPictures.subscribed(topic); },
    unsubscribed(topic) { demoPictures.unsubscribed(topic); },
    // A message of the panel: commands go to the house, the rest is logged once.
    fromPanel(topic, data, sealed) {
      if (!link) return;
      const text = new TextDecoder().decode(data);
      const config = `tab5_lvgl/config/${link.deviceId}/`;
      if (topic === config + 'history/request' || topic === config + 'energy/request' || topic === config + 'weather/request') {
        const request = parse(text) || {};
        later(60, () => {
          const began = performance.now();
          const answer = (name, what, body) => {
            demoBridge.publish(config + name + '/response', body, false);
            console.log(`[DemoHouse] ${name} ${what}: ${body.length} bytes in ${Math.round(performance.now() - began)} ms`);
          };
          if (topic.endsWith('history/request')) {
            if (request.kind === 'binary') answer('history', request.entity_id, JSON.stringify(binaryHistoryResponse(request)));
            else if (request.kind) console.log('[DemoHouse] Not handled: ' + request.kind + ' history of ' + request.entity_id);
            else answer('history', request.entity_id, JSON.stringify(historyResponse(request)));
          } else if (topic.endsWith('energy/request')) {
            answer('energy', request.period, JSON.stringify(energyResponse(request)));
          } else {
            const w = entities.get('weather.home');
            if (w) publishEntity(w);
          }
        });
        return;
      }
      if (topic === link.base + '/stat/assist_timer' || topic === link.base + '/stat/messages') {
        const json = parse(text) || {};
        const done = topic.endsWith('assist_timer') ? onTimer(json) : onMessages(json);
        if (!done) console.log('[DemoHouse] Not handled: ' + topic + ' ' + text.slice(0, 200));
        return;
      }
      if (topic === link.base + '/stat/tile_video') {
        demoPictures.shown(text);
        return;
      }
      const prefix = link.base + '/cmnd/';
      if (!topic.startsWith(prefix)) return;
      const leaf = topic.slice(prefix.length);
      const json = parse(text);
      let handled = false;
      try {
        if (leaf === 'light' || leaf === 'switch') handled = onLight(json || {});
        else if (leaf === 'cover') handled = onCover(json || {});
        else if (leaf === 'climate') handled = onClimate(json || {});
        else if (leaf === 'media') handled = onMedia(json || {});
        else if (leaf === 'value') handled = onValue(json || {});
        else if (leaf === 'fan') handled = onFan(json || {});
        else if (leaf === 'scene') handled = onScene(text);
        else if (leaf === 'lock' || leaf === 'alarm') handled = onSecured(leaf, json || {});
        else if (leaf === 'entities') handled = search(text);
        else if (leaf === 'tiles') handled = !!(json && demoBridge.data('tiles', JSON.stringify({ v: json.v })));
        else if (leaf === 'camera') handled = demoPictures.camera(json || {});
        else if (leaf === 'view') handled = true;  // The page the panel shows (View targets); nothing to do here.
      } catch (error) {
        console.error('[DemoHouse] ' + error.stack);
      }
      if (!handled) console.log('[DemoHouse] Not handled: ' + leaf + ' ' + text.slice(0, 300) + (sealed ? ' (sealed)' : ''));
    },
  };
})();

demoBridge.attach(demoHouse);
