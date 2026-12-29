
  // The icon block of the common fields only holds Weather's colored icons
  // option: every circle shows, in its icon's color (user 2026-10-11: no
  // circle options per tile). Stored per-tile disc values of older tiles are
  // kept by the server but no longer drawn.
  function syncIconDiscFields(tab) {
    const weather = (document.getElementById(tab + '_tile_type')?.value || '0') === '12';
    document.getElementById(tab + '_tile_icon_disc_fields')?.classList.toggle('hidden', !weather);
    document.getElementById(tab + '_weather_colored_icons_row')?.classList.toggle('hidden', !weather);
  }

  function collectTypeFieldValues(tab) {
    const prefix = tab;
    const typeValue = document.getElementById(prefix + '_tile_type')?.value || '0';
    const meta = getTileTypeMeta(typeValue);
    const out = {};
    if (!meta.save) return out;
    const fd = new FormData();
    callTypeHandler(meta, 'save', prefix, fd);
    for (const [key, value] of fd.entries()) {
      out[key] = value;
    }
    return out;
  }

  function normalizeSnapshotLayout(snapshot, index, tab = currentTileTab) {
    // The shown grid, like normalizeTileLayout (an upright layout's lower
    // rows must survive the draft and the save).
    const cols = placeCols(tab);
    const rows = placeRows(tab);
    const fallbackCol = (index >= 0) ? ((index % cols) + 1) : 1;
    const firstRow = firstAllowedGridRow(tab);
    const fallbackRow = (index >= 0)
      ? (Math.max(firstRow, Math.floor(index / cols)) + 1)
      : (firstRow + 1);
    let col = clampHalf(snapshot?.col, 1, cols, fallbackCol);
    let row = clampHalf(snapshot?.row, firstRow + 1, rows + 0.5, fallbackRow);
    let spanW = clampHalf(snapshot?.span_w, 0.5, cols, 1);
    let spanH = clampHalf(snapshot?.span_h, 0.5, rows, 1);
    return constrainLayoutToTab(
      normalizeLayoutForTileType(snapshot?.type, col - 1, row - 1,
                                 spanW, spanH),
      tab);
  }

  function buildTileSnapshotFromInputs(tab) {
    const prefix = tab;
    const colorEl = document.getElementById(prefix + '_tile_color');
    const snapshot = {
      type: document.getElementById(prefix + '_tile_type')?.value || '0',
      title: document.getElementById(prefix + '_tile_title')?.value || '',
      icon: document.getElementById(prefix + '_tile_icon')?.value || '',
      color: colorEl?.value || '#2A2A2A',
      bg_color_default: tileColorInputIsDefault(tab) ? '1' : '0',
      col: document.getElementById(prefix + '_tile_col')?.value || '1',
      row: document.getElementById(prefix + '_tile_row')?.value || '1',
      span_w: document.getElementById(prefix + '_tile_span_w')?.value || '1',
      span_h: document.getElementById(prefix + '_tile_span_h')?.value || '1'
    };
    Object.assign(snapshot, collectTypeFieldValues(tab));
    return snapshot;
  }

  function getTileSnapshotForSave(tab, index) {
    const draft = drafts[tab] && drafts[tab][index];
    if (draft && draft._dirty) return Object.assign({}, draft);
    if (currentTileTab === tab && currentTileIndex === index) return buildTileSnapshotFromInputs(tab);
    return null;
  }

  function applySnapshotToTileData(tab, index, snapshot) {
    const tiles = getTilesData(tab);
    if (!Array.isArray(tiles) || index < 0) return;

    const prev = tiles[index] || {};
    // A deleted (empty) tile starts from nothing: merged over the previous
    // data, its entity and options returned with the next tile in the slot.
    const tile = Number(snapshot?.type) === 0 ? {} : Object.assign({}, prev);
    const layout = normalizeSnapshotLayout(snapshot, index, tab);
    const numericFields = ['type', 'sensor_decimals', 'sensor_value_font', 'sensor_display_mode', 'sensor_gauge_min', 'sensor_gauge_max', 'switch_style', 'bar_orientation', 'navigate_target', 'popup_open_mode', 'key_code', 'key_modifier', 'background_opacity', 'icon_disc', 'icon_glow'];

    tile.type = clampInt(snapshot?.type, 0, 255, Number(prev.type) || 0);
    tile.title = snapshot?.title || '';
    tile.icon_name = snapshot?.icon || '';
    tile.bg_color = snapshotBgColorIsDefault(snapshot)
                        ? 0
                        : makeTileBgValue(hexToRgb(snapshot?.color || '#2A2A2A'));
    tile.col = layout.col;
    tile.row = layout.row;
    tile.span_w = layout.span_w;
    tile.span_h = layout.span_h;

    for (const [key, value] of Object.entries(snapshot || {})) {
      if (key === '_dirty' || key === '_rev' || key === 'icon' || key === 'color' || key === 'bg_color_default' || key === 'col' || key === 'row' || key === 'span_w' || key === 'span_h' || key === 'type' || key === 'title') continue;
      if (key === 'sensor_decimals' && String(value ?? '').trim() === '') {
        // An empty decimals field shows the value as it comes (-1 as the server
        // sends it, 0xFF on the panel), never 0: "4, 7, 9m" became "4" (#157).
        tile[key] = -1;
        continue;
      }
      if (numericFields.includes(key)) {
        const num = Number(value);
        tile[key] = Number.isFinite(num) ? num : value;
      } else {
        tile[key] = value;
      }
    }

    if (snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'switch_entity')) {
      tile.sensor_entity = snapshot.switch_entity || '';
    }
    for (const kind of ['number', 'select', 'datetime']) {
      if (snapshot && Object.prototype.hasOwnProperty.call(snapshot, kind + '_entity')) tile.sensor_entity = snapshot[kind + '_entity'] || '';
    }
    if (snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'binary_sensor_entity')) {
      tile.sensor_entity = snapshot.binary_sensor_entity || '';
    }
    if (snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'weather_entity')) {
      tile.sensor_entity = snapshot.weather_entity || '';
    }
    if (snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'energy_entity')) {
      tile.sensor_entity = snapshot.energy_entity || '';
    }
    if (snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'climate_entity')) {
      tile.sensor_entity = snapshot.climate_entity || '';
    }
    if (snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'cover_entity')) {
      tile.sensor_entity = snapshot.cover_entity || '';
    }
    if (snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'camera_entity')) {
      tile.sensor_entity = snapshot.camera_entity || '';
    }
    // The Media popup's layout in its stored field (types/media/admin.js).
    if (Number(tile.type) === 15 && snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'media_layout')) {
      tile.sensor_display_mode = String(snapshot.media_layout) === '1' ? 1 : 0;
    }
    // The Media tile's extra controls in key_code (types/media/admin.js).
    if (Number(tile.type) === 15 && snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'media_volume')) {
      tile.key_code = mediaTileOptionBits(snapshot);
    }
    // The Camera tile's picture options in their stored fields (types/camera/admin.js).
    if (Number(tile.type) === 18 && snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'camera_display')) {
      const camera = cameraPictureOptionsOf(snapshot);
      tile.sensor_display_mode = camera.picture ? 1 : 0;
      tile.sensor_decimals = Math.max(0, CAMERA_FITS.indexOf(camera.fit));
      tile.image_slideshow_sec = camera.live ? CAMERA_EVERY_LIVE : camera.every;
      tile.key_code = cameraTransparency(snapshot.camera_transparency);
      tile.key_modifier = cameraOptionFlags({head: snapshot.camera_head, tap: snapshot.camera_tap, shows: snapshot.camera_shows});
      tile.camera_entries = snapshot.camera_entries || '';
    }
    for (const kind of ['lock', 'alarm', 'fan', 'vacuum']) {
      if (snapshot && Object.prototype.hasOwnProperty.call(snapshot, kind + '_entity')) tile.sensor_entity = snapshot[kind + '_entity'] || '';
    }
    // The Vacuum popup's layout (types/device/web.cpp vacuum_layout).
    if (Number(tile.type) === 29 && snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'vacuum_layout')) {
      tile.sensor_display_mode = String(snapshot.vacuum_layout) === '1' ? 1 : 0;
    }
    if (Number(tile.type) === 29 && snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'vacuum_map')) {
      tile.vacuum_map = snapshot.vacuum_map || '';
    }
    if (Number(tile.type) === 29 && snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'vacuum_every')) {
      tile.image_slideshow_sec = Math.max(3, Math.min(60, Number(snapshot.vacuum_every) || 5));
    }
    // Calendar: the view and the first day of the week (types/calendar/web.h).
    if (Number(tile.type) === 27 && snapshot) {
      if (Object.prototype.hasOwnProperty.call(snapshot, 'calendar_view')) tile.sensor_display_mode = Number(snapshot.calendar_view) || 0;
      if (Object.prototype.hasOwnProperty.call(snapshot, 'calendar_week_start')) {
        const value = Number(snapshot.calendar_week_start);
        tile.sensor_decimals = [0, 1, 6].includes(value) ? value : 255;
      }
    }
    // The Timer's preset length in seconds (types/timer/admin.js, timer_preset.h).
    if (Number(tile.type) === 30 && snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'timer_length')) {
      const seconds = Number(snapshot.timer_length);
      tile.sensor_gauge_min = Number.isFinite(seconds) && seconds > 0 ? Math.min(Math.floor(seconds), 24 * 3600) : 0;
    }
    if (snapshot && (Object.prototype.hasOwnProperty.call(snapshot, 'clock_show_time') || Object.prototype.hasOwnProperty.call(snapshot, 'clock_show_date'))) {
      let flags = 0;
      if (String(snapshot.clock_show_time || '0') === '1') flags |= 1;
      if (String(snapshot.clock_show_date || '0') === '1') flags |= 2;
      if (flags === 0) flags = 1;
      tile.sensor_decimals = flags;
    }
    if (snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'clock_time_format')) {
      const num = Number(snapshot.clock_time_format);
      tile.sensor_gauge_min = Number.isFinite(num) ? num : 0;
    }
    if (snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'clock_date_format')) {
      const num = Number(snapshot.clock_date_format);
      tile.sensor_gauge_max = Number.isFinite(num) ? num : 0;
    }
    if (snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'animation_fit')) {
      const num = Number(snapshot.animation_fit);
      tile.sensor_display_mode = Number.isFinite(num) ? num : 0;
    }
    if (snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'animation_zoom')) {
      const num = Number(snapshot.animation_zoom);
      tile.sensor_gauge_max = Number.isFinite(num) ? num : 100;
    }

    // The Text tile's alignment in its stored field (types/text/text_options.h).
    if (Number(tile.type) === 10 && snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'text_options')) {
      const num = Number(snapshot.text_options);
      tile.sensor_gauge_max = Number.isFinite(num) ? num : 100;
    }
    if ([8,9,10].includes(Number(tile.type)) && snapshot?.tile_border !== undefined) {
      tile.sensor_display_mode = ['0','false'].includes(String(snapshot.tile_border)) ? 1 : 0;
    }
    // The Power flow options in their stored field (types/power_flow/admin.js).
    if (Number(tile.type) === 28 && snapshot && Object.prototype.hasOwnProperty.call(snapshot, 'flow_header')) {
      tile.key_code = powerFlowOptionBits(snapshot);
    }
    if (Number(tile.type) === 12 && snapshot?.weather_colored_icons !== undefined) {
      tile.sensor_display_mode = ['0','false'].includes(String(snapshot.weather_colored_icons)) ? 1 : 0;
    }
    if (Number(tile.type) === 12 && snapshot?.weather_forecast !== undefined) {
      tile.sensor_decimals = snapshot.weather_forecast === 'hours' ? 1 : 255;
    }
    tiles[index] = tile;
    tilesData[tab] = tiles;
  }

  function markLatestSaveRequest(tab, index, requestId) {
    if (!latestSaveRequestByTab[tab]) latestSaveRequestByTab[tab] = {};
    latestSaveRequestByTab[tab][index] = requestId;
  }

  function isLatestSaveRequest(tab, index, requestId) {
    return !!(latestSaveRequestByTab[tab] && latestSaveRequestByTab[tab][index] === requestId);
  }

  function getTileSaveKey(tab, index) {
    return tab + ':' + index;
  }

  function queueSaveAfterFlight(tab, index, silent = true) {
    const saveKey = getTileSaveKey(tab, index);
    const existing = queuedSaveByTile[saveKey];
    queuedSaveByTile[saveKey] = {
      silent: existing ? (existing.silent && silent) : silent
    };
  }

  function flushQueuedSave(tab, index) {
    const saveKey = getTileSaveKey(tab, index);
    if (saveInFlightByTile[saveKey]) return;
    const queued = queuedSaveByTile[saveKey];
    if (!queued) return;
    delete queuedSaveByTile[saveKey];
    saveTile(tab, queued.silent, index);
  }
