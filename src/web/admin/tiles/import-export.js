
  function downloadJsonFile(filename, content) {
    const blob = new Blob([content], { type: 'application/json' });
    const url = URL.createObjectURL(blob);
    const a = document.createElement('a');
    a.href = url;
    a.download = filename;
    document.body.appendChild(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 5000);
  }

  // An export's file name tells the panels apart (issue #194): Home's own
  // title (the head bar tab's, left out when it is the automatic one), the
  // model and the start of the device ID, whose end is the same on many boards.
  function exportFileName() {
    const tab = document.querySelector('textarea.home-head-title')?.id.replace(/_head_tile_title$/, '');
    const parts = ['hometiles', tab ? homeHeadState(tab).title : '', PANEL_MODEL, PANEL_ID.slice(0, 4)]
      .map(part => part.replace(/[^\p{L}\p{N}]+/gu, '-').replace(/^-|-$/g, '')).filter(Boolean);
    const now = new Date();
    const time = new Date(now.getTime() - now.getTimezoneOffset() * 60000).toISOString().slice(0, 19);
    return [...parts, time.replace('T', '_').replace(/:/g, '-')].join('_') + '.json';
  }

  function parseBgColorValue(value) {
    if (value === undefined || value === null) return 0;
    if (typeof value === 'string') {
      let v = value.trim();
      if (!v.length) return 0;
      if (v.startsWith('#')) return parseInt(v.substring(1), 16) || 0;
      if (v.startsWith('0x') || v.startsWith('0X')) return parseInt(v, 16) || 0;
    }
    const num = parseInt(value, 10);
    return isNaN(num) ? 0 : num;
  }

  function buildScreensaverExportConfig(data) {
    return {
      version: Number(data?.version || 1),
      use_wallpapers: !!data?.use_wallpapers,
      shuffle: !!data?.shuffle,
      tile_shadow: !!data?.tile_shadow,
      tile_border: data?.tile_border !== false,
      show_time: !!data?.show_time,
      show_date: !!data?.show_date,
      show_weekday: !!data?.show_weekday,
      clock_shadow: !!data?.clock_shadow,
      clock_fill: !!data?.clock_fill,
      clock_fill_color: /^#[0-9a-f]{6}$/i.test(String(data?.clock_fill_color || ''))
        ? String(data.clock_fill_color).toUpperCase() : '#000000',
      clock_fill_opacity: Math.round(ssClamp(data?.clock_fill_opacity ?? 128, 0, 255)),
      time_format: Number(data?.time_format || 0),
      date_format: Number(data?.date_format || 0),
      time_alignment: Math.round(ssClamp(data?.time_alignment ?? 1, 0, 2)),
      date_alignment: Math.round(ssClamp(data?.date_alignment ?? 1, 0, 2)),
      time_font_size: Number(data?.time_font_size || 48),
      date_font_size: Number(data?.date_font_size || 28),
      clock_x: Number(data?.clock_x ?? 500),
      clock_y: Number(data?.clock_y ?? 350),
      duration_seconds: Number(data?.duration_seconds ?? 15),
      wallpapers: Array.isArray(data?.wallpapers) ? data.wallpapers.map(wallpaper => ({
        file_name: String(wallpaper?.file_name || ''),
        enabled: !!wallpaper?.enabled,
        focus_x: Number(wallpaper?.focus_x ?? 500),
        focus_y: Number(wallpaper?.focus_y ?? 500),
        zoom: Number(wallpaper?.zoom ?? 1000)
      })) : []
    };
  }

  // Whether the Settings tile is hidden, and the parked tile then: the
  // import restores both (issue #70). The page holds them in the Home tab's
  // parking slot, rendered from the device config.
  // The Settings tile as the panel stores it (/api/layouts settings), like
  // every other tile (user 2026-10-22: the export took the Web Admin's own
  // picture of it, a place of the shown layout beside the panel's stored
  // ones): hidden or not, and the parked tile's look, size and classic place.
  function exportSettingsTileState(layoutData) {
    const settings = layoutData?.success ? layoutData.settings : null;
    if (!settings || typeof settings.hidden !== 'boolean') return undefined;
    if (!settings.hidden) return { hidden: false };
    const tile = settings.tile || {};
    return {
      hidden: true,
      title: String(tile.title || ''),
      icon_name: String(tile.icon_name || ''),
      bg_color: Number(tile.bg_color || 0),
      col: Number(tile.col || 0),
      row: Number(tile.row || 0),
      span_w: Number(tile.span_w || 1),
      span_h: Number(tile.span_h || 1)
    };
  }

  async function exportTilesConfig() {
    try {
      const foldersRequest = fetch('/api/folders').then(async res => {
        const data = await res.json();
        if (!res.ok || !Array.isArray(data)) {
          throw new Error('Folder export failed');
        }
        return data.map(folder => ({
          id: Number(folder?.id || 0),
          parent_id: Number(folder?.parent_id || 0),
          name: String(folder?.name || ''),
          icon_name: String(folder?.icon_name || '')
        }));
      });
      const screensaverConfigRequest = fetch('/api/screensaver').then(async res => {
        const data = await res.json();
        if (!res.ok || !data?.success) throw new Error('Screensaver config export failed');
        return data;
      });
      // The classic places, like the folders' (screensaver_places.h).
      const screensaverGridRequest = fetch(
        '/api/tiles?folder=' + encodeURIComponent(SCREENSAVER_FOLDER_ID) + '&layout=classic'
      ).then(async res => {
        const data = await res.json();
        if (!res.ok || !Array.isArray(data)) throw new Error('Screensaver grid export failed');
        return data.map(tile => {
          const exported = {...tile};
          delete exported.folder_pin_enabled;
          delete exported.folder_pin;
          return exported;
        });
      });
      const [folders, screensaverData, screensaverGrid] = await Promise.all([
        foldersRequest, screensaverConfigRequest, screensaverGridRequest
      ]);
      // The tiles with their classic places whatever layout is shown; the
      // other layouts' places come with the layout file (tile_layouts.h).
      const layoutsRequest = fetch('/api/layouts', {cache: 'no-store'})
        .then(res => res.ok ? res.json() : null).catch(() => null);
      const tilesLists = await Promise.all(folders.map(async folder => {
        const response = await fetch(
          '/api/tiles?folder=' + encodeURIComponent(folder.id) + '&layout=classic');
        const data = await response.json();
        if (!response.ok || !Array.isArray(data)) {
          throw new Error('Folder grid export failed');
        }
        return data.map(tile => {
          const exported = {...tile};
          delete exported.folder_pin_enabled;
          delete exported.folder_pin;
          return exported;
        });
      }));

      const grids = {};
      folders.forEach((folder, idx) => {
        grids[String(folder.id)] =
          Array.isArray(tilesLists[idx]) ? tilesLists[idx] : [];
      });
      const layoutData = await layoutsRequest;

      const payload = {
        version: 3,
        exported_at: new Date().toISOString(),
        folders: folders,
        grids: grids,
        settings_tile: exportSettingsTileState(layoutData),
        // Every layout goes with the tiles (user 2026-10-21): the bar and
        // upright places with the pages, the screensaver clock and where
        // Settings is parked per layout. Another screen takes the layouts
        // whose places fit into its own grid (layoutPlacesHere).
        layouts: layoutData?.success ? {
          screen_width: LAYOUTS.classic.screenW,
          screen_height: LAYOUTS.classic.screenH,
          grids: {bar: [LAYOUTS.bar?.cols, LAYOUTS.bar?.rows], portrait: [LAYOUTS.portrait?.cols, LAYOUTS.portrait?.rows]},
          active: layoutData.stored,
          places: layoutData.places,
          clock: layoutData.clock,
          settings_parked: layoutData.settings?.parked,
          parked_settings_view: layoutData.settings?.tile?.view_id
        } : undefined,
        screensaver: {
          version: 2,
          config: buildScreensaverExportConfig(screensaverData),
          grid: screensaverGrid,
          source_layout: {
            screen_width: Number(screensaverData.screen_width || 0),
            screen_height: Number(screensaverData.screen_height || 0),
            grid_cols: Number(screensaverData.grid_cols || 0),
            grid_rows: Number(screensaverData.grid_rows || 0)
          }
        }
      };
      downloadJsonFile(exportFileName(), JSON.stringify(payload, null, 2));
      showNotification(t('exportCreated'));
    } catch (e) {
      showNotification(t('exportFailed'), false);
    }
  }

  function triggerTilesImport(tab) {
    const input = document.getElementById(tab + '_tile_import');
    if (!input) return;
    input.value = '';
    input.click();
  }

  // The import's progress under its buttons, like the firmware update's
  // (ota.js): a line and a bar that stay until the import ends; the end and
  // an error stay readable. Every tile written or cleared and every layout
  // saved is a step; the total is counted before anything is written.
  let importProgress = null;

  function setImportProgress(message, phase = 'idle', tone = '', percent = null) {
    const status = document.getElementById('tile_import_status');
    const progress = document.getElementById('tile_import_progress');
    const bar = document.getElementById('tile_import_progress_bar');
    if (status) {
      status.textContent = message || '';
      status.classList.remove('error', 'success');
      if (tone === 'error' || tone === 'success') status.classList.add(tone);
    }
    if (progress) {
      progress.classList.toggle('is-hidden', phase === 'idle');
      progress.setAttribute('aria-hidden', phase === 'idle' ? 'true' : 'false');
    }
    if (bar) bar.style.width = (phase === 'done' ? 100 : Math.max(0, Math.min(100, percent || 0))) + '%';
    for (const id of ['tile_export_btn', 'tile_import_btn']) {
      const button = document.getElementById(id);
      if (button) button.disabled = phase === 'busy';
    }
  }

  function showImportStep() {
    if (!importProgress) return;
    const {done, total} = importProgress;
    setImportProgress(t('importProgress').replace('{done}', done).replace('{total}', total), 'busy', '',
                      total ? (done * 100) / total : 0);
  }

  // One step done; a step the count did not foresee (a folder the export
  // shares with the panel) makes the total grow with it instead of passing it.
  function importStep() {
    if (!importProgress) return;
    importProgress.done++;
    if (importProgress.done > importProgress.total) importProgress.total = importProgress.done;
    showImportStep();
  }

  function importTilesConfig(tab, files) {
    if (!files || !files.length) return;
    const file = files[0];
    const reader = new FileReader();
    reader.onload = async () => {
      let payload = null;
      try {
        payload = JSON.parse(reader.result);
      } catch (e) {
        showNotification(t('importInvalidJson'), false);
        setImportProgress(t('importInvalidJson'), 'idle', 'error');
        return;
      }
      await importTilesPayload(payload);
    };
    reader.onerror = () => {
      showNotification(t('importFailed'), false);
      setImportProgress(t('importFailed'), 'idle', 'error');
    };
    reader.readAsText(file);
  }

  function normalizeImportFolderName(value) {
    return String(value || '').trim().toLowerCase();
  }

  function normalizeImportFolderIcon(value) {
    return normalizeIconName(value || '');
  }

  async function fetchFoldersForImport() {
    const res = await fetch('/api/folders');
    if (!res.ok) throw new Error('Folder fetch failed');
    const data = await res.json();
    return Array.isArray(data) ? data : [];
  }

  async function fetchTilesForImport(folderId) {
    const res = await fetch('/api/tiles?folder=' + encodeURIComponent(folderId) + '&layout=classic');
    if (!res.ok) throw new Error('Tile fetch failed');
    const data = await res.json();
    return Array.isArray(data) ? data : [];
  }

  function buildEmptyImportTile(index) {
    // Entries behind the classic cells start over at the first cell, like the
    // firmware's defaults (grid_slots.h): every place lies on the grid.
    const cell = index % (GRID_COLS * GRID_ROWS);
    return {
      type: 0,
      title: '',
      icon_name: '',
      bg_color: 0,
      col: cell % GRID_COLS,
      row: Math.floor(cell / GRID_COLS),
      span_w: 1,
      span_h: 1
    };
  }

  function updateFolderImportMap(sourceFolders, targetFolders, sourceToTarget) {
    let changed = false;
    sourceFolders.forEach(sourceFolder => {
      const sourceId = parseInt(sourceFolder && sourceFolder.id, 10);
      const sourceParentId = parseInt(sourceFolder && sourceFolder.parent_id, 10);
      if (isNaN(sourceId) || sourceId === 0 || isNaN(sourceParentId)) return;
      // A folder its folder tile already mapped keeps that exact target; two
      // folders with the same name and icon would otherwise share one.
      if (sourceToTarget[sourceId] !== undefined) return;
      const targetParentId = sourceToTarget[sourceParentId];
      if (targetParentId === undefined) return;
      const sourceName = normalizeImportFolderName(sourceFolder.name);
      const sourceIcon = normalizeImportFolderIcon(sourceFolder.icon_name);
      const match = targetFolders.find(targetFolder =>
        Number(targetFolder.parent_id) === Number(targetParentId) &&
        normalizeImportFolderName(targetFolder.name) === sourceName &&
        normalizeImportFolderIcon(targetFolder.icon_name) === sourceIcon
      );
      if (match && sourceToTarget[sourceId] !== Number(match.id)) {
        sourceToTarget[sourceId] = Number(match.id);
        changed = true;
      }
    });
    return changed;
  }

  // The type postTile sends: old exports stored folder, Settings and Back
  // tiles as a navigate tile with a kind.
  function importTileType(tile) {
    const type = Number(tile && tile.type);
    if (isNaN(type)) return 0;
    if (type === 4 && tile.navigate_kind !== undefined && tile.navigate_kind !== null) {
      const kind = Number(tile.navigate_kind);
      if (kind === 1) return 7;
      if (kind === 2) return 8;
    }
    return type;
  }

  // A tile as the import messages name it: its title, else its type.
  function importTileName(tile) {
    const title = String(tile?.title || '').replace(/\s+/g, ' ').trim();
    if (title) return title;
    const type = importTileType(tile);
    const option = document.querySelector('select[id$="_tile_type"] option[value="' + type + '"]');
    return option ? option.textContent.trim() : String(type);
  }

  class TileImportError extends Error {
    constructor(message, kind, tile, folderName) {
      super(message);
      this.kind = kind;
      this.tile = tile;
      this.folderName = folderName;
    }
  }

  // One Home or folder grid of an import, planned before anything is
  // written: every tile where postTile will place it, and where the
  // target's system tile (Settings in Home, Back in a folder) ends up. A
  // system tile in the export takes its exported place. Without one (an
  // export with the Settings tile hidden) the target's own stays where it
  // is, or moves to the nearest free place when an imported tile needs its
  // cell (issue #70). A tile that cannot be placed is returned as the
  // conflict, as the server would refuse it (tile_geometry::supported,
  // placementOverlaps). The places are the classic layout's, checked on the
  // stored grid whatever layout the panel shows (a 7 x 5 export against the
  // head bar's 6 x 4 stopped every import, 2026-10-21). `fit`: an export from
  // another grid has no conflicts, its tiles are fitted into this one.
  function planImportGrid(sourceTiles, systemType, targetSystem, tab, fit = false) {
    const tileCount = TILES_PER_GRID;
    const occupied = Array.from({ length: GRID_ROWS * 2 }, () => Array(GRID_COLS * 2).fill(false));
    const cells = (layout, mark) => {
      for (let y = layout.row * 2; y < (layout.row + layout.span_h) * 2; y++) {
        for (let x = layout.col * 2; x < (layout.col + layout.span_w) * 2; x++) {
          if (!mark && occupied[y][x]) return false;
          if (mark) occupied[y][x] = true;
        }
      }
      return true;
    };
    const fits = (type, layout) => supportedTileLayout(type, layout) &&
      layout.col + layout.span_w <= GRID_COLS && layout.row + layout.span_h <= GRID_ROWS &&
      cells(layout, false);

    // A tile from the classic storage (the layout window's) takes no room:
    // it keeps a valid placeholder place, the server leaves it out of the
    // overlap checks (layout_hidden).
    const stored = entry => !!entry.tile.layout_hidden;
    const placeholder = entry => {
      const layout = entry.layout;
      if (layout.col + layout.span_w > GRID_COLS) layout.col = Math.max(0, GRID_COLS - layout.span_w);
      if (layout.row + layout.span_h > GRID_ROWS) layout.row = Math.max(0, GRID_ROWS - layout.span_h);
    };

    const entries = [];
    let sourceSystem = null;
    (Array.isArray(sourceTiles) ? sourceTiles : []).forEach((tile, index) => {
      const type = importTileType(tile);
      if (!type) return;
      const entry = { tile, type, layout: normalizeTileLayout({ ...tile, type }, index, tab, true) };
      if (type === systemType && !sourceSystem) sourceSystem = entry;
      else entries.push(entry);
    });
    // Settings belongs to Home, Back to folders; one of each.
    const misplaced = entries.find(entry => entry.type === 7 || entry.type === 8);
    if (misplaced) return { conflict: misplaced.tile };
    if (entries.length + (sourceSystem || targetSystem ? 1 : 0) > tileCount) {
      return { conflict: entries[entries.length - 1].tile };
    }
    if (fit) return fitImportGrid(entries, sourceSystem, targetSystem);

    // An exported system tile replaces the target's; a target without one
    // (Settings hidden there) keeps it hidden and the place stays free.
    const placeSystem = !!(sourceSystem && targetSystem);
    if (placeSystem && stored(sourceSystem)) {
      placeholder(sourceSystem);
    } else if (placeSystem) {
      if (!fits(systemType, sourceSystem.layout)) return { conflict: sourceSystem.tile };
      cells(sourceSystem.layout, true);
    }
    for (const entry of entries) {
      if (stored(entry)) {
        placeholder(entry);
        continue;
      }
      if (!fits(entry.type, entry.layout)) return { conflict: entry.tile };
      cells(entry.layout, true);
    }
    const tiles = entries.map(entry => ({ ...entry.tile, ...entry.layout }));
    if (placeSystem) return { tiles, system: { ...sourceSystem.tile, ...sourceSystem.layout }, systemExported: true };
    if (!targetSystem) return { tiles, system: null };

    const current = normalizeTileLayout(targetSystem, 0, tab, true);
    if (fits(systemType, current)) return { tiles, system: null };
    let best = null;
    for (let row = 0; row + current.span_h <= GRID_ROWS; row += 0.5) {
      for (let col = 0; col + current.span_w <= GRID_COLS; col += 0.5) {
        const layout = { ...current, col, row };
        const distance = Math.abs(col - current.col) + Math.abs(row - current.row);
        if ((!best || distance < best.distance) && fits(systemType, layout)) best = { layout, distance };
      }
    }
    if (!best) return { conflict: targetSystem };
    return { tiles, system: { ...targetSystem, ...best.layout } };
  }

  // An export's grid on this panel's other one (fitImportPlaces): a tile
  // without room lies in the classic storage, with a placeholder place.
  function fitImportGrid(entries, sourceSystem, targetSystem) {
    const system = targetSystem ? (sourceSystem ? sourceSystem.tile : targetSystem) : null;
    const list = entries.map(({ tile, type }) => ({ type, place: tile, must: type === 4, stored: !!tile.layout_hidden }));
    if (system) list.unshift({ type: importTileType(system), place: system, must: true, stored: false });
    const places = fitImportPlaces(list, GRID_COLS, GRID_ROWS);
    const lost = list.findIndex((entry, index) => entry.must && !places[index]);
    if (lost >= 0) return { conflict: list[lost].place };
    const systemPlace = system ? places.shift() : null;
    const tiles = entries.map(({ tile }, index) => (places[index]
      ? { ...tile, ...places[index], layout_hidden: false }
      : { ...tile, layout_hidden: true, layout_spot: undefined, col: 0, row: 0 }));
    const stored = entries.filter(({ tile }, index) => !tile.layout_hidden && !places[index]).length;
    return { tiles, stored, system: system && { ...system, ...systemPlace }, systemExported: !!(system && sourceSystem) };
  }

  // Whether an export comes from another classic grid. It names its own with
  // the screensaver; an older one or one made by hand shows it by a tile
  // beside this grid.
  function importNeedsFit(grids, sourceLayout) {
    const cols = Number(sourceLayout?.grid_cols), rows = Number(sourceLayout?.grid_rows);
    if (cols > 0 && rows > 0) return cols !== GRID_COLS || rows !== GRID_ROWS;
    return Object.values(grids).some(tiles => Array.isArray(tiles) && tiles.some(tile => importTileType(tile) &&
      !tile.layout_hidden && (Number(tile.col || 0) + Number(tile.span_w || 1) > GRID_COLS ||
                              Number(tile.row || 0) + Number(tile.span_h || 1) > GRID_ROWS)));
  }

  // Writes a planned grid over its current tiles: the old tiles go first
  // so no imported tile meets one of them, then the system tile takes its
  // place, then the imported tiles. Empty cells are not written. A folder
  // tile maps its exported folder to the one the server created for it.
  // Where each exported tile landed ({source, view, target, index}), so the
  // other layouts' places follow their tiles (restoreImportLayouts).
  let importedSlots = [];
  // How many tiles found no room on the screen, per layout (import-fit.js).
  let importStored = {};

  async function applyImportGrid(folderId, currentTiles, plan, systemType, folderName, sourceToTarget = null,
                                 sourceFolderId = null) {
    const tileCount = TILES_PER_GRID;
    const systemIndex = currentTiles.findIndex(tile => importTileType(tile) === systemType);
    const post = async (index, tile) => {
      try {
        return await postTile(folderId, index, tile, sourceToTarget);
      } catch (e) {
        throw new TileImportError(e.message, 'stopped', tile, folderName);
      }
    };
    for (let i = 0; i < tileCount; i++) {
      if (i !== systemIndex && importTileType(currentTiles[i]) !== 0) {
        await post(i, buildEmptyImportTile(i));
      }
    }
    const note = (tile, index) => {
      if (sourceFolderId !== null && Number(tile.view_id) > 0) {
        importedSlots.push({source: sourceFolderId, view: Number(tile.view_id), target: folderId, index});
      }
    };
    if (systemIndex >= 0 && plan.system) {
      await post(systemIndex, plan.system);
      if (plan.systemExported) note(plan.system, systemIndex);
    }
    const freeIndices = [];
    for (let i = 0; i < tileCount; i++) {
      if (i !== systemIndex) freeIndices.push(i);
    }
    for (let i = 0; i < plan.tiles.length; i++) {
      const tile = plan.tiles[i];
      const data = await post(freeIndices[i], tile);
      note(tile, freeIndices[i]);
      const sourceTarget = Number(tile.navigate_target);
      const target = Number(data && data.navigate_target);
      if (sourceToTarget && importTileType(tile) === 4 && sourceTarget > 0 && target > 0 &&
          sourceToTarget[sourceTarget] === undefined) {
        sourceToTarget[sourceTarget] = target;
      }
    }
  }

  // Hides or shows the Settings tile through the access settings save, which
  // keeps the PIN and the swipe gesture as they are; a shown tile takes the
  // exported place, a hidden one the exported parked tile.
  async function setSettingsTileHiddenForImport(hidden, snapshot, target, folderName) {
    const saved = typeof saveSettingsAccess === 'function' && typeof readSettingsAccessState === 'function'
      ? await saveSettingsAccess(null, target, snapshot, { ...readSettingsAccessState(), tileHidden: hidden }, false)
      : false;
    if (!saved) {
      throw new TileImportError('Settings tile visibility not saved', 'stopped',
                                { type: 7, title: snapshot?.title || '' }, folderName);
    }
  }

  // A folder created by the import gets its Back tile in the first free
  // cell, the top-left one of an empty grid (TileConfig::ensureBackTile).
  const NEW_FOLDER_BACK_TILE = { type: 8, title: '', icon_name: 'arrow-left', col: 0, row: 0, span_w: 1, span_h: 1 };

  async function replaceFolderGridForImport(folderId, sourceTiles, systemType, folderName, sourceToTarget = null,
                                           sourceFolderId = null, fit = false) {
    const currentTiles = await fetchTilesForImport(folderId);
    const targetSystem = currentTiles.find(tile => importTileType(tile) === systemType) || null;
    const plan = planImportGrid(sourceTiles, systemType, targetSystem, tabByFolder[folderId] || '', fit);
    if (plan.conflict) throw new TileImportError('Import layout conflict', 'stopped', plan.conflict, folderName);
    await applyImportGrid(folderId, currentTiles, plan, systemType, folderName, sourceToTarget, sourceFolderId);
  }

  // The head bar and upright grids of the boards' screens, for backups that do
  // not name theirs (before 2026-12-17).
  const BACKUP_GRIDS = {
    '1280x800': {bar: [6, 4], portrait: [4, 6.5]}, '1280x720': {bar: [5, 3], portrait: [3, 6]},
    '1024x600': {bar: [5, 3], portrait: [3, 6]}, '720x720': {bar: [3, 3]}, '480x480': {bar: [3, 3]},
    '800x480': {bar: [4, 3], portrait: [3, 5.5]}, '480x800': {bar: [4, 3], portrait: [3, 5.5]}
  };

  // A layout's places from the backup on this panel's grid: {folder: {view:
  // {place, stored}}}, or null when the backup has none or does not tell its
  // grid. Places are cells: they stay where they are, the screensaver's keep
  // to the bottom rows, and a tile beside the screen (the layout window's
  // storage) stays beside it. `squeezed`: the folders this grid cannot hold.
  function layoutPlacesHere(layouts, key) {
    const places = layouts.places?.[key];
    if (!places || typeof places !== 'object') return null;
    const to = [Number(LAYOUTS[key].cols), Number(LAYOUTS[key].rows)];
    const sameScreen = Number(layouts.screen_width) === LAYOUTS.classic.screenW &&
      Number(layouts.screen_height) === LAYOUTS.classic.screenH;
    const from = sameScreen ? to
      : [layouts.grids?.[key], BACKUP_GRIDS[`${layouts.screen_width}x${layouts.screen_height}`]?.[key]]
        .find(grid => Array.isArray(grid) && grid.length === 2 && grid.every(value => Number(value) > 0));
    if (!from) return null;
    const moved = {}, squeezed = new Set();
    for (const [folder, views] of Object.entries(places)) {
      const here = moved[folder] = {};
      for (const [view, place] of Object.entries(views || {})) {
        if (!Array.isArray(place) || place.length !== 4) continue;
        const [col, row, w, h] = place.map(Number);
        if (sameScreen) {
          here[view] = {place, stored: false};
        } else if (col < 0 || row < 0 || col + w > from[0] || row + h > from[1]) {
          here[view] = {stored: true, place: [col + w > from[0] ? Math.max(to[0], col + to[0] - from[0]) : col,
                                              row + h > from[1] ? Math.max(to[1], row + to[1] - from[1]) : row, w, h]};
        } else {
          const at = Number(folder) === SCREENSAVER_FOLDER_ID ? row + to[1] - from[1] : row;
          here[view] = {place: [col, at, w, h], stored: false};
          if (at < 0 || col + w > to[0] || at + h > to[1]) squeezed.add(folder);
        }
      }
    }
    return {folders: moved, squeezed};
  }

  // One folder's places in a layout: {view here: place}. `tiles`: {key: its
  // view in the backup, view, type, must, classic: its classic place here}.
  // Without places in the backup the classic ones are the start, for the
  // layout the panel shows: its tiles would lie unseen in the storage.
  function importFolderPlaces(key, tiles, folder, squeezed, top) {
    const layout = LAYOUTS[key];
    const places = {};
    if (folder && !squeezed) {
      for (const tile of tiles) if (folder[tile.key]) places[tile.view] = folder[tile.key].place;
      return places;
    }
    const entries = tiles.map(tile => {
      const known = folder ? folder[tile.key] : tile.classic;
      const [col, row, span_w, span_h] = known?.place || [0, 0, 1, 1];
      return {type: tile.type, place: {col, row, span_w, span_h}, must: tile.must, stored: !known || known.stored};
    });
    const fitted = fitImportPlaces(entries, Number(layout.cols), Number(layout.rows), top);
    // The panel refuses a layout with a folder out of reach.
    if (entries.some((entry, index) => entry.must && !fitted[index])) return null;
    tiles.forEach((tile, index) => {
      const place = fitted[index];
      if (place) places[tile.view] = [place.col, place.row, place.span_w, place.span_h];
      else if (folder?.[tile.key]?.stored) places[tile.view] = folder[tile.key].place;
      else if (!entries[index].stored) importStored[key] = (importStored[key] || 0) + 1;
    });
    return places;
  }

  // Every layout of an export comes back with its tiles (user 2026-10-21: all
  // three together), on another screen fitted into its grid. The classic places
  // came with the tiles; the bar and upright places go to the imported tiles
  // (their new IDs) and the screensaver's (its slot keys, screensaver_places.h),
  // with the pages, the screensaver clock and where Settings is parked.
  // False when the panel refused a layout (its reason in the log).
  async function restoreImportLayouts(layouts, sourceToTarget, screensaverTiles) {
    if (!layouts || typeof layouts !== 'object') layouts = {};
    const shown = typeof ACTIVE_LAYOUT === 'string' ? ACTIVE_LAYOUT : '';
    const tiles = {};
    for (const target of new Set(importedSlots.map(slot => slot.target))) {
      tiles[target] = await fetchTilesForImport(target);
    }
    // A page whose folder did not come along leaves its slot free.
    const pages = Array.isArray(layouts.places?.pages)
      ? layouts.places.pages.map(id => (Number(id) > 0 ? sourceToTarget[Number(id)] ?? 0 : 0))
      : null;
    const parked = Array.isArray(layouts.settings_parked) ? layouts.settings_parked : [];
    // The Settings tile parked off Home keeps its places in the other
    // layouts (handleGetLayouts settings.tile), as the panel's parked tile.
    const parkedView = Number(layouts.parked_settings_view) || 0;
    let targetParkedView = 0;
    if (parkedView) {
      const res = await fetch('/api/layouts', {cache: 'no-store'}).catch(() => null);
      const data = res && res.ok ? await res.json().catch(() => null) : null;
      targetParkedView = Number(data?.settings?.tile?.view_id) || 0;
    }
    let ok = true;
    for (const [layoutIndex, key] of ['classic', 'bar', 'portrait'].entries()) {
      if (!LAYOUTS[key]?.available) continue;
      const request = {layout: key};
      if (typeof parked[layoutIndex] === 'boolean') request.settings_parked = parked[layoutIndex];
      const places = key !== 'classic' ? layoutPlacesHere(layouts, key) : null;
      const folders = {};
      if (key !== 'classic' && (places || key === shown)) {
        for (const target of Object.keys(tiles).map(Number)) {
          const slots = importedSlots.filter(slot => slot.target === target);
          const source = String(slots[0].source);
          const folder = places?.folders[source];
          if (!folder && key !== shown) continue;
          // Back is not shown below a head bar, a page's folder tile not on Home.
          const list = slots.map(slot => ({slot, tile: tiles[target]?.[slot.index]})).filter(({tile}) => tile?.view_id &&
            importTileType(tile) !== 8 && !(target === 0 && importTileType(tile) === 4 && places && pages &&
                                            pages.includes(Number(tile.navigate_target))));
          const found = importFolderPlaces(key, list.map(({slot, tile}) => ({
            key: String(slot.view), view: tile.view_id, type: importTileType(tile), must: [4, 7].includes(importTileType(tile)),
            classic: {place: [tile.col, tile.row, tile.span_w, tile.span_h].map(Number), stored: !!tile.layout_hidden}
          })), folder, !!places?.squeezed.has(source), 0);
          if (found && Object.keys(found).length) folders[target] = found;
        }
        // The screensaver's tiles keep their slots or got new ones. Without
        // places in the backup the panel shows them by their classic ones
        // (screensaver_places::find).
        const saver = String(SCREENSAVER_FOLDER_ID);
        const saverPlaces = places?.folders[saver];
        if (screensaverTiles && saverPlaces) {
          folders[saver] = importFolderPlaces(key, screensaverTiles.map(entry => ({
            key: String(entry.sourceIndex + 1), view: entry.targetIndex + 1, type: importTileType(entry.tile), must: false
          })), saverPlaces, !!places?.squeezed.has(saver), screensaverFirstRow(key, Number(LAYOUTS[key].rows)));
        }
        // A cell a shown tile took while Settings was parked stays that
        // tile's: the parked one's place there yields.
        const parkedPlace = places?.squeezed.has('0') ? null : places?.folders['0']?.[String(parkedView)]?.place;
        if (targetParkedView && Array.isArray(parkedPlace)) {
          const onScreen = p => p[0] >= 0 && p[1] >= 0 && p[0] + p[2] <= LAYOUTS[key].cols && p[1] + p[3] <= LAYOUTS[key].rows;
          const overlaps = p => p[0] < parkedPlace[0] + parkedPlace[2] && parkedPlace[0] < p[0] + p[2] &&
            p[1] < parkedPlace[1] + parkedPlace[3] && parkedPlace[1] < p[1] + p[3];
          const taken = onScreen(parkedPlace) && Object.values(folders[0] || {}).some(p => onScreen(p) && overlaps(p));
          if (!taken) (folders[0] = folders[0] || {})[targetParkedView] = parkedPlace;
        }
        if (Object.keys(folders).length) request.folders = folders;
      }
      // The pages belong to both bar layouts: the first one stores them.
      // Pages have no PIN (an export carries none).
      if (key === 'bar' && pages && places) {
        request.pages = pages;
        request.unlock = true;
      }
      // The screensaver clock of every layout, the classic one too: its config
      // carries only the place in the layout the panel showed.
      const clock = layouts.clock?.[key];
      if (Array.isArray(clock) && clock.length === 4) request.clock = clock;
      if (Object.keys(request).length === 1) continue;
      const res = await fetch('/api/layouts', {method: 'POST', headers: {'Content-Type': 'application/json'},
        body: JSON.stringify(request)}).catch(() => null);
      const data = res ? await res.json().catch(() => ({})) : {};
      importStep();
      if (res && res.ok && data.success) continue;
      console.error('Import layout ' + key + ' not restored:', data.error || (res ? 'HTTP ' + res.status : 'no answer'));
      ok = false;
    }
    return ok;
  }

  // The screensaver's tiles with their classic storage: a tile made in a bar
  // layout without room in the classic one has only a placeholder place there,
  // under another tile. New backups mark it, older ones name it only in the
  // layouts' places (classic_parked, keyed by slot + 1).
  function screensaverTilesWithStorage(tiles, layouts, sameScreen) {
    const parked = layouts?.places?.classic_parked?.[String(SCREENSAVER_FOLDER_ID)] || {};
    return tiles.map((tile, index) => {
      const spot = parked[String(index + 1)];
      if (!tile || !(tile.layout_hidden || spot)) return tile;
      const marked = {...tile, layout_hidden: true};
      if (sameScreen && Array.isArray(spot) && spot.length === 4) marked.layout_spot = spot;
      return marked;
    });
  }

  function prepareScreensaverTilesForImport(sourceTiles, sourceLayout) {
    const tileCount = TILES_PER_GRID;
    const sourceCols = Number(sourceLayout?.grid_cols || 0);
    const sourceRows = Number(sourceLayout?.grid_rows || 0);
    const sameLayout = sourceCols === GRID_COLS && sourceRows === GRID_ROWS;
    const sourceEntries = (Array.isArray(sourceTiles) ? sourceTiles : [])
      .map((tile, index) => ({ tile: tile || {}, sourceIndex: index }))
      .filter(entry => Number(entry.tile.type || 0) !== 0);

    if (sameLayout) {
      // A tile that finds its place taken goes to the classic storage: the
      // panel would refuse it, and an import never stops halfway for it.
      const size = value => (Number(value) >= 0.5 ? Number(value) : 1);
      const shown = [];
      return sourceEntries.slice(0, tileCount).map(entry => {
        let tile = entry.tile;
        if (!tile.layout_hidden) {
          const place = {col: Number(tile.col || 0), row: Number(tile.row || 0), w: size(tile.span_w), h: size(tile.span_h)};
          const taken = shown.some(other => place.col < other.col + other.w && other.col < place.col + place.w &&
            place.row < other.row + other.h && other.row < place.row + place.h);
          if (taken) tile = {...tile, layout_hidden: true};
          else shown.push(place);
        }
        return {targetIndex: entry.sourceIndex, sourceIndex: entry.sourceIndex, tile};
      });
    }

    // An import between 7xN and 4xN keeps the relative arrangement of the two
    // bottom rows and packs it into the target grid.
    const firstTargetRow = Math.max(0, GRID_ROWS - 2);
    const firstSourceRow = sourceRows > 1 ? sourceRows - 2 : 0;
    const occupied = Array.from({ length: GRID_ROWS * 2 }, () => Array(GRID_COLS * 2).fill(false));
    const prepared = [];
    for (const entry of sourceEntries) {
      if (prepared.length >= tileCount) {
        throw new TileImportError('Screensaver grid does not fit', 'conflict', entry.tile, t('importScreensaver'));
      }
      const tile = entry.tile;
      const mediaTile = Number(tile.type) === MEDIA_TILE_TYPE;
      const half = value => Math.round(Number(value || 1) * 2) / 2;
      let spanW = Math.max(1, half(tile.span_w));
      let spanH = Math.max(supportsHalfSize(tile.type) ? 0.5 : 1, half(tile.span_h));
      if (mediaTile) {
        spanW = Math.max(MEDIA_TILE_MIN_SPAN, spanW);
        spanH = Math.max(MEDIA_TILE_MIN_SPAN_H, spanH);
      }
      spanW = Math.min(spanW, GRID_COLS, mediaTile ? MEDIA_TILE_MAX_SPAN : GRID_COLS);
      spanH = Math.min(spanH, 2, mediaTile ? MEDIA_TILE_MAX_SPAN : 2);

      const sourceSpanW = Math.max(1, half(tile.span_w));
      const sourceColRange = Math.max(0, sourceCols - sourceSpanW);
      const targetColRange = Math.max(0, GRID_COLS - spanW);
      const relativeCol = sourceColRange > 0
        ? Math.max(0, Math.min(1, Number(tile.col || 0) / sourceColRange))
        : 0;
      const desiredCol = Math.round(relativeCol * targetColRange);
      const sourceRowOffset = Math.max(0, Math.min(1, Number(tile.row || 0) - firstSourceRow));
      const desiredRow = Math.min(GRID_ROWS - spanH, firstTargetRow + sourceRowOffset);

      let best = null;
      for (let row = firstTargetRow; !tile.layout_hidden && row <= GRID_ROWS - spanH; row += 0.5) {
        for (let col = 0; col <= GRID_COLS - spanW; col += 0.5) {
          let free = true;
          for (let y = row * 2; y < (row + spanH) * 2 && free; y++) {
            for (let x = col * 2; x < (col + spanW) * 2; x++) {
              if (occupied[y][x]) { free = false; break; }
            }
          }
          if (!free) continue;
          const score = Math.abs(row - desiredRow) * (GRID_COLS + 1) + Math.abs(col - desiredCol);
          if (!best || score < best.score) best = { row, col, score };
        }
      }
      // No room here, or none where it came from: the classic storage, with a
      // placeholder place. One tile too many never refuses the whole import.
      if (!best) {
        prepared.push({
          targetIndex: prepared.length,
          sourceIndex: entry.sourceIndex,
          tile: {...tile, layout_hidden: true, layout_spot: undefined, col: 0, row: firstTargetRow,
                 span_w: mediaTile ? MEDIA_TILE_MIN_SPAN : 1, span_h: mediaTile ? MEDIA_TILE_MIN_SPAN : 1}
        });
        continue;
      }
      for (let y = best.row * 2; y < (best.row + spanH) * 2; y++) {
        for (let x = best.col * 2; x < (best.col + spanW) * 2; x++) occupied[y][x] = true;
      }
      prepared.push({
        targetIndex: prepared.length,
        sourceIndex: entry.sourceIndex,
        tile: { ...tile, col: best.col, row: best.row, span_w: spanW, span_h: spanH }
      });
    }
    return prepared;
  }

  // The screensaver grid as the import writes it, checked before anything
  // is written like the Home and folder grids.
  function planScreensaverImport(sourceTiles, sourceLayout) {
    const preparedTiles = prepareScreensaverTilesForImport(sourceTiles, sourceLayout);
    const supportedTypes = new Set([1, 2, 5, 14, 20, 21, 22, 23, MEDIA_TILE_TYPE]);
    for (const entry of preparedTiles) {
      if (!supportedTypes.has(Number(entry.tile.type || 0))) {
        throw new TileImportError('Unsupported screensaver tile type', 'conflict', entry.tile, t('importScreensaver'));
      }
    }
    return preparedTiles;
  }

  async function replaceScreensaverGridForImport(preparedTiles, currentTiles) {
    const folderId = SCREENSAVER_FOLDER_ID;
    const tileCount = TILES_PER_GRID;
    const post = async (index, tile) => {
      try {
        await postTile(folderId, index, tile);
      } catch (e) {
        throw new TileImportError(e.message, 'stopped', tile, t('importScreensaver'));
      }
    };

    // Remove the existing tiles first so the imported positions do not fail on
    // temporary overlaps with the old grid.
    for (let i = 0; i < tileCount; i++) {
      if (Number(currentTiles[i]?.type || 0) !== 0) {
        await post(i, buildEmptyImportTile(i));
      }
    }

    for (const entry of preparedTiles) {
      await post(entry.targetIndex, entry.tile);
    }
  }

  async function importScreensaverConfig(config) {
    const res = await fetch('/api/screensaver', {
      method: 'POST',
      headers: { 'Content-Type': 'application/json' },
      body: JSON.stringify(config)
    });
    const data = await res.json().catch(() => ({}));
    if (!res.ok || !data.success) {
      throw new Error(data.error || 'Screensaver config import failed');
    }
  }

  // The import's last line; with tiles that found no room on the shown layout
  // it says how many lie in the storage, in the layout window's words.
  function importDoneText() {
    const count = importStored[typeof ACTIVE_LAYOUT === 'string' ? ACTIVE_LAYOUT : 'classic'] || 0;
    if (!count) return t('importComplete');
    const words = count === 1 ? t('layoutParkedTile') : t('layoutParkedTiles').replace('{n}', count);
    return t('importComplete') + ' · ' + words.replace(/\*\*/g, '');
  }

  async function importTilesPayload(payload) {
    try {
      if (!payload || typeof payload !== 'object') {
        showNotification(t('importInvalidJson'), false);
        setImportProgress(t('importInvalidJson'), 'idle', 'error');
        return;
      }
      const grids = (payload.grids && typeof payload.grids === 'object') ? payload.grids : {};
      if (!Object.keys(grids).length) {
        if (Array.isArray(payload.tab0)) grids['0'] = payload.tab0;
        if (Array.isArray(payload.tab1)) grids['1'] = payload.tab1;
        if (Array.isArray(payload.tab2)) grids['2'] = payload.tab2;
      }
      if (!Object.keys(grids).length) {
        showNotification(t('importInvalidJson'), false);
        setImportProgress(t('importInvalidJson'), 'idle', 'error');
        return;
      }

      // Tiles from the classic storage go back into it, with their spot
      // beside the screen when the export came from the same screen.
      const layoutsBlock = payload.layouts && typeof payload.layouts === 'object' ? payload.layouts : null;
      const sameScreen = !!layoutsBlock && Number(layoutsBlock.screen_width) === LAYOUTS.classic.screenW &&
        Number(layoutsBlock.screen_height) === LAYOUTS.classic.screenH;
      const storageSpots = sameScreen ? layoutsBlock.places?.classic_parked || {} : {};
      for (const [folder, tiles] of Object.entries(grids)) {
        if (!Array.isArray(tiles)) continue;
        for (const tile of tiles) {
          const spot = tile && tile.layout_hidden ? storageSpots[folder]?.[String(tile.view_id)] : null;
          if (Array.isArray(spot) && spot.length === 4) tile.layout_spot = spot;
        }
      }

      const sourceFolders = Array.isArray(payload.folders) ? payload.folders : [{ id: 0, parent_id: 0, name: 'Home', icon_name: '' }];
      const folderName = folderId => {
        const folder = sourceFolders.find(entry => Number(entry && entry.id) === Number(folderId));
        return String(folder?.name || '') || String(folderId);
      };
      const sourceFolderIds = sourceFolders
        .map(folder => parseInt(folder && folder.id, 10))
        .filter(folderId => !isNaN(folderId) && folderId !== 0 && Array.isArray(grids[String(folderId)]));
      // Versions 1 and 2 had no screensaver block and stay importable
      // unchanged. Alternative flat field names are accepted as well, in case an
      // intermediate state of this export function was used.
      const screensaverBlock = payload.screensaver && typeof payload.screensaver === 'object'
        ? payload.screensaver
        : null;
      const screensaverConfig = screensaverBlock?.config || payload.screensaver_config;
      const screensaverSource = screensaverBlock?.grid || payload.screensaver_grid;
      const screensaverGrid = Array.isArray(screensaverSource)
        ? screensaverTilesWithStorage(screensaverSource, layoutsBlock, sameScreen) : screensaverSource;

      // The Settings tile follows the export (issue #70): hidden there is
      // hidden here, shown there comes back at its exported place. Exports
      // without the flag tell it by their Home grid; a Settings tile in the
      // grid always means shown.
      const homeSource = Array.isArray(grids['0']) ? grids['0'] : null;
      const sourceSettings = homeSource ? homeSource.find(tile => importTileType(tile) === 7) || null : null;
      const exportedSettings = payload.settings_tile && typeof payload.settings_tile === 'object'
        ? payload.settings_tile : null;
      const settingsHidden = !!homeSource && !sourceSettings;
      const parkedSettings = settingsHidden && exportedSettings?.hidden === true ? exportedSettings : null;

      // The whole layout is checked before anything is written: Home with
      // the Settings tile where the export has it, every folder against the
      // Back tile a new folder gets (Home replaces every folder), and the
      // screensaver grid. A tile that does not fit stops the import here.
      // An export from another grid is fitted into this one instead.
      const fit = importNeedsFit(grids, screensaverBlock?.source_layout);
      let homeTiles = homeSource ? await fetchTilesForImport(0) : null;
      const targetSettings = homeTiles ? homeTiles.find(tile => importTileType(tile) === 7) || null : null;
      const homePlan = homeSource
        ? planImportGrid(homeSource, 7, settingsHidden ? null : (targetSettings || { type: 7 }), tabByFolder[0] || '', fit)
        : null;
      if (homePlan?.conflict) throw new TileImportError('Import layout conflict', 'conflict', homePlan.conflict, folderName(0));
      // The steps: Home's old tiles cleared and its new ones written, every
      // folder's tiles (a new folder has only its Back tile), the screensaver's
      // old and new tiles, and one per layout restored at the end.
      let steps = 3;
      importStored = {classic: homePlan?.stored || 0};
      if (homePlan) {
        steps += homePlan.tiles.length + (homePlan.system ? 1 : 0) +
          homeTiles.filter(tile => ![0, 7].includes(importTileType(tile))).length;
      }
      for (const folderId of sourceFolderIds) {
        const plan = planImportGrid(grids[String(folderId)], 8, NEW_FOLDER_BACK_TILE, '', fit);
        if (plan.conflict) throw new TileImportError('Import layout conflict', 'conflict', plan.conflict, folderName(folderId));
        importStored.classic += plan.stored || 0;
        steps += plan.tiles.length + (plan.system ? 1 : 0);
      }
      const screensaverTiles = Array.isArray(screensaverGrid)
        ? planScreensaverImport(screensaverGrid, screensaverBlock?.source_layout || null)
        : null;
      const screensaverCurrent = screensaverTiles ? await fetchTilesForImport(SCREENSAVER_FOLDER_ID) : [];
      if (screensaverTiles) {
        steps += screensaverTiles.length + screensaverCurrent.filter(tile => Number(tile?.type || 0) !== 0).length;
      }

      showNotification(t('importRunning'));
      importProgress = {done: 0, total: steps};
      showImportStep();
      importedSlots = [];

      const sourceToTarget = { 0: 0 };
      if (homePlan) {
        // Hiding first frees the Settings tile's cell for the imported tiles;
        // a hidden one takes the exported parked tile.
        if (settingsHidden && (targetSettings || parkedSettings)) {
          await setSettingsTileHiddenForImport(true, parkedSettings, null, folderName(0));
          if (targetSettings) homeTiles = await fetchTilesForImport(0);
        }
        await applyImportGrid(0, homeTiles, homePlan, 7, folderName(0), sourceToTarget, 0);
        if (!settingsHidden && !targetSettings) {
          await setSettingsTileHiddenForImport(
            false, homePlan.system, { col: homePlan.system.col, row: homePlan.system.row }, folderName(0));
          const index = (await fetchTilesForImport(0)).findIndex(tile => importTileType(tile) === 7);
          if (index >= 0 && Number(homePlan.system.view_id) > 0) {
            importedSlots.push({source: 0, view: Number(homePlan.system.view_id), target: 0, index});
          }
        }
      }

      // A folder tile names the folder the server created for it; exports
      // without folder targets match folders by name and icon.
      let targetFolders = await fetchFoldersForImport();
      updateFolderImportMap(sourceFolders, targetFolders, sourceToTarget);

      const pendingFolderIds = sourceFolderIds.slice();
      let progressed = true;
      while (pendingFolderIds.length && progressed) {
        progressed = false;
        for (let i = 0; i < pendingFolderIds.length; ) {
          const sourceFolderId = pendingFolderIds[i];
          const targetFolderId = sourceToTarget[sourceFolderId];
          if (targetFolderId === undefined) {
            i++;
            continue;
          }
          await replaceFolderGridForImport(
            targetFolderId, grids[String(sourceFolderId)], 8, folderName(sourceFolderId), sourceToTarget,
            sourceFolderId, fit);
          pendingFolderIds.splice(i, 1);
          progressed = true;
          targetFolders = await fetchFoldersForImport();
          updateFolderImportMap(sourceFolders, targetFolders, sourceToTarget);
        }
      }
      // A folder no folder tile of the export leads to cannot be reached on
      // the device either; it stays out instead of failing the import.
      if (pendingFolderIds.length) {
        console.warn('Import skipped unreachable folders:', pendingFolderIds);
      }

      if (screensaverConfig && typeof screensaverConfig === 'object') {
        await importScreensaverConfig(screensaverConfig);
      }
      if (screensaverTiles) {
        await replaceScreensaverGridForImport(screensaverTiles, screensaverCurrent);
      }
      // The other layouts last: they carry the screensaver's places too.
      if (!await restoreImportLayouts(payload.layouts, sourceToTarget, screensaverTiles)) {
        throw new Error('Import layouts not restored');
      }

      try { localStorage.removeItem('tileDrafts'); } catch (e) {}
      importProgress = null;
      const done = importDoneText();
      setImportProgress(done, 'done', 'success');
      showNotification(done);
      // Time to read that tiles are waiting in the storage.
      setTimeout(() => location.reload(), done === t('importComplete') ? 600 : 5000);
    } catch (e) {
      console.error('Tile import failed:', e);
      importProgress = null;
      let message = t('importFailed');
      if (e instanceof TileImportError) {
        message = t(e.kind === 'conflict' ? 'importConflict' : 'importStopped')
          .replace('{tile}', importTileName(e.tile)).replace('{folder}', e.folderName);
      }
      showNotification(message, false);
      setImportProgress(message, 'idle', 'error');
    }
  }

  async function postTile(folderId, index, tile, sourceToTarget = null) {
    const fd = new FormData();
    const type = Number(tile.type);
    let safeType = isNaN(type) ? 0 : type;
    if (safeType === 4 && tile.navigate_kind !== undefined && tile.navigate_kind !== null) {
      const kind = Number(tile.navigate_kind);
      if (kind === 1) safeType = 7;
      else if (kind === 2) safeType = 8;
    }
    fd.append('folder', folderId);
    fd.append('index', index);
    fd.append('type', safeType);
    // An import replaces the grid on purpose (it asked before).
    if (safeType === 0) fd.append('delete_folder', '1');
    // The export's places are the classic layout's (tile_layouts.h); a tile
    // from its storage has none there, only its spot beside the screen.
    fd.append('layout', 'classic');
    if (tile.layout_hidden) {
      fd.append('layout_hidden', '1');
      if (Array.isArray(tile.layout_spot)) fd.append('layout_spot', tile.layout_spot.join(','));
    }
    fd.append('title', tile.title || '');
    fd.append('icon_name', tile.icon_name || '');
    if (tile.icon_disc !== undefined && tile.icon_disc !== null) {
      fd.append('icon_disc', tile.icon_disc);
    }
    if (tile.icon_glow !== undefined && tile.icon_glow !== null) {
      fd.append('icon_glow', ['0', 'false'].includes(String(tile.icon_glow)) ? '0' : '1');
    }
    const parsedBgColor = parseBgColorValue(tile.bg_color);
    if (parsedBgColor !== 0 || (typeof tile.bg_color === 'string' && tile.bg_color.trim().startsWith('#'))) {
      fd.append('bg_color', parsedBgColor);
    } else {
      fd.append('bg_color_default', '1');
    }
    const layout = normalizeTileLayout({ ...tile, type: safeType }, index, tabByFolder[folderId] || '', true);
    fd.append('col', layout.col);
    fd.append('row', layout.row);
    fd.append('span_w', layout.span_w);
    fd.append('span_h', layout.span_h);
    if (tile.background_opacity !== undefined && tile.background_opacity !== null) {
      fd.append('background_opacity', tile.background_opacity);
    }
    // Per-tile icon colors (Sensor family, Binary sensor, Energy); older
    // exports without the field import without icon colors.
    if (typeof tile.icon_colors === 'string') fd.append('icon_colors', tile.icon_colors);
    // Per-tile screensaver look; the server reads it on the screensaver grid
    // only, and older exports without it import the defaults.
    for (const key of ['ss_opacity', 'ss_fill', 'ss_icon', 'ss_card_color', 'ss_text_color']) {
      if (tile[key] !== undefined && tile[key] !== null) fd.append(key, tile[key]);
    }

    if ([21, 22, 23].includes(safeType)) fd.append('sensor_value_font', tile.sensor_value_font ?? 2);
    if (safeType === 1) {
      fd.append('sensor_entity', tile.sensor_entity || '');
      fd.append('sensor_unit', tile.sensor_unit || '');
      const dec = tile.sensor_decimals;
      if (dec !== undefined && dec !== null && Number(dec) >= 0) {
        fd.append('sensor_decimals', dec);
      }
      if (tile.sensor_value_font !== undefined && tile.sensor_value_font !== null) {
        fd.append('sensor_value_font', tile.sensor_value_font);
      }
      const displayMode = (tile.sensor_display_mode !== undefined) ? tile.sensor_display_mode : (tile.sensor_gauge ? 1 : 0);
      fd.append('sensor_display_mode', String(displayMode));
      if (tile.sensor_gauge_min !== undefined && tile.sensor_gauge_min !== null && String(tile.sensor_gauge_min).length > 0) {
        fd.append('sensor_gauge_min', tile.sensor_gauge_min);
      }
      if (tile.sensor_gauge_max !== undefined && tile.sensor_gauge_max !== null && String(tile.sensor_gauge_max).length > 0) {
        fd.append('sensor_gauge_max', tile.sensor_gauge_max);
      }
      if (tile.sensor_gauge_arc !== undefined && tile.sensor_gauge_arc !== null && String(tile.sensor_gauge_arc).length > 0) {
        fd.append('sensor_gauge_arc', tile.sensor_gauge_arc);
      }
      if (tile.sensor_gauge_size !== undefined && tile.sensor_gauge_size !== null && String(tile.sensor_gauge_size).length > 0) {
        fd.append('sensor_gauge_size', tile.sensor_gauge_size);
      }
      if (tile.sensor_gauge_y_offset !== undefined && tile.sensor_gauge_y_offset !== null && String(tile.sensor_gauge_y_offset).length > 0) {
        fd.append('sensor_gauge_y_offset', tile.sensor_gauge_y_offset);
      }
      if (tile.sensor_value_y_offset !== undefined && tile.sensor_value_y_offset !== null && String(tile.sensor_value_y_offset).length > 0) {
        fd.append('sensor_value_y_offset', tile.sensor_value_y_offset);
      }
      if (tile.sensor_graph_height !== undefined && tile.sensor_graph_height !== null && String(tile.sensor_graph_height).length > 0) {
        fd.append('sensor_graph_height', tile.sensor_graph_height);
      }
      if (tile.popup_open_mode !== undefined && tile.popup_open_mode !== null) {
        fd.append('popup_open_mode', tile.popup_open_mode);
      }
    } else if (safeType >= 21 && safeType <= 23) {
      const kind = ['number', 'select', 'datetime'][safeType - 21];
      fd.append(kind + '_entity', tile.sensor_entity || tile[kind + '_entity'] || '');
      fd.append('popup_open_mode', tile.popup_open_mode ?? 1);
    } else if (safeType === 20) {
      fd.append('sensor_value_font', tile.sensor_value_font ?? 0);
      fd.append(
        'binary_sensor_entity',
        tile.sensor_entity || tile.binary_sensor_entity || '');
      if (tile.popup_open_mode !== undefined &&
          tile.popup_open_mode !== null) {
        fd.append('popup_open_mode', tile.popup_open_mode);
      }
    } else if (safeType === 2) {
      fd.append('scene_alias', tile.scene_alias || '');
    } else if (safeType === 4) {
      const rawTarget = Number(tile.navigate_target);
      let target = 0;
      if (!isNaN(rawTarget) && rawTarget > 0) {
        if (sourceToTarget && sourceToTarget[rawTarget] !== undefined) {
          target = sourceToTarget[rawTarget];
        }
      }
      fd.append('navigate_target', target);
    } else if (safeType === 5) {
      fd.append('switch_entity', tile.sensor_entity || '');
      const style = (tile.switch_style !== undefined && tile.switch_style !== null)
        ? tile.switch_style
        : (tile.sensor_decimals === 1 ? 1 : 0);
      fd.append('switch_style', style);
      // The bar upright (bar_orientation.h); older exports have none.
      fd.append('bar_orientation', Number(tile.bar_orientation) === 1 ? '1' : '0');
      fd.append('sensor_value_font', tile.sensor_value_font ?? 0);
      if (tile.popup_open_mode !== undefined && tile.popup_open_mode !== null) {
        fd.append('popup_open_mode', tile.popup_open_mode);
      }
    } else if (safeType === 8) {
      fd.append('tile_border', Number(tile.sensor_display_mode) === 1 ? '0' : '1');
    } else if (safeType === 10) {
      fd.append('text_value', tile.text_value || tile.scene_alias || tile.key_macro || '');
      fd.append('text_value_font', tile.text_value_font || tile.sensor_value_font || '0');
      fd.append('text_options', (tile.sensor_gauge_max !== undefined && tile.sensor_gauge_max !== null) ? tile.sensor_gauge_max : 100);
      fd.append('tile_border', Number(tile.sensor_display_mode) === 1 ? '0' : '1');
    } else if (safeType === 9) {
      fd.append('tile_border', Number(tile.sensor_display_mode) === 1 ? '0' : '1');
      fd.append('clock_show_time', ((Number(tile.sensor_decimals || 1) & 1) !== 0) ? '1' : '0');
      fd.append('clock_show_date', ((Number(tile.sensor_decimals || 1) & 2) !== 0) ? '1' : '0');
      fd.append('key_code', tile.key_code || 40);
      fd.append('key_modifier', tile.key_modifier || 20);
      fd.append('clock_time_format', (tile.sensor_gauge_min !== undefined && tile.sensor_gauge_min !== null) ? tile.sensor_gauge_min : 0);
      fd.append('clock_date_format', (tile.sensor_gauge_max !== undefined && tile.sensor_gauge_max !== null) ? tile.sensor_gauge_max : 0);
    } else if (safeType === 30) {
      // The Timer's preset length in seconds (types/timer/web_handler.cpp).
      fd.append('timer_length', Number(tile.sensor_gauge_min) > 0 ? String(Math.floor(Number(tile.sensor_gauge_min))) : '0');
    } else if (safeType === 12) {
      fd.append('weather_entity', tile.sensor_entity || tile.weather_entity || '');
      fd.append('weather_temperature_sensor', tile.weather_temperature_sensor || '');
      fd.append('weather_humidity_sensor', tile.weather_humidity_sensor || '');
      fd.append('weather_colored_icons', Number(tile.sensor_display_mode) === 1 ? '0' : '1');
      fd.append('weather_forecast', Number(tile.sensor_decimals) === 1 ? 'hours' : 'days');
      if (tile.popup_open_mode !== undefined && tile.popup_open_mode !== null) {
        fd.append('popup_open_mode', tile.popup_open_mode);
      }
    } else if (safeType === 14) {
      fd.append('energy_entity', tile.sensor_entity || tile.energy_entity || '');
      fd.append('sensor_unit', tile.sensor_unit || '');
      const dec = tile.sensor_decimals;
      fd.append('sensor_decimals', (dec !== undefined && dec !== null && Number(dec) >= 0) ? dec : '1');
      if (tile.sensor_value_font !== undefined && tile.sensor_value_font !== null) {
        fd.append('sensor_value_font', tile.sensor_value_font);
      }
      if (tile.popup_open_mode !== undefined && tile.popup_open_mode !== null) {
        fd.append('popup_open_mode', tile.popup_open_mode);
      }
      if (tile.sensor_value_y_offset !== undefined && tile.sensor_value_y_offset !== null && String(tile.sensor_value_y_offset).length > 0) {
        fd.append('sensor_value_y_offset', tile.sensor_value_y_offset);
      }
      // The bars below the header (2), also on the screensaver.
      fd.append('sensor_display_mode', Number(tile.sensor_display_mode) === 2 ? '2' : '0');
    } else if (safeType === 28) {
      fd.append('flow_entities', powerFlowRecordToSend(tile.flow_entities));
      const bits = Number(tile.key_code) || 0;
      for (const [name, bit] of POWER_FLOW_OPTIONS) fd.append(name, (bits & bit) ? '1' : '0');
    } else if (safeType === MEDIA_TILE_TYPE) {
      fd.append('media_entity', tile.sensor_entity || tile.media_entity || '');
      fd.append('media_layout', Number(tile.sensor_display_mode) === 1 ? '1' : '0');
      const mediaBits = Number(tile.key_code) || 0;
      fd.append('media_volume', (mediaBits & 1) ? '1' : '0');
      fd.append('media_more', (mediaBits & 2) ? '1' : '0');
    } else if (safeType === 17) {
      fd.append('climate_entity', tile.sensor_entity || tile.climate_entity || '');
      // What its header shows (types/climate/web_handler.cpp).
      fd.append('climate_view', Number(tile.sensor_display_mode) === 1 ? '1' : '0');
      fd.append(
        'climate_slots_packed',
        (tile.sensor_gauge_min !== undefined &&
         tile.sensor_gauge_min !== null)
          ? tile.sensor_gauge_min : 0);
      fd.append(
        'climate_layouts_packed',
        getClimateLayoutPayload(tile.sensor_gauge_max));
      fd.append(
        'climate_geometry',
        tile.climate_geometry || tile.scene_alias || '');
      if (tile.popup_open_mode !== undefined && tile.popup_open_mode !== null) {
        fd.append('popup_open_mode', tile.popup_open_mode);
      }
    } else if (safeType === 19) {
      fd.append('cover_entity', tile.sensor_entity || tile.cover_entity || '');
      fd.append('sensor_value_font', tile.sensor_value_font ?? 0);
      if (tile.popup_open_mode !== undefined && tile.popup_open_mode !== null) {
        fd.append('popup_open_mode', tile.popup_open_mode);
      }
    } else if (safeType === 27) {
      // The calendars, view and first day of the week (types/calendar/web.cpp).
      const calendars = calendarEntitiesOf(tile.sensor_entity || tile.calendar_entities || '');
      CALENDAR_FIELDS.forEach((field, i) => fd.append(field, calendars[i] || ''));
      fd.append('calendar_view', String(Number(tile.sensor_display_mode) || 0));
      fd.append('calendar_week_start', String(tile.sensor_decimals ?? 255));
      if (tile.popup_open_mode !== undefined && tile.popup_open_mode !== null) {
        fd.append('popup_open_mode', tile.popup_open_mode);
      }
    } else if (safeType === 24 || safeType === 25 || safeType === 26 || safeType === 29) {
      const kind = devicePreviewKind(safeType);
      fd.append(kind + '_entity', tile.sensor_entity || tile[kind + '_entity'] || '');
      fd.append('sensor_value_font', tile.sensor_value_font ?? 0);
      if (safeType === 26) fd.append('bar_orientation', Number(tile.bar_orientation) === 1 ? '1' : '0');
      if (safeType === 29) {
        fd.append('vacuum_layout', Number(tile.sensor_display_mode) === 1 ? '1' : '0');
        fd.append('vacuum_map', tile.vacuum_map || '');
        fd.append('vacuum_every', String(Math.max(3, Math.min(60, Number(tile.image_slideshow_sec) || 5))));
      }
      if (tile.popup_open_mode !== undefined && tile.popup_open_mode !== null) {
        fd.append('popup_open_mode', tile.popup_open_mode);
      }
    } else if (safeType === 18) {
      fd.append('camera_entity', tile.sensor_entity || tile.camera_entity || '');
      fd.append('camera_entries', tile.camera_entries || '');
      const picture = cameraPictureOptionsOf(tile);
      fd.append('camera_shows', picture.shows);
      fd.append('camera_display', cameraDisplay(picture));
      fd.append('camera_fit', picture.fit);
      fd.append('camera_every', String(picture.every));
      fd.append('camera_transparency', String(picture.transparency));
      fd.append('camera_head', picture.head);
      fd.append('camera_tap', picture.tap);
      fd.append('camera_large', picture.large);
      fd.append('camera_large_every', String(picture.largeEvery));
    } else if (safeType === 16) {
      fd.append('animation_file', tile.animation_file || tile.scene_alias || '');
      fd.append('animation_fps', tile.animation_fps || tile.image_slideshow_sec || '10');
      fd.append('animation_fit',
        (tile.animation_fit !== undefined && tile.animation_fit !== null)
          ? tile.animation_fit
          : (tile.sensor_display_mode || '0'));
      fd.append('animation_zoom',
        (tile.animation_zoom !== undefined && tile.animation_zoom !== null)
          ? tile.animation_zoom
          : (tile.sensor_gauge_max || '100'));
    }

    const res = await fetch('/api/tiles', { method: 'POST', body: fd });
    const data = await res.json().catch(() => ({}));
    if (!data.success) {
      // The server's English reason stays in the log (importTilesPayload);
      // the page names the tile and folder in the user's language.
      throw new Error('Tile save failed: ' + (data.error || ('HTTP ' + res.status)));
    }
    importStep();
    return data;
  }
