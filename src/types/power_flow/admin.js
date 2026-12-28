  // Power flow tile (types/power_flow): the node sensors, the consumers, the
  // options and the previews. The record (Tile::flow_entities) holds one
  // entity per line (flow_model.h Role), after the nodes' lines the consumers
  // (kUseMax), each with an icon of its own after a tab.
  const POWER_FLOW_TILE_TYPE = 28;
  const POWER_FLOW_FIELDS = Object.freeze(['flow_pv_entity', 'flow_grid_entity', 'flow_battery_entity',
    'flow_battery_charge_entity', 'flow_home_entity', 'flow_grid_export_entity', 'flow_battery_charging_entity']);
  // The nodes that take one signed sensor or, with "Two sensors", one per
  // direction: the field of the second. A second sensor in the record is the
  // whole choice, the checkbox alone stores nothing.
  const POWER_FLOW_TWO = Object.freeze({ flow_grid: 'flow_grid_export_entity', flow_battery: 'flow_battery_charging_entity' });
  // key_code bits (tile_config.h kFlow*Bit); the card checkbox is the
  // inverse of the stored "no card" bit.
  const POWER_FLOW_OPTIONS = Object.freeze([['flow_header', 1], ['flow_no_card', 2], ['flow_grid_invert', 4],
    ['flow_battery_invert', 8]]);

  function powerFlowLines(record) {
    return String(record || '').split('\n');
  }

  // The record as a request carries it: an empty line as '-'. That is no
  // entity, the panel stores the line as empty (normalizeFlowEntities). Its
  // web server drops the empty lines a form field starts with: without solar
  // the grid's sensor was stored as the solar one (#207).
  function powerFlowRecordToSend(record) {
    return record ? powerFlowLines(record).map(line => line || '-').join('\n') : '';
  }

  function powerFlowRecordFromInputs(tab) {
    const lines = [];
    const single = Object.entries(POWER_FLOW_TWO)
      .filter(([node]) => !document.getElementById(tab + '_' + node + '_two')?.checked).map(([, second]) => second);
    POWER_FLOW_FIELDS.forEach((field, i) => {
      lines[i] = single.includes(field) ? '' : String(document.getElementById(tab + '_' + field)?.value || '').trim();
    });
    for (const use of powerFlowUses(tab)) if (use.entity) lines.push(use.entity + (use.icon ? '\t' + use.icon : ''));
    while (lines.length && !lines[lines.length - 1]) lines.pop();
    return lines.join('\n');
  }

  function powerFlowOptionsFromInputs(tab) {
    let bits = 0;
    if (document.getElementById(tab + '_flow_header')?.checked) bits |= 1;
    if (document.getElementById(tab + '_flow_card')?.checked === false) bits |= 2;
    if (document.getElementById(tab + '_flow_grid_invert')?.checked) bits |= 4;
    if (document.getElementById(tab + '_flow_battery_invert')?.checked) bits |= 8;
    return bits;
  }

  function powerFlowSetOptions(tab, bits) {
    const set = (field, on) => { const box = document.getElementById(tab + '_' + field); if (box) box.checked = on; };
    set('flow_header', (bits & 1) !== 0);
    set('flow_card', (bits & 2) === 0);
    set('flow_grid_invert', (bits & 4) !== 0);
    set('flow_battery_invert', (bits & 8) !== 0);
  }

  // The grid's and the battery's fields for one or two sensors: with two the
  // second picker shows, the first one's label names its direction and there
  // is no sign to invert.
  function powerFlowSyncTwo(tab) {
    for (const node of Object.keys(POWER_FLOW_TWO)) {
      const box = document.getElementById(tab + '_' + node + '_two');
      if (!box) continue;
      document.getElementById(tab + '_' + node + '_second')?.classList.toggle('hidden', !box.checked);
      document.getElementById(tab + '_' + node + '_invert')?.closest('label')?.classList.toggle('hidden', box.checked);
      const texts = box.closest('[data-flow-two]')?.dataset;
      const label = document.querySelector('label[for="' + tab + '_' + node + '_entity_picker"]');
      if (label && texts) label.textContent = box.checked ? texts.flowTwo : texts.flowOne;
    }
  }

  function loadPowerFlowFields(tab, data) {
    const lines = powerFlowLines(data?.flow_entities);
    POWER_FLOW_FIELDS.forEach((field, i) => {
      const input = document.getElementById(tab + '_' + field);
      if (input) input.value = lines[i] || '';
    });
    for (const [node, second] of Object.entries(POWER_FLOW_TWO)) {
      const box = document.getElementById(tab + '_' + node + '_two');
      if (box) box.checked = !!lines[POWER_FLOW_FIELDS.indexOf(second)];
    }
    powerFlowSyncTwo(tab);
    renderPowerFlowUses(tab, powerFlowUsesOf(lines));
    // Stored tiles carry key_code, copied form data (clipboard.js) the
    // option fields.
    powerFlowSetOptions(tab, data && Object.prototype.hasOwnProperty.call(data, 'flow_header')
      ? powerFlowOptionBits(data) : (Number(data?.key_code) || 0));
  }

  function savePowerFlowFields(tab, formData) {
    formData.append('flow_entities', powerFlowRecordFromInputs(tab));
    const bits = powerFlowOptionsFromInputs(tab);
    for (const [name, bit] of POWER_FLOW_OPTIONS) formData.append(name, (bits & bit) ? '1' : '0');
  }

  function resetPowerFlowFields(tab) {
    for (const field of POWER_FLOW_FIELDS) {
      const input = document.getElementById(tab + '_' + field);
      if (input) input.value = '';
    }
    for (const node of Object.keys(POWER_FLOW_TWO)) {
      const box = document.getElementById(tab + '_' + node + '_two');
      if (box) box.checked = false;
    }
    powerFlowSyncTwo(tab);
    renderPowerFlowUses(tab, []);
    powerFlowSetOptions(tab, 0);
  }

  // ----- Consumers ------------------------------------------------------------
  const POWER_FLOW_USE_MAX = 5;
  const POWER_FLOW_USE_ICON = 'power-plug';

  // The consumers of a record's lines, empty lines left out.
  function powerFlowUsesOf(lines) {
    return lines.slice(POWER_FLOW_FIELDS.length, POWER_FLOW_FIELDS.length + POWER_FLOW_USE_MAX).map(line => {
      const [entity, icon] = String(line || '').split('\t');
      return { entity: entity.trim(), icon: String(icon || '').trim() };
    }).filter(use => use.entity);
  }

  // What the editor's rows hold, a new one without its sensor included.
  function powerFlowUses(tab) {
    return Array.from(document.getElementById(tab + '_flow_uses')?.querySelectorAll?.('.flow-use') || []).map(row => ({
      entity: String(row.querySelector('[data-flow-use-entity]')?.value || '').trim(),
      icon: normalizeMdiIconName(row.querySelector('[data-flow-use-icon]')?.value || '')
    }));
  }

  // Each row like a tile's head: the sensor and beside it the icon button of
  // the shared picker (tile-head.js), Automatic being the entity's own icon.
  function renderPowerFlowUses(tab, uses) {
    const list = document.getElementById(tab + '_flow_uses');
    if (!list) return;
    list.innerHTML = uses.map((use, i) => {
      const id = escapeHtml(tab + '_flow_use_' + i);
      return '<div class="tile-head-row flow-use"><div><input type="hidden" id="' + id +
        '" data-entity-picker="sensors" data-flow-use-entity value="' + escapeHtml(use.entity) + '"></div>' +
        '<div><input type="hidden" id="' + id + '_icon" data-flow-use-icon value="' + escapeHtml(use.icon) +
        '"><button type="button" class="tile-icon-picker" id="' + id + '_icon_button" data-icon-input="' + id +
        '_icon" data-icon-entry="1" data-icon-always="1" aria-haspopup="listbox"></button></div></div>';
    }).join('');
    if (typeof setupEntityPickers === 'function') setupEntityPickers(list);
    syncPowerFlowUseIcons(tab);
    document.getElementById(tab + '_flow_uses_label')?.classList.toggle('hidden', !uses.length);
    document.getElementById(tab + '_flow_use_add')?.classList.toggle('hidden',
      uses.length >= POWER_FLOW_USE_MAX || uses.some(use => !use.entity));
  }

  function syncPowerFlowUseIcons(tab) {
    document.getElementById(tab + '_flow_uses')?.querySelectorAll?.('.flow-use').forEach(row => {
      const input = row.querySelector('[data-flow-use-entity]'), button = row.querySelector('.tile-icon-picker');
      const entry = typeof entityPickerEntryFor === 'function' ? entityPickerEntryFor(input, input.value) : null;
      const automatic = entry?.icon || POWER_FLOW_USE_ICON;
      button.dataset.iconAuto = automatic;
      button.innerHTML = '<i class="mdi mdi-' +
        escapeHtml(normalizeMdiIconName(row.querySelector('[data-flow-use-icon]').value) || automatic) + '"></i>';
    });
  }

  // Consumers need a wider tile than the four nodes: it grows to the smallest
  // width that shows them all, or as many as its place allows. False: some
  // have no room.
  function powerFlowGrowForUses(tab) {
    const base = getTileElementLayout(tab, currentTileIndex);
    const wanted = powerFlowUses(tab).filter(use => use.entity).length;
    if (!base || !wanted || typeof POWER_FLOW_LAYOUT === 'undefined') return true;
    const el = document.getElementById(tab + '-tile-' + currentTileIndex);
    const top = document.getElementById(tab + '_flow_header')?.checked ? powerFlowHeaderTop(POWER_FLOW_LAYOUT) : 0;
    const shown = spanW => {
      const size = powerFlowTileSize(el, spanW, base.span_h);
      return powerFlowPlanUses(size.width, size.height, POWER_FLOW_LAYOUT, top, wanted).count;
    };
    const now = shown(base.span_w);
    for (let count = wanted; count > now; count--) {
      for (let spanW = base.span_w + 0.5; spanW <= placeCols(tab); spanW += 0.5) {
        if (shown(spanW) < count) continue;
        const grown = grownTileLayout(tab, 28, [spanW, base.span_h]);
        if (!grown) break;
        applyLayoutInputsFromLayout(tab, grown, false);
        if (newTileSpot && newTileSpot.tab === tab && newTileSpot.index === currentTileIndex) newTileSpot.layout = grown;
        setTileGridPosition(el, grown.col, grown.row, grown.span_w, grown.span_h);
        updateLayoutFromInputs(tab);
        return count === wanted;
      }
    }
    return now === wanted;
  }

  function powerFlowUsesChanged(tab) {
    updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab);
  }

  // The rows come and go, so their events are caught on the document. An
  // emptied sensor takes its row with it.
  document.addEventListener('change', event => {
    if (!event.target?.matches?.('[data-flow-use-entity]')) return;
    const tab = event.target.closest('[data-tab]')?.dataset.tab;
    if (!tab) return;
    renderPowerFlowUses(tab, powerFlowUses(tab).filter(use => use.entity));
    if (!powerFlowGrowForUses(tab) && event.target.value) showNotification(t('pasteNoSpace'), false);
    powerFlowUsesChanged(tab);
  });
  document.addEventListener('input', event => {
    if (!event.target?.matches?.('[data-flow-use-icon]')) return;
    const tab = event.target.closest('[data-tab]')?.dataset.tab;
    if (!tab) return;
    syncPowerFlowUseIcons(tab);
    powerFlowUsesChanged(tab);
  });
  document.addEventListener('click', event => {
    const tab = event.target?.closest?.('[data-flow-use-add]')?.dataset.flowUseAdd;
    if (!tab) return;
    const uses = powerFlowUses(tab).filter(use => use.entity);
    renderPowerFlowUses(tab, [...uses, { entity: '', icon: '' }]);
    // After this click, which would close the new row's list again.
    setTimeout(() => openEntityPicker(document.getElementById(tab + '_flow_use_' + uses.length)), 0);
  });

  // "Show title and icon" with an empty title puts the type's name in, like
  // Auto (type-selection.js placeTileTypeParts names it).
  function powerFlowHeaderTitle(tab) {
    if (!document.getElementById(tab + '_flow_header')?.checked) return;
    const title = document.getElementById(tab + '_tile_title');
    const name = document.getElementById(tab + '_tile_title_auto')?.dataset.autoTitle || '';
    if (!title || String(title.value || '').trim() || !name) return;
    title.value = normalizeTileTitle(name);
    title.dispatchEvent(new Event('input', { bubbles: true }));
  }

  // The stored key_code of a snapshot's options (snapshots.js, import).
  function powerFlowOptionBits(source) {
    let bits = 0;
    for (const [name, bit] of POWER_FLOW_OPTIONS) {
      if (['1', 'true', 'on'].includes(String(source?.[name] ?? '0'))) bits |= bit;
    }
    return bits;
  }

  // ----- Geometry: flow_geometry.h line for line --------------------------
  const POWER_FLOW_BEND_SEGMENTS = 16;

  function powerFlowPolyline() {
    return { p: [], along: [], bend: null, bendFirst: 0, bendLast: 0, bend2: null, bend2First: 0, bend2Last: 0 };
  }

  function powerFlowAdd(line, x, y) {
    const n = line.p.length;
    line.along.push(n ? line.along[n - 1] + Math.hypot(x - line.p[n - 1][0], y - line.p[n - 1][1]) : 0);
    line.p.push([x, y]);
  }

  function powerFlowCircleOffset(radius, d) {
    const q = radius * radius - d * d;
    return q > 0 ? Math.sqrt(q) : 0;
  }

  // C's lroundf: halves away from zero.
  function powerFlowRound(value) {
    return value < 0 ? -Math.round(-value) : Math.round(value);
  }

  // Down (or up) from the source's disc, a quarter circle on whole pixels,
  // along the lane to the target's disc.
  function powerFlowLeg(l, from, dir, to, laneY, spacing) {
    const line = powerFlowPolyline();
    const down = from === 'pv';
    const x = powerFlowRound(l.node.pv[0] + dir * spacing);
    const lane = powerFlowRound(laneY);
    const y0 = l.node[from][1] + (down ? 1 : -1) * powerFlowCircleOffset(l.disc, x - l.node[from][0]);
    const endX = l.node[to][0] - dir * powerFlowCircleOffset(l.disc, lane - l.node[to][1]);
    const sign = lane >= y0 ? 1 : -1;
    const radius = powerFlowRound(Math.min(Math.abs(lane - y0), Math.abs(endX - x)));
    const fromAngle = dir > 0 ? 180 : 0;
    const toAngle = sign > 0 ? 90 : (dir > 0 ? 270 : -90);
    const bend = { cx: x + dir * radius, cy: lane - sign * radius, radius, fromAngle, toAngle };
    powerFlowAdd(line, x, y0);
    if (Math.abs(bend.cy - y0) > 0.5) powerFlowAdd(line, x, bend.cy);
    line.bendFirst = line.p.length - 1;
    if (radius > 0) {
      line.bend = bend;
      for (let i = 1; i <= POWER_FLOW_BEND_SEGMENTS; ++i) {
        const angle = (fromAngle + (toAngle - fromAngle) * i / POWER_FLOW_BEND_SEGMENTS) * Math.PI / 180;
        powerFlowAdd(line, bend.cx + radius * Math.cos(angle), bend.cy + radius * Math.sin(angle));
      }
    }
    line.bendLast = line.p.length - 1;
    if (Math.abs(endX - bend.cx) > 0.5) powerFlowAdd(line, endX, lane);
    return line;
  }

  function powerFlowBend(line, cx, cy, radius, fromAngle, toAngle) {
    const first = line.p.length - 1;
    for (let i = 1; radius > 0 && i <= POWER_FLOW_BEND_SEGMENTS; ++i) {
      const angle = (fromAngle + (toAngle - fromAngle) * i / POWER_FLOW_BEND_SEGMENTS) * Math.PI / 180;
      powerFlowAdd(line, cx + radius * Math.cos(angle), cy + radius * Math.sin(angle));
    }
    return { bend: radius > 0 ? { cx, cy, radius, fromAngle, toAngle } : null, first, last: line.p.length - 1 };
  }

  // How many consumers have room and where (plan_uses).
  function powerFlowPlanUses(width, height, m, top, wanted) {
    const none = { count: 0, column: false, named: false };
    if (wanted <= 0) return none;
    const half = (height - top) / 2 - m.insetY - m.ring, pitch = 2 * m.ring + m.useGap;
    const part = width + m.insetX + m.ring, rows = Math.trunc(2 * half / pitch) + 1;
    if (wanted > 2 && rows > 2 && part - m.useRight - m.useLink >= m.partColumn) {
      return { count: Math.min(wanted, rows, POWER_FLOW_USE_MAX), column: true,
        named: part - m.useRightNamed - m.useLinkNamed >= m.partColumn };
    }
    if (half < pitch || part - m.useRight < m.partStacked) return none;
    return { count: Math.min(wanted, 2), column: false, named: part - m.useRightNamed >= m.partStackedNamed };
  }

  // The consumers' nodes and their lines from the home (build_uses).
  function powerFlowBuildUses(l, spacing) {
    const [hx, hy] = l.node.home, top = l.node.pv[1], bottom = l.node.battery[1], count = l.uses.count;
    l.use = []; l.useLines = [];
    for (let i = 0; i < count; ++i) {
      const line = powerFlowPolyline();
      l.useLines.push(line);
      if (l.uses.column) { l.use.push([l.useX, top + (bottom - top) * i / (count - 1)]); continue; }
      const dir = i ? 1 : -1;
      l.use.push([hx, i ? bottom : top]);
      powerFlowAdd(line, hx, hy + dir * l.disc);
      powerFlowAdd(line, hx, l.use[i][1] - dir * l.disc);
    }
    if (!l.uses.column) return;
    const x0 = hx + powerFlowCircleOffset(l.disc, spacing), x1 = l.useX - l.disc, mid = powerFlowRound((x0 + x1) / 2);
    let radius = (x1 - x0) / 2;
    for (const [, y] of l.use) if (Math.abs(y - hy) >= 1) radius = Math.min(radius, (Math.abs(y - hy) - spacing) / 2);
    const r = Math.max(0, Math.trunc(radius));
    l.use.forEach(([, y], i) => {
      const line = l.useLines[i];
      if (Math.abs(y - hy) < 1) { powerFlowAdd(line, hx + l.disc, hy); powerFlowAdd(line, x1, hy); return; }
      const dir = y < hy ? -1 : 1, lane = powerFlowRound(hy + dir * spacing), row = powerFlowRound(y);
      powerFlowAdd(line, x0, lane);
      if (mid - r - x0 > 0.5) powerFlowAdd(line, mid - r, lane);
      const one = powerFlowBend(line, mid - r, lane + dir * r, r, dir > 0 ? 270 : 90, dir > 0 ? 360 : 0);
      if (Math.abs(row - lane) > 2 * r) powerFlowAdd(line, mid, row - dir * r);
      const two = powerFlowBend(line, mid + r, row - dir * r, r, 180, dir > 0 ? 90 : 270);
      if (x1 - (mid + r) > 0.5) powerFlowAdd(line, x1, row);
      Object.assign(line, { bend: one.bend, bendFirst: one.first, bendLast: one.last,
        bend2: two.bend, bend2First: two.first, bend2Last: two.last });
    });
  }

  function powerFlowHeaderTop(m) { return 2 * m.ring - m.insetY; }

  // `top`: the header's room (flow_geometry.h header_top), the flow below it;
  // `wanted`: the consumers the tile has.
  function powerFlowLayout(width, height, m, top = 0, wanted = 0) {
    const uses = powerFlowPlanUses(width, height, m, top, wanted);
    const useX = width - (uses.named ? m.useRightNamed : m.useRight);
    const homeX = !uses.count ? width - m.insetX - m.ring
      : uses.column ? useX - (uses.named ? m.useLinkNamed : m.useLink) : useX;
    const ox = (homeX + m.insetX + m.ring) / 2, oy = (top + height) / 2;
    const l = { width, height, ring: m.ring, disc: m.disc, uses, useX, node: {
      pv: [ox, top + m.insetY + m.ring], grid: [m.insetX + m.ring, oy],
      home: [homeX, oy], battery: [ox, height - m.insetY - m.ring] } };
    const spacing = Math.min(m.spacing, m.disc * 0.8);
    const gridHome = powerFlowPolyline();
    powerFlowAdd(gridHome, l.node.grid[0] + m.disc, oy);
    powerFlowAdd(gridHome, l.node.home[0] - m.disc, oy);
    const pvBattery = powerFlowPolyline();
    powerFlowAdd(pvBattery, ox, l.node.pv[1] + m.disc);
    powerFlowAdd(pvBattery, ox, l.node.battery[1] - m.disc);
    l.lines = {
      gridHome, pvBattery,
      pvHome: powerFlowLeg(l, 'pv', 1, 'home', oy - spacing, spacing),
      pvGrid: powerFlowLeg(l, 'pv', -1, 'grid', oy - spacing, spacing),
      batHome: powerFlowLeg(l, 'battery', 1, 'home', oy + spacing, spacing),
      batGrid: powerFlowLeg(l, 'battery', -1, 'grid', oy + spacing, spacing),
    };
    powerFlowBuildUses(l, spacing);
    return l;
  }

  function powerFlowPointAt(line, distance) {
    const n = line.p.length;
    if (!n) return [0, 0];
    if (distance <= 0) return line.p[0];
    for (let i = 1; i < n; ++i) {
      if (distance > line.along[i]) continue;
      const piece = line.along[i] - line.along[i - 1];
      const t = piece > 0 ? (distance - line.along[i - 1]) / piece : 0;
      return [line.p[i - 1][0] + (line.p[i][0] - line.p[i - 1][0]) * t,
        line.p[i - 1][1] + (line.p[i][1] - line.p[i - 1][1]) * t];
    }
    return line.p[n - 1];
  }

  // ----- Flows: flow_model.h ------------------------------------------------
  const POWER_FLOW_IDLE_WATTS = 10;

  // A node's two directions (TwoWay): what it gives and what it takes, from
  // one signed sensor or from two.
  function powerFlowFromSigned(watts, invert) {
    const signed = invert ? -watts : watts;
    return { out: Math.max(0, signed), in: Math.max(0, -signed) };
  }
  function powerFlowFromTwo(out, taken) {
    return { out: Math.max(0, out), in: Math.max(0, taken) };
  }
  function powerFlowTakes(power) {
    return power.in >= POWER_FLOW_IDLE_WATTS && power.in > power.out;
  }
  function powerFlowGives(power) {
    return power.out >= POWER_FLOW_IDLE_WATTS && !powerFlowTakes(power);
  }
  function powerFlowBothWays(power) {
    return power.in >= POWER_FLOW_IDLE_WATTS && power.out >= POWER_FLOW_IDLE_WATTS;
  }

  function powerFlowCompute(input) {
    const pos = v => v > 0 ? v : 0;
    const solar = input.hasPv ? pos(input.pv) : 0;
    const gridIn = input.hasGrid ? input.grid.out : 0;
    const gridOut = input.hasGrid ? input.grid.in : 0;
    const batOut = input.hasBattery ? input.battery.out : 0;
    const batIn = input.hasBattery ? input.battery.in : 0;
    const pvGrid = Math.min(solar, gridOut);
    const batGrid = Math.min(batOut, gridOut - pvGrid);
    const solarLeft = solar - pvGrid;
    const pvBattery = Math.min(solarLeft, batIn);
    const gridBattery = Math.min(gridIn, pos(batIn - pvBattery));
    const pvHome = solarLeft - pvBattery;
    const gridHome = gridIn - gridBattery;
    const batHome = batOut - batGrid;
    const idle = v => v >= POWER_FLOW_IDLE_WATTS ? v : 0;
    const gridToBattery = gridBattery > batGrid;
    const into = [['pv', pvHome], ['grid', gridHome], ['battery', batHome]];
    let best = POWER_FLOW_IDLE_WATTS, homeSource = '';
    for (const [node, watts] of into) if (watts >= best) { best = watts; homeSource = node; }
    return {
      watts: { gridHome: idle(gridHome), pvBattery: idle(pvBattery), pvHome: idle(pvHome), pvGrid: idle(pvGrid),
        batHome: idle(batHome), batGrid: idle(gridToBattery ? gridBattery : batGrid) },
      gridToBattery,
      home: input.hasHome ? pos(input.home) : pvHome + gridHome + batHome,
      homeKnown: input.hasHome || input.hasPv || input.hasGrid || input.hasBattery,
      homeSource,
    };
  }

  function powerFlowUnitFactor(unit) {
    const u = String(unit || '').trim();
    if (/^[kK]W$/.test(u)) return 1000;
    if (u === 'MW') return 1e6;
    if (u === 'GW') return 1e9;
    if (u === 'mW') return 0.001;
    return 1;
  }

  function powerFlowNumber(value) {
    const text = String(value ?? '').trim().replace(',', '.');
    if (!text) return null;
    const number = Number.parseFloat(text);
    return Number.isFinite(number) ? number : null;
  }

  // A power's amount and unit, as the panel shows them (renderer.cpp
  // show_power): the unit a step smaller after it (.tile-unit).
  function powerFlowPower(watts) {
    const a = Math.abs(watts);
    if (a >= 999950) return [formatLocalizedNumber(a / 1e6, 1), 'MW'];
    if (a >= 999.5) return [formatLocalizedNumber(a / 1000, 1), 'kW'];
    return [formatLocalizedNumber(a, 0), 'W'];
  }

  // While the battery charges: Home Assistant's charging icon for its level,
  // as on the panel (renderer.cpp charging_icon).
  function powerFlowChargingIcon(level) {
    if (level === null) return 'battery-charging';
    if (level < 10) return 'battery-charging-outline';
    return 'battery-charging-' + Math.min(10, Math.round(level / 10)) * 10;
  }

  // ----- Preview --------------------------------------------------------------
  const POWER_FLOW_COLORS = Object.freeze({ pv: '#FF9800', grid: '#488FC2', gridReturn: '#8353D1', battery: '#F06292',
    batteryOut: '#4DB6AC', header: '#F29C06' });
  // The consumers' colors by their place (renderer.cpp kUseColor).
  const POWER_FLOW_USE_COLORS = Object.freeze(['#D0CC5B', '#964CB5', '#EF5350', '#66BB6A', '#29B6F6']);

  function powerFlowHexRgb(hex) {
    return [1, 3, 5].map(i => parseInt(String(hex).slice(i, i + 2), 16));
  }

  // The plain tile disc of an icon color on the card (tile_icon_disc::tile_fill).
  function powerFlowDisc(card, hex) {
    const rgb = powerFlowHexRgb(hex);
    const glowRaw = String(getComputedStyle(document.documentElement).getPropertyValue('--icon-glow-pct')).trim();
    const glowValue = glowRaw === '' ? 25 : Number(glowRaw);
    const glow = Math.min(100, Math.max(0, Number.isFinite(glowValue) ? glowValue : 25));
    if (panelLight()) {
      const share = Number(panelVar('--pv-light-circle', '0.8'));
      const amount = glow * (Number.isFinite(share) ? share : 0.8) / 100;
      return toneHex(toneBlend(card, toneReadableIcon(rgb), Math.round(Math.min(1, amount) * 255)));
    }
    return toneHex(toneFill(card, rgb, true, glow, false).disc);
  }

  // A tile's size in the panel's pixels from its preview.
  function powerFlowTileSize(el, spanW, spanH) {
    const rootStyle = getComputedStyle(el.isConnected ? el : document.documentElement);
    const scale = parseFloat(rootStyle.getPropertyValue('--radius-preview-scale')) || 0.5;
    const cellW = parseFloat(rootStyle.getPropertyValue('--preview-cell-w'));
    const cellH = parseFloat(rootStyle.getPropertyValue('--preview-cell-h'));
    const gap = parseFloat(rootStyle.getPropertyValue('--preview-gap')) || 0;
    return { rootStyle, scale, width: (cellW > 0 ? spanW * (cellW + gap) - gap : el.offsetWidth) / scale,
      height: (cellH > 0 ? spanH * (cellH + gap) - gap : el.offsetHeight) / scale };
  }

  // Draws the tile like render_power_flow_tile() in display pixels, scaled
  // to the preview tile. `tile`: flow_entities, key_code, span_w, span_h,
  // title, icon_name.
  function applyPowerFlowPreview(el, tile, meta) {
    if (!el || typeof POWER_FLOW_LAYOUT === 'undefined') return;
    const L = POWER_FLOW_LAYOUT;
    el.querySelectorAll(':scope > .tile-icon, :scope > .tile-title, :scope > .tile-value, :scope > .power-flow-preview')
      .forEach(node => node.remove());
    const { rootStyle, scale, width, height } = powerFlowTileSize(el, Math.max(1, Number(tile?.span_w) || 1),
      Math.max(1, Number(tile?.span_h) || 1));
    const bits = Number(tile?.key_code) || 0;
    const onCard = (bits & 2) === 0;
    el.classList.add('power-flow-tile');
    el.classList.toggle('power-flow-no-card', !onCard);
    if (!onCard) el.style.setProperty('--tile-border-tint', 'transparent');

    const lines = powerFlowLines(tile?.flow_entities);
    const entity = { pv: lines[0] || '', grid: lines[1] || '', bat: lines[2] || '', charge: lines[3] || '', home: lines[4] || '',
      gridExport: lines[5] || '', batCharging: lines[6] || '' };
    const values = meta?.values || {}, units = meta?.units || {}, icons = meta?.icons || {}, names = meta?.names || {};
    const watts = id => {
      if (!id) return null;
      const n = powerFlowNumber(values[id]);
      return n === null ? null : n * powerFlowUnitFactor(units[id]);
    };
    // Two sensors are only known together (renderer.cpp cached_two_way).
    const twoWay = (id, second, invert) => {
      const first = watts(id);
      if (!second) return first === null ? null : powerFlowFromSigned(first, invert);
      const taken = watts(second);
      return (id && first === null) || taken === null ? null : powerFlowFromTwo(first || 0, taken);
    };
    const pv = watts(entity.pv), home = watts(entity.home);
    const grid = twoWay(entity.grid, entity.gridExport, (bits & 4) !== 0);
    const bat = twoWay(entity.bat, entity.batCharging, (bits & 8) !== 0);
    const input = { hasPv: pv !== null, hasGrid: !!grid, hasBattery: !!bat, hasHome: home !== null,
      pv: pv || 0, grid: grid || powerFlowFromTwo(0, 0), battery: bat || powerFlowFromTwo(0, 0), home: home || 0 };
    const flows = powerFlowCompute(input);

    const wantedUses = powerFlowUsesOf(lines);
    const l = powerFlowLayout(width, height, L, (bits & 1) ? powerFlowHeaderTop(L) : 0, wantedUses.length);
    const light = panelLight();
    const readable = hex => light ? toneHex(toneReadableIcon(powerFlowHexRgb(hex))) : hex;
    const uses = wantedUses.slice(0, l.uses.count).map((use, i) => {
      const used = watts(use.entity);
      return { ...use, watts: used === null ? null : Math.abs(used), color: POWER_FLOW_USE_COLORS[i], line: l.useLines[i],
        at: l.use[i], name: names[use.entity] || '' };
    });
    const cardHex = String(rootStyle.getPropertyValue('--tile-card') || '').trim() || (light ? '#FFFFFF' : '#1A1A1A');
    const cardRgb = /^#[0-9a-f]{6}$/i.test(cardHex) ? powerFlowHexRgb(cardHex) : (light ? [255, 255, 255] : [26, 26, 26]);
    const idle = !light ? '#3C3C3C' : onCard ? '#DCDEE2' : '#CDD0D5';
    const text = panelRoleHex('text', light ? '#1A1A1A' : '#FFFFFF');
    // The home joins with the first sensor: a tile without any shows no node
    // (user 2026-10-26).
    const shown = { pv: !!entity.pv, grid: !!(entity.grid || entity.gridExport),
      battery: !!(entity.bat || entity.batCharging || entity.charge),
      home: uses.length > 0 || Object.values(entity).some(Boolean) };
    const lineShown = { gridHome: shown.grid, pvBattery: shown.pv && shown.battery, pvHome: shown.pv,
      pvGrid: shown.pv && shown.grid, batHome: shown.battery, batGrid: shown.battery && shown.grid };
    const source = { gridHome: 'grid', pvBattery: 'pv', pvHome: 'pv', pvGrid: 'pv', batHome: 'battery',
      batGrid: flows.gridToBattery ? 'grid' : 'battery' };
    // A node's color now, like the panel (renderer.cpp node_color): the grid
    // purple while it takes the feed-in, the battery magenta only while it
    // charges; a line in the color of its source giving power (source_color).
    const sourceColor = { pv: POWER_FLOW_COLORS.pv, grid: POWER_FLOW_COLORS.grid, battery: POWER_FLOW_COLORS.batteryOut };
    const colorOf = { pv: POWER_FLOW_COLORS.pv,
      grid: powerFlowTakes(input.grid) ? POWER_FLOW_COLORS.gridReturn : POWER_FLOW_COLORS.grid,
      battery: powerFlowTakes(input.battery) ? POWER_FLOW_COLORS.battery : POWER_FLOW_COLORS.batteryOut };
    const r = n => Math.round(n);
    let svg = '';
    // Straight pieces and the bend as a true circle arc, like the panel.
    const path = line => {
      const bends = [[line.bend, line.bendFirst, line.bendLast], [line.bend2, line.bend2First, line.bend2Last]].filter(b => b[0]);
      let d = '';
      line.p.forEach((p, i) => {
        if (bends.some(([, first, last]) => i > first && i < last)) return;
        const arc = bends.find(([, , last]) => i === last)?.[0];
        d += arc ? ' A' + arc.radius + ' ' + arc.radius + ' 0 0 ' + (arc.toAngle > arc.fromAngle ? 1 : 0) + ' ' + r(p[0]) + ' ' + r(p[1])
          : (i ? ' L' : 'M') + r(p[0]) + ' ' + r(p[1]);
      });
      return d;
    };
    const live = name => lineShown[name] && flows.watts[name] > 0;
    for (const pass of [false, true]) {
      for (const name of Object.keys(l.lines)) {
        if (!lineShown[name] || live(name) !== pass) continue;
        const color = pass ? sourceColor[source[name]] : idle;
        svg += '<path d="' + path(l.lines[name]) + '" fill="none" stroke="' + color + '" stroke-width="' + L.lineWidth +
          '" stroke-linecap="round" stroke-linejoin="round"/>';
      }
      for (const use of uses) {
        if ((use.watts !== null && use.watts >= POWER_FLOW_IDLE_WATTS) !== pass) continue;
        svg += '<path d="' + path(use.line) + '" fill="none" stroke="' + (pass ? readable(use.color) : idle) +
          '" stroke-width="' + L.lineWidth + '" stroke-linecap="round" stroke-linejoin="round"/>';
      }
    }
    // One dot halfway along every flow (the device moves it).
    const dot = (line, color) => {
      const p = powerFlowPointAt(line, line.along[line.along.length - 1] / 2);
      svg += '<circle cx="' + r(p[0]) + '" cy="' + r(p[1]) + '" r="' + L.dotRadius + '" fill="' + color + '"/>';
    };
    for (const name of Object.keys(l.lines)) if (live(name)) dot(l.lines[name], sourceColor[source[name]]);
    for (const use of uses) if (use.watts !== null && use.watts >= POWER_FLOW_IDLE_WATTS) dot(use.line, readable(use.color));
    // The global frame line (display-borders.js marks the grid) on the rings
    // only without a card.
    const frame = !onCard && !!el.closest?.('.tile-grid')?.classList.contains('tiles-bordered');
    const frameColor = light ? '#DDDDDD' : '#292929';
    let html = '';
    // A node is the corner of a 1x1 tile (renderer.cpp create_node): the
    // tile's corner disc in a ring shaped like the card corner.
    const square = (cx, cy, half, corner, attributes) => {
      const side = 2 * half;
      return '<rect x="' + (r(cx) - half) + '" y="' + (r(cy) - half) + '" width="' + side + '" height="' + side +
        '" rx="' + Math.min(corner, half) + '" ' + attributes + '/>';
    };
    const node = (cx, cy, hex, icon, mirrored = false, iconColor = hex) => {
      svg += square(cx, cy, L.ring, L.ringCorner, 'fill="' + toneHex(cardRgb) + '"');
      if (frame) {
        svg += square(cx, cy, L.ring - 0.5, L.ringCorner - 0.5, 'fill="none" stroke="' + frameColor + '" stroke-width="1"');
      }
      svg += square(cx, cy, L.disc, L.discCorner, 'fill="' + powerFlowDisc(cardRgb, hex) + '"');
      html += '<i class="mdi mdi-' + escapeHtml(icon) + '" style="position:absolute;left:' + r(cx - L.iconPx / 2) +
        'px;top:' + r(cy - L.iconPx / 2) + 'px;width:' + L.iconPx + 'px;height:' + L.iconPx + 'px;font-size:' + L.iconPx +
        'px;line-height:' + L.iconPx + 'px;text-align:center;color:' + iconColor + (mirrored ? ';transform:scaleX(-1)' : '') +
        '"></i>';
    };
    // `parts`: the amount and its unit ('' for none).
    const label = (x, w, cy, parts, align, color = text) => {
      html += '<div style="position:absolute;left:' + r(x) + 'px;top:' + r(cy - L.valueLine / 2) + 'px;width:' + r(w) +
        'px;height:' + L.valueLine + 'px;line-height:' + L.valueLine + 'px;font-size:' + L.valuePx + 'px;text-align:' +
        align + ';color:' + color + ';white-space:nowrap;overflow:hidden">' + escapeHtml(parts[0]) +
        (parts[1] ? '<span class="tile-unit">' + escapeHtml(parts[1]) + '</span>' : '') + '</div>';
    };
    const power = (known, watts) => known ? powerFlowPower(watts) : ['--', ''];
    // The grid's or the battery's value: its stronger direction; while both
    // flow what it takes and in the next line what it gives, each in its
    // direction's color (renderer.cpp show_two_way).
    const twoWayLabel = (x, w, cy, up, known, amount, outColor, inColor, align) => {
      if (!known || !powerFlowBothWays(amount)) {
        label(x, w, cy, power(known, Math.max(amount.out, amount.in)), align);
        return;
      }
      label(x, w, cy - up, powerFlowPower(amount.in), align, readable(inColor));
      label(x, w, cy - up + L.valueLine, powerFlowPower(amount.out), align, readable(outColor));
    };
    const iconOf = id => String(icons[id] || '').replace(/^mdi:/, '');
    const homeColor = flows.homeSource ? sourceColor[flows.homeSource] : colorOf.grid;
    if (shown.pv) node(l.node.pv[0], l.node.pv[1], POWER_FLOW_COLORS.pv, 'solar-power');
    // The grid's direction past the idle threshold, as on the panel: while
    // it supplies "export" (the arrow leaves the mast towards the lines),
    // while feeding in "import" mirrored (the arrow comes from the lines).
    const supplying = powerFlowGives(input.grid);
    const feeding = powerFlowTakes(input.grid);
    const gridIcon = supplying ? 'transmission-tower-export' : feeding ? 'transmission-tower-import' : 'transmission-tower';
    if (shown.grid) node(l.node.grid[0], l.node.grid[1], colorOf.grid, gridIcon, feeding);
    if (shown.home) node(l.node.home[0], l.node.home[1], homeColor, 'home-lightning-bolt');
    const level = entity.charge ? powerFlowNumber(values[entity.charge]) : null;
    const charging = powerFlowTakes(input.battery);
    if (shown.battery) node(l.node.battery[0], l.node.battery[1], colorOf.battery,
      charging ? powerFlowChargingIcon(level) : iconOf(entity.charge || entity.bat) || 'battery');

    const gap = r(l.ring) + L.valueGap;
    const below = gap + L.valueBelow - (L.valueLine - L.valueBase) + L.valueLine / 2;
    // Beside consumers the values of solar and the battery end at the ring
    // over and under the home, or before their column.
    const right = !uses.length ? width - L.edge : r(l.uses.column ? l.useX : l.node.home[0]) - r(l.ring) - L.edge;
    if (shown.pv) label(r(l.node.pv[0]) + gap, right - r(l.node.pv[0]) - gap, l.node.pv[1],
      power(input.hasPv, pv), 'left');
    if (shown.grid) twoWayLabel(L.edge, 2 * (r(l.node.grid[0]) - L.edge), l.node.grid[1] + below, 0,
      input.hasGrid, input.grid, POWER_FLOW_COLORS.grid, POWER_FLOW_COLORS.gridReturn, 'center');
    // Right of its node a value alone or, in a wide tile, under its name.
    const beside = ([cx, cy], name, parts) => {
      const x = r(cx) + gap, room = width - L.edge - x, off = l.uses.named ? L.nameOffset : 0;
      if (l.uses.named) label(x, room, cy - off, [name, ''], 'left;text-overflow:ellipsis');
      label(x, room, cy + off, parts, 'left');
    };
    const homeKnown = entity.home ? input.hasHome : flows.homeKnown;
    const homeHalf = (uses.length ? r(l.node.grid[0]) : r(width - l.node.home[0])) - L.edge;
    if (shown.home && uses.length && !l.uses.column) {
      beside(l.node.home, document.querySelector?.('label[for$="_flow_home_entity_picker"]')?.textContent || '',
        power(homeKnown, flows.home));
    } else if (shown.home) label(r(l.node.home[0]) - homeHalf, 2 * homeHalf, l.node.home[1] + below,
      power(homeKnown, flows.home), 'center');
    for (const use of uses) {
      node(use.at[0], use.at[1], use.color, use.icon || iconOf(use.entity) || POWER_FLOW_USE_ICON, false, readable(use.color));
      beside(use.at, use.name, power(use.watts !== null, use.watts || 0));
    }
    if (shown.battery) {
      twoWayLabel(r(l.node.battery[0]) + gap, right - r(l.node.battery[0]) - gap, l.node.battery[1], Math.floor(L.valueLine / 2),
        input.hasBattery, input.battery, POWER_FLOW_COLORS.batteryOut, POWER_FLOW_COLORS.battery, 'left');
      const charge = powerFlowNumber(values[entity.charge]);
      label(L.edge, r(l.node.battery[0]) - gap - L.edge, l.node.battery[1],
        entity.charge && charge !== null ? [formatLocalizedNumber(charge, 0), '%'] : ['--', ''], 'right');
    }
    if (bits & 1) {
      node(l.ring, l.ring, POWER_FLOW_COLORS.header,
        normalizeMdiIconName(tile?.icon_name || '') || 'lightning-bolt');
      // The title left beside the header circle (renderer.cpp, #156/#169).
      if (tile?.title) {
        const right = width - L.titleRight;
        const left = r(l.ring * 2) + L.valueGap;
        html += '<div style="position:absolute;left:' + r(left) + 'px;top:' + r(L.titleTop) + 'px;width:' +
          r(right - left) + 'px;line-height:' + L.valueLine + 'px;font-size:' + L.valuePx + 'px;text-align:left;color:' +
          text + ';white-space:nowrap;overflow:hidden;text-overflow:ellipsis">' + escapeHtml(tile.title) + '</div>';
      }
    }
    el.insertAdjacentHTML('afterbegin', '<div class="power-flow-preview" style="position:absolute;left:0;top:0;width:' +
      width.toFixed(2) + 'px;height:' + height.toFixed(2) + 'px;transform:scale(' + scale + ');transform-origin:0 0;' +
      'pointer-events:none"><svg width="' + width.toFixed(2) + '" height="' + height.toFixed(2) +
      '" style="position:absolute;left:0;top:0">' + svg + '</svg>' + html + '</div>');
  }
