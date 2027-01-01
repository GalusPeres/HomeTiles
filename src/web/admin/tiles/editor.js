
  // Every pick in the editor (a tile, the parked Settings tile, a free page
  // field): a tab switch that waited for its grid keeps one made meanwhile.
  let tileSelectionSeq = 0;
  // Each tab's pick (user 2026-10-22: an empty cell or a page field jumped
  // to the top left tile on the way back): {kind: 'tile', index}, an empty
  // cell {kind: 'empty', index, spot}, {kind: 'page', slot} or
  // {kind: 'settings'}. The way back and the refreshes show it again.
  const tileSelectionByTab = {};

  function selectTile(index, tab) {
    ++tileSelectionSeq;
    // Another tile starts at the top, its entity and title scroll with the rest.
    const picked = tileSelectionByTab[tab];
    const samePick = !!picked && ['tile', 'empty'].includes(picked.kind) && picked.index === index;
    clearPageFieldMark();
    if (currentTileTab &&
        typeof parkClimateMiniEditor === 'function') {
      parkClimateMiniEditor(currentTileTab);
    }
    currentTileIndex = index;
    currentTileTab = tab;
    // A new tile keeps the spot it was picked at (see layoutTiles).
    newTileSpot = Number(getTilesData(tab)?.[index]?.type || 0) === 0
      ? { tab, index, layout: getTileElementLayout(tab, index) }
      : null;
    tileSelectionByTab[tab] = newTileSpot ? {kind: 'empty', index, spot: newTileSpot.layout} : {kind: 'tile', index};
    document.getElementById('settingsHiddenTile')?.classList.remove('active');
    persistSelectedTileState();
    document.querySelectorAll(
      '#tab-tiles-' + tab + ' .tile-grid > .tile')
      .forEach(t => delete t.dataset.selected);
    document.querySelectorAll(
      '.tile-grid > .tile, .screensaver-tile-grid > .tile')
      .forEach(t =>
        t.classList.remove(
          'active', 'drop-target', 'dragging'));
    const tileId = tab + '-tile-' + index;
    const selectedTile = document.getElementById(tileId);
    if (selectedTile) {
      selectedTile.dataset.selected = '1';
      selectedTile.classList.add('active');
    }
    const settingsId = tab + 'Settings';
    const settingsPanel = document.getElementById(settingsId);
    if (settingsPanel) {
      if (isScreensaverTileTab(tab)) {
        screensaverSelected = { kind: 'tile', index };
        document.getElementById('screensaverBackgroundSettings')?.classList.add('hidden');
        document.getElementById('screensaverClockSettings')?.classList.add('hidden');
        document.getElementById('screensaverGrid')?.classList.remove('selected-background');
        document.getElementById('screensaverClock')?.classList.remove('selected-clock');
      }
      const tileSpecific = settingsPanel.querySelector('.tile-specific-settings');
      if (tileSpecific) {
        tileSpecific.classList.remove('hidden');
        const settingsBody = tileSpecific.querySelector('.tile-settings-body');
        if (settingsBody && !samePick) settingsBody.scrollTop = 0;
      }
      setSettingsPane(tab, 'tile');
    }
    // Bind the live handlers right away. This used to happen only after the
    // asynchronous GET of the tile data, and until then size, position and style
    // visibly did not react in the screensaver preview.
    setupLivePreview(tab);
    loadTileData(index, tab);
  }

  function selectHiddenSettingsTile() {
    const hiddenTile = document.getElementById('settingsHiddenTile');
    if (!hiddenTile || hiddenTile.dataset.hidden !== '1') return;
    ++tileSelectionSeq;
    tileSelectionByTab.folder0 = {kind: 'settings'};
    clearPageFieldMark();
    if (currentTileTab && typeof parkClimateMiniEditor === 'function') {
      parkClimateMiniEditor(currentTileTab);
    }
    currentTileIndex = -2;
    currentTileTab = 'folder0';
    document.querySelectorAll('.tile-grid > .tile').forEach(tile => {
      tile.classList.remove('active');
      delete tile.dataset.selected;
    });
    hiddenTile.classList.add('active');
    const panel = document.getElementById('folder0Settings');
    const specific = panel?.querySelector('.tile-specific-settings');
    if (specific) {
      specific.classList.remove('hidden');
    }
    setSettingsPane('folder0', 'tile');
    applyFolderTypeLock('folder0', false);
    const snapshot = normalizeHiddenSettingsSnapshot();
    if (!applyDraft('folder0', HIDDEN_SETTINGS_TILE_INDEX)) {
      applyTileFormData('folder0', snapshot);
      const col = document.getElementById('folder0_tile_col');
      const row = document.getElementById('folder0_tile_row');
      if (col) col.value = snapshot.col;
      if (row) row.value = snapshot.row;
      updateTileType('folder0');
      updateTilePreview('folder0');
    }
    setupLivePreview('folder0');
    toggleSettingsAccessFields();
    const settingsBody = specific?.querySelector('.tile-settings-body');
    if (settingsBody) settingsBody.scrollTop = 0;
    updateTileSettingsMaxHeight();
  }

  // The tab's pick again (tileSelectionByTab): the tile, an empty cell at its
  // spot while that is free (or the tile it became), a free page field, the
  // parked Settings tile. False when it is gone; the caller picks then.
  function restoreTabSelection(tab) {
    const pick = tileSelectionByTab[tab];
    if (!pick) return false;
    if (pick.kind === 'page') {
      if (tab !== 'folder0' || !pageFieldsShown() || !pageSlotsShown() || pageSlotList()[pick.slot]) return false;
      selectPageField(pick.slot);
      return pageFieldPicked();
    }
    if (pick.kind === 'settings') {
      selectHiddenSettingsTile();
      return currentTileIndex === HIDDEN_SETTINGS_TILE_INDEX;
    }
    const el = document.getElementById(tab + '-tile-' + pick.index);
    if (!el) return false;
    if (Number(getTilesData(tab)?.[pick.index]?.type || 0) !== 0) {
      if (el.classList.contains('tile-unplaced')) return false;
      selectTile(pick.index, tab);
      return true;
    }
    if (pick.kind !== 'empty' || !pick.spot) return false;
    const {col, row, span_w: spanW, span_h: spanH} = pick.spot;
    if (!slotFits(tab, occupiedFromGrid(tab, getTileGrid(tab), el), col, row, spanW, spanH)) return false;
    delete el.dataset.freeSlot;
    setTileGridPosition(el, col, row, spanW, spanH);
    el.style.display = '';
    selectTile(pick.index, tab);
    return true;
  }

  function titleFromEntity(entity) {
    let name = String(entity || '').trim();
    if (!name.length) return '';
    const dot = name.indexOf('.');
    if (dot !== -1) name = name.substring(dot + 1);
    name = name.replace(/[_-]+/g, ' ').trim();
    if (!name.length) return '';
    return name.replace(/\b\w/g, (m) => m.toUpperCase());
  }

  function maybeFillTitleFromEntity(tab, selectSuffix) {
    const prefix = tab;
    const titleInput = document.getElementById(prefix + '_tile_title');
    const selectEl = document.getElementById(prefix + selectSuffix);
    if (!titleInput || !selectEl) return;
    if (titleInput.value && titleInput.value.trim().length) return;
    if (!String(selectEl.value || '').trim()) return;
    let title = entityPickerName(selectEl);
    if (!title.length) title = titleFromEntity(selectEl.value);
    if (title.length) titleInput.value = title;
  }

  function setupLivePreview(tab) {
    const prefix = tab;
    const bindLive = (el, eventName, key, handler) => {
      if (!el) return;
      // Settings panels can be restored/replaced from the folder-tab HTML
      // cache.  A serialized data-live-bound flag can survive that operation,
      // while the JavaScript listener itself cannot.  Keep the actual handler
      // on the live DOM node and always replace it deterministically.
      const slot = '__homeTilesLive_' + key + '_' + eventName;
      if (typeof el[slot] === 'function') {
        el.removeEventListener(eventName, el[slot]);
      }
      el.addEventListener(eventName, handler);
      el[slot] = handler;
    };

    const titleInput = document.getElementById(prefix + '_tile_title');
    const iconInput = document.getElementById(prefix + '_tile_icon');
    const colorInput = document.getElementById(prefix + '_tile_color');
    const colInput = document.getElementById(prefix + '_tile_col');
    const rowInput = document.getElementById(prefix + '_tile_row');
    const spanWInput = document.getElementById(prefix + '_tile_span_w');
    const spanHInput = document.getElementById(prefix + '_tile_span_h');
    const typeSelect = document.getElementById(prefix + '_tile_type');
    const entitySelect = document.getElementById(prefix + '_sensor_entity');
    const binarySensorSelect = document.getElementById(
      prefix + '_binary_sensor_entity');
    const binarySensorPopupModeSelect = document.getElementById(
      prefix + '_binary_sensor_popup_open_mode');
      const unitInput = document.getElementById(prefix + '_sensor_unit');
      const decimalsInput = document.getElementById(prefix + '_sensor_decimals');
      const valueFontSelect = document.getElementById(prefix + '_sensor_value_font');
      const sensorPopupModeSelect = document.getElementById(prefix + '_sensor_popup_open_mode');
      const displayModeSelect = document.getElementById(prefix + '_sensor_display_mode');
      const gaugeMinInput = document.getElementById(prefix + '_sensor_gauge_min');
      const gaugeMaxInput = document.getElementById(prefix + '_sensor_gauge_max');
      const gaugeArcInput = document.getElementById(prefix + '_sensor_gauge_arc');
      const gaugeSizeInput = document.getElementById(prefix + '_sensor_gauge_size');
      const gaugeYOffsetInput = document.getElementById(prefix + '_sensor_gauge_y_offset');
      const valueYOffsetInput = document.getElementById(prefix + '_sensor_value_y_offset');
      const graphHeightInput = document.getElementById(prefix + '_sensor_graph_height');
      const weatherSelect = document.getElementById(prefix + '_weather_entity');
      const weatherPopupModeSelect = document.getElementById(prefix + '_weather_popup_open_mode');
      const weatherForecastSelect = document.getElementById(prefix + '_weather_forecast');
      const weatherColoredIconsCheck = document.getElementById(prefix + '_weather_colored_icons');
      const energySelect = document.getElementById(prefix + '_energy_entity');
      const energyUnitInput = document.getElementById(prefix + '_energy_unit');
      const energyDecimalsInput = document.getElementById(prefix + '_energy_decimals');
      const energyValueFontSelect = document.getElementById(prefix + '_energy_value_font');
      const energyPopupModeSelect = document.getElementById(prefix + '_energy_popup_open_mode');
      const energyDisplayModeSelect = document.getElementById(prefix + '_energy_display_mode');
      const energyValueYOffsetInput = document.getElementById(prefix + '_energy_value_y_offset');
      const sceneInput = document.getElementById(prefix + '_scene_alias');
    const textInput = document.getElementById(prefix + '_text_value');
    const textFontInput = document.getElementById(prefix + '_text_value_font');
    const textAlignInput = document.getElementById(prefix + '_text_align');
    const textValignInput = document.getElementById(prefix + '_text_valign');
    const navigateSelect = document.getElementById(prefix + '_navigate_target');
    const folderPinToggle = document.getElementById(prefix + '_folder_pin_enabled');
    const folderPinApply = document.getElementById(prefix + '_folder_pin_apply');
    const switchSelect = document.getElementById(prefix + '_switch_entity');
    const switchStyleSelect = document.getElementById(prefix + '_switch_style');
    const switchPopupModeSelect = document.getElementById(prefix + '_switch_popup_open_mode');
    const mediaSelect = document.getElementById(prefix + '_media_entity');
    const climateSelect = document.getElementById(prefix + '_climate_entity');
    const coverSelect = document.getElementById(prefix + '_cover_entity');
    const coverPopupModeSelect = document.getElementById(prefix + '_cover_popup_open_mode');
    const climatePopupModeSelect = document.getElementById(prefix + '_climate_popup_open_mode');
    const climateSlotSelects = Array.from(
      { length: 6 },
      (_, index) => document.getElementById(
        prefix + '_climate_slot_' + index));
    const climateLayoutSelects = Array.from(
      { length: 6 },
      (_, index) => document.getElementById(
        prefix + '_climate_layout_' + index));
    const animationSelect = document.getElementById(prefix + '_animation_file');
    const animationFpsInput = document.getElementById(prefix + '_animation_fps');
    const animationFitSelect = document.getElementById(prefix + '_animation_fit');
    const animationZoomInput = document.getElementById(prefix + '_animation_zoom');
    const clockTimeCheck = document.getElementById(prefix + '_clock_show_time');
    const clockDateCheck = document.getElementById(prefix + '_clock_show_date');
    const clockTimeFontSelect = document.getElementById(prefix + '_clock_time_font');
    const clockDateFontSelect = document.getElementById(prefix + '_clock_date_font');
    const clockTimeFormatSelect = document.getElementById(prefix + '_clock_time_format');
    const clockDateFormatSelect = document.getElementById(prefix + '_clock_date_format');
    const settingsPanel = document.getElementById(prefix + 'Settings');

    bindLive(titleInput, 'input', 'tileTitle', () => {
      const normalized = normalizeTileTitle(titleInput.value);
      if (normalized !== titleInput.value) titleInput.value = normalized;
      updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab);
    });
    bindLive(iconInput, 'input', 'tileIcon', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    // Per-tile screensaver look (screensaver tile editor only).
    for (const [suffix, event, key] of [['_tile_ss_fill', 'change', 'tileSsFill'],
                                        ['_tile_ss_icon', 'change', 'tileSsIcon'],
                                        ['_tile_ss_opacity', 'input', 'tileSsOpacity'],
                                        ['_tile_ss_text_color_on', 'change', 'tileSsTextColorOn'],
                                        ['_tile_ss_text_color', 'input', 'tileSsTextColor']]) {
      bindLive(document.getElementById(prefix + suffix), event, key, () => {
        syncScreensaverLookFields(tab); updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab);
      });
    }
    // Background Custom of a screensaver tile: its own card color.
    bindLive(document.getElementById(prefix + '_tile_ss_card_color'), 'input', 'tileSsCardColor', () => {
      updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab);
    });
    bindLive(colorInput, 'input', 'tileColor', () => { markTileColorInputExplicit(tab); updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(colInput, 'input', 'tileCol', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(rowInput, 'input', 'tileRow', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(spanWInput, 'input', 'tileSpanW', () => { syncClimateSlotFields(tab); updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(spanHInput, 'input', 'tileSpanH', () => { syncClimateSlotFields(tab); updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(typeSelect, 'change', 'tileType', () => {
      // A picked free page field: Folder makes its page (page-fields.js).
      if (tab === 'folder0' && pageFieldTypeChosen(typeSelect)) return;
      const tileEl = document.getElementById(tab + '-tile-' + currentTileIndex);
      const previousType = Number(tileEl?.dataset.type ?? 0);
      const nextType = Number(typeSelect.value);
      let currentLayout = getTileElementLayout(tab, currentTileIndex);
      // The tile grows to the smallest size the chosen type needs. Without
      // room for it the type is refused instead of stretching the tile over
      // its neighbours (grownTileLayout).
      const grown = nextType !== 0 && currentLayout ? grownTileLayout(tab, nextType) : null;
      if (nextType !== 0 && currentLayout && !grown) {
        typeSelect.value = String(previousType);
        showNotification(t('pasteNoSpace'), false);
        return;
      }
      if (grown && currentLayout && (grown.col !== currentLayout.col || grown.row !== currentLayout.row ||
          grown.span_w !== currentLayout.span_w || grown.span_h !== currentLayout.span_h)) {
        applyLayoutInputsFromLayout(tab, grown, false);
        if (newTileSpot && newTileSpot.tab === tab && newTileSpot.index === currentTileIndex) newTileSpot.layout = grown;
        if (tileEl) setTileGridPosition(tileEl, grown.col, grown.row, grown.span_w, grown.span_h);
        currentLayout = grown;
      }
      if (nextType !== 0 && currentLayout && !supportedTileLayout(nextType, currentLayout)) {
        typeSelect.value = String(previousType);
        return;
      }
      // A freshly created tile must start with the selected type's real
      // default colour. Do not inherit an explicit colour state from the empty
      // editor placeholder.
      if (previousType === 0 && nextType !== 0) {
        const nextMeta = getTileTypeMeta(typeSelect.value);
        setTileColorInputFromStored(
          tab, 0, nextMeta.defaultBg || '#2A2A2A');
      }
      updateTileType(tab);
      // New Clocks and Texts sit on the screen: Transparent, without a frame
      // line (user 2026-10-12).
      if (previousType === 0 && tileTypeBlackIsTransparent(String(nextType)) && !isScreensaverTileTab(tab)) {
        const color = document.getElementById(tab + '_tile_color');
        if (color) {
          color.value = '#000000';
          color.dataset.bgColorDefault = '0';
          color.dataset.colorMode = 'transparent';
        }
        const border = document.getElementById(tab + (Number(nextType) === 9 ? '_clock_tile_border' : '_text_tile_border'));
        if (border) border.checked = false;
        syncTileColorMode(tab);
      }
      // New tiles start in the HomeTiles look: a type with icon colors is
      // filled with the color its icon shows ("Fill"). Existing tiles and the
      // screensaver keep their own style.
      if (previousType === 0 && nextType !== 0 && !isScreensaverTileTab(tab) &&
          typeof tileTypeHasIconColors === 'function' &&
          tileTypeHasIconColors(String(nextType))) {
        const fill = document.getElementById(tab + '_tile_icon_fill');
        if (fill) fill.checked = true;
        syncTileColorMode(tab);
        if (typeof syncIconColorFields === 'function') syncIconColorFields(tab);
      }
      normalizeLayoutInputs(tab);
      updateLayoutFromInputs(tab);
      updateTilePreview(tab);
      updateDraft(tab);
      scheduleAutoSave(tab);
    });
    bindLive(entitySelect, 'change', 'sensorEntity', () => { maybeFillTitleFromSensor(tab); updateTilePreview(tab); updateSensorValuePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    for (const kind of ['number', 'select', 'datetime']) {
      const select = document.getElementById(prefix + '_' + kind + '_entity');
      bindLive(select, 'change', kind + 'Entity', () => {
        maybeFillTitleFromEntity(tab, '_' + kind + '_entity');
        updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab);
      });
      bindLive(document.getElementById(prefix + '_' + kind + '_value_font'), 'change', kind + 'ValueFont', () => {
        updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab);
      });
      bindLive(document.getElementById(prefix + '_' + kind + '_popup_open_mode'), 'change', kind + 'PopupMode', () => {
        updateDraft(tab); scheduleAutoSave(tab);
      });
    }
    bindLive(binarySensorSelect, 'change', 'binarySensorEntity', () => {
      maybeFillTitleFromEntity(tab, '_binary_sensor_entity');
      updateTilePreview(tab);
      updateDraft(tab);
      scheduleAutoSave(tab);
    });
    bindLive(document.getElementById(prefix + '_binary_sensor_value_font'), 'change', 'binarySensorValueFont', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(document.getElementById(prefix + '_switch_value_font'), 'change', 'switchValueFont', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(binarySensorPopupModeSelect, 'change', 'binarySensorPopupMode', () => {
      updateDraft(tab);
      scheduleAutoSave(tab);
    });
    bindLive(weatherSelect, 'change', 'weatherEntity', () => { maybeFillTitleFromWeather(tab); updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    // Temperature/humidity sensors replace the weather entity's current values.
    for (const [field, name] of [['weather_temperature_sensor', 'weatherTemperatureSensor'],
                                 ['weather_humidity_sensor', 'weatherHumiditySensor']]) {
      bindLive(document.getElementById(prefix + '_' + field), 'change', name, () => {
        updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab);
      });
    }
    bindLive(weatherPopupModeSelect, 'change', 'weatherPopupMode', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(weatherForecastSelect, 'change', 'weatherForecast', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(weatherColoredIconsCheck, 'change', 'weatherColoredIcons', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(energySelect, 'change', 'energyEntity', () => {
      maybeFillTitleFromEnergy(tab);
      updateTilePreview(tab);
      updateEnergyValuePreview(tab);
      updateDraft(tab);
      scheduleAutoSave(tab);
    });
    // The Timer tile's preset length (types/timer/admin.js): all empty is a link tile.
    for (const [field, key] of [['_timer_hours', 'timerHours'], ['_timer_minutes', 'timerMinutes'],
                                ['_timer_seconds', 'timerSeconds']]) {
      bindLive(document.getElementById(prefix + field), 'input', key, () => {
        updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab);
      });
    }
    bindLive(energyUnitInput, 'input', 'energyUnit', () => { updateEnergyValuePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(energyDecimalsInput, 'input', 'energyDecimals', () => { updateEnergyValuePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(energyValueFontSelect, 'change', 'energyValueFont', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(energyPopupModeSelect, 'change', 'energyPopupMode', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(energyDisplayModeSelect, 'change', 'energyDisplayMode', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(energyValueYOffsetInput, 'input', 'energyValueYOffset', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(unitInput, 'input', 'sensorUnit', () => { updateSensorValuePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(decimalsInput, 'input', 'sensorDecimals', () => { updateSensorValuePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(valueFontSelect, 'change', 'sensorValueFont', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(sensorPopupModeSelect, 'change', 'sensorPopupMode', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(displayModeSelect, 'change', 'sensorDisplayMode', () => { syncGaugeUi(tab); updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    // The Sensor menu's choices set the display mode (admin-editor.js).
    for (const field of ['sensor_layout', 'sensor_form', 'sensor_orientation', 'sensor_ring', 'sensor_place']) {
      bindLive(document.getElementById(prefix + '_' + field), 'change', 'sensorChoice_' + field, () => applySensorLayoutChoices(tab));
    }
    bindLive(gaugeMinInput, 'input', 'sensorGaugeMin', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(gaugeMaxInput, 'input', 'sensorGaugeMax', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(gaugeArcInput, 'input', 'sensorGaugeArc', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(gaugeSizeInput, 'input', 'sensorGaugeSize', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(gaugeYOffsetInput, 'input', 'sensorGaugeYOffset', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(valueYOffsetInput, 'input', 'sensorValueYOffset', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(graphHeightInput, 'input', 'sensorGraphHeight', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(sceneInput, 'change', 'sceneAlias', () => { maybeFillTitleFromScene(tab); updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(textInput, 'input', 'textValue', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(textFontInput, 'change', 'textFont', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(textAlignInput, 'change', 'textAlign', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(textValignInput, 'change', 'textValign', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(navigateSelect, 'change', 'navigateTarget', () => {
      syncFolderPinControls(tab);
      updateTilePreview(tab);
      updateDraft(tab);
      scheduleAutoSave(tab);
    });
    bindLive(folderPinToggle, 'change', 'folderPinToggle', () => {
      const tile = tilesData?.[tab]?.[currentTileIndex];
      if (!folderPinToggle.checked && tile?.folder_pin_enabled === true) {
        syncFolderPinControls(tab);
        applyFolderPin(tab);
      } else {
        syncFolderPinControls(tab);
      }
    });
    bindLive(folderPinApply, 'click', 'folderPinApply', () => {
      applyFolderPin(tab);
    });
    bindLive(switchSelect, 'change', 'switchEntity', () => { maybeFillTitleFromSwitch(tab); updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(switchStyleSelect, 'change', 'switchStyle', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    // The bar upright (bar_orientation.h): Switch and Fan.
    for (const id of ['_switch_orientation', '_fan_orientation']) {
      bindLive(document.getElementById(prefix + id), 'change', id === '_fan_orientation' ? 'fanOrientation' : 'switchOrientation',
        () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    }
    // The Vacuum popup's layout (map left or centred).
    bindLive(document.getElementById(prefix + '_vacuum_layout'), 'change', 'vacuumLayout', () => { updateDraft(tab); scheduleAutoSave(tab); });
    // The Vacuum's map (empty: the map the Bridge finds on its device).
    bindLive(document.getElementById(prefix + '_vacuum_map'), 'change', 'vacuumMap', () => { updateDraft(tab); scheduleAutoSave(tab); });
    // A camera map's interval.
    bindLive(document.getElementById(prefix + '_vacuum_every'), 'change', 'vacuumEvery', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(switchPopupModeSelect, 'change', 'switchPopupMode', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(mediaSelect, 'change', 'mediaEntity', () => { maybeFillTitleFromMedia(tab); updateTilePreview(tab); updateMediaValuePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(climateSelect, 'change', 'climateEntity', () => {
      maybeFillTitleFromEntity(tab, '_climate_entity');
      updateTilePreview(tab);
      updateDraft(tab);
      scheduleAutoSave(tab);
    });
    bindLive(climatePopupModeSelect, 'change', 'climatePopupMode', () => { updateDraft(tab); scheduleAutoSave(tab); });
    // Layout "with value" drops the current temperature from the automatic
    // mini fields (climateAutomaticEditorKinds).
    bindLive(document.getElementById(prefix + '_climate_view'), 'change', 'climateView', () => {
      syncClimateSlotFields(tab); updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab);
    });
    bindLive(document.getElementById(prefix + '_cover_value_font'), 'change', 'coverValueFont', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    // The Media popup's layout (cover left or centred); the tile looks the same.
    bindLive(document.getElementById(prefix + '_media_layout'), 'change', 'mediaLayout', () => { updateDraft(tab); scheduleAutoSave(tab); });
    // The Media tile's extra controls (#159): the preview shows them.
    for (const field of ['media_volume', 'media_more']) {
      bindLive(document.getElementById(prefix + '_' + field), 'change', field, () => {
        updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab);
      });
    }
    bindLive(coverSelect, 'change', 'coverEntity', () => {
      maybeFillTitleFromEntity(tab, '_cover_entity');
      updateTilePreview(tab);
      updateDraft(tab);
      scheduleAutoSave(tab);
    });
    bindLive(coverPopupModeSelect, 'change', 'coverPopupMode', () => {
      updateDraft(tab);
      scheduleAutoSave(tab);
    });
    // Lock, Alarm panel, Fan and Vacuum: entity, state size and popup gesture.
    for (const kind of ['lock', 'alarm', 'fan', 'vacuum']) {
      const select = document.getElementById(prefix + '_' + kind + '_entity');
      bindLive(document.getElementById(prefix + '_' + kind + '_value_font'), 'change', kind + 'ValueFont', () => {
        updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab);
      });
      bindLive(select, 'change', kind + 'Entity', () => {
        maybeFillTitleFromEntity(tab, '_' + kind + '_entity');
        updateTilePreview(tab);
        updateDraft(tab);
        scheduleAutoSave(tab);
      });
      bindLive(document.getElementById(prefix + '_' + kind + '_popup_open_mode'), 'change', kind + 'PopupMode', () => {
        updateDraft(tab);
        scheduleAutoSave(tab);
      });
    }
    // Power flow: the node sensors and the options (types/power_flow).
    for (const field of [...POWER_FLOW_FIELDS, 'flow_header', 'flow_card', 'flow_grid_invert', 'flow_battery_invert',
                         'flow_grid_two', 'flow_battery_two']) {
      bindLive(document.getElementById(prefix + '_' + field), 'change', field, () => {
        if (field === 'flow_header') powerFlowHeaderTitle(prefix);
        powerFlowSyncTwo(prefix);
        updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab);
      });
    }
    // Calendar: up to four calendars, the view, the first day of the week and
    // the popup gesture (types/calendar).
    CALENDAR_FIELDS.forEach((field, i) => {
      bindLive(document.getElementById(prefix + '_' + field), 'change', 'calendarEntity' + i, () => {
        if (i === 0) maybeFillTitleFromEntity(tab, '_calendar_entity');
        updateTilePreview(tab);
        updateDraft(tab);
        scheduleAutoSave(tab);
      });
    });
    for (const [field, key] of [['_calendar_view', 'calendarView'], ['_calendar_week_start', 'calendarWeekStart']]) {
      bindLive(document.getElementById(prefix + field), 'change', key, () => {
        updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab);
      });
    }
    bindLive(document.getElementById(prefix + '_calendar_popup_open_mode'), 'change', 'calendarPopupMode', () => {
      updateDraft(tab);
      scheduleAutoSave(tab);
    });
    // The entries themselves bind once on the document (types/camera/admin.js).
    bindLive(document.getElementById(prefix + '_camera_source'), 'change', 'cameraSource', () => cameraSourceChanged(tab));
    bindLive(document.getElementById(prefix + '_camera_shows'), 'change', 'cameraShows', () => cameraShowsChanged(tab));
    // The picture options (types/camera/admin.js); the slider follows live.
    for (const [field, eventName] of [['camera_display', 'change'], ['camera_fit', 'change'],
                                      ['camera_every', 'change'], ['camera_transparency', 'input'],
                                      ['camera_head', 'change'], ['camera_tap', 'change'],
                                      ['camera_large', 'change'], ['camera_large_every', 'change']]) {
      bindLive(document.getElementById(prefix + '_' + field), eventName, field, () => {
        syncCameraFields(tab);
        updateTilePreview(tab);
        updateDraft(tab);
        scheduleAutoSave(tab);
      });
    }
    climateSlotSelects.forEach((select, index) => {
      bindLive(select, 'change', 'climateSlot' + index, () => {
        syncClimateSlotFields(tab);
        updateTilePreview(tab);
        updateDraft(tab);
        scheduleAutoSave(tab);
      });
    });
    climateLayoutSelects.forEach((select, index) => {
      bindLive(select, 'change', 'climateLayout' + index, () => {
        updateTilePreview(tab);
        updateDraft(tab);
        scheduleAutoSave(tab);
      });
    });
    bindLive(animationSelect, 'change', 'animationFile', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(animationFpsInput, 'input', 'animationFps', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(animationFitSelect, 'change', 'animationFit', () => { updateDraft(tab); scheduleAutoSave(tab); });
    bindLive(animationZoomInput, 'input', 'animationZoom', () => { updateDraft(tab); scheduleAutoSave(tab); });
    for (const kind of ['clock','text','back']) {
      bindLive(document.getElementById(prefix + '_' + kind + '_tile_border'), 'change', kind + 'TileBorder', () => { updateTilePreview(tab); updateDraft(tab); scheduleAutoSave(tab); });
    }
    bindLive(clockTimeCheck, 'change', 'clockShowTime', () => {
      ensureClockSelection(prefix);
      updateTilePreview(tab);
      updateDraft(tab);
      scheduleAutoSave(tab);
    });
    bindLive(clockDateCheck, 'change', 'clockShowDate', () => {
      ensureClockSelection(prefix);
      updateTilePreview(tab);
      updateDraft(tab);
      scheduleAutoSave(tab);
    });
    if (clockTimeFontSelect) {
      const onClockTimeFontChanged = () => { updateClockValuePreview(tab); updateDraft(tab); scheduleAutoSave(tab); };
      bindLive(clockTimeFontSelect, 'change', 'clockTimeFont', onClockTimeFontChanged);
      bindLive(clockTimeFontSelect, 'input', 'clockTimeFont', onClockTimeFontChanged);
    }
    if (clockDateFontSelect) {
      const onClockDateFontChanged = () => { updateClockValuePreview(tab); updateDraft(tab); scheduleAutoSave(tab); };
      bindLive(clockDateFontSelect, 'change', 'clockDateFont', onClockDateFontChanged);
      bindLive(clockDateFontSelect, 'input', 'clockDateFont', onClockDateFontChanged);
    }
    if (clockTimeFormatSelect) {
      const onClockTimeFormatChanged = () => { updateClockValuePreview(tab); updateDraft(tab); scheduleAutoSave(tab); };
      bindLive(clockTimeFormatSelect, 'change', 'clockTimeFormat', onClockTimeFormatChanged);
      bindLive(clockTimeFormatSelect, 'input', 'clockTimeFormat', onClockTimeFormatChanged);
    }
    if (clockDateFormatSelect) {
      const onClockDateFormatChanged = () => { updateClockValuePreview(tab); updateDraft(tab); scheduleAutoSave(tab); };
      bindLive(clockDateFormatSelect, 'change', 'clockDateFormat', onClockDateFormatChanged);
      bindLive(clockDateFormatSelect, 'input', 'clockDateFormat', onClockDateFormatChanged);
    }
    if (settingsPanel && settingsPanel.dataset.clockLiveBound !== '1') {
      const delegatedClockRefresh = (e) => {
        const target = e && e.target;
        if (!target || !target.id) return;
        if (
          target.id === (prefix + '_clock_show_time') ||
          target.id === (prefix + '_clock_show_date') ||
          target.id === (prefix + '_clock_weekday') ||
          target.id === (prefix + '_clock_align') ||
          target.id === (prefix + '_clock_style') ||
          target.id === (prefix + '_clock_dial') ||
          target.id === (prefix + '_clock_hands')
        ) {
          if (target.id === (prefix + '_clock_style') && typeof syncClockStyleFields === 'function') syncClockStyleFields(prefix);
          ensureClockSelection(prefix);
          updateTilePreview(tab);
          updateDraft(tab);
          scheduleAutoSave(tab);
          return;
        }
        if (
          target.id === (prefix + '_clock_time_font') ||
          target.id === (prefix + '_clock_date_font') ||
          target.id === (prefix + '_clock_time_format') ||
          target.id === (prefix + '_clock_date_format') ||
          target.id === (prefix + '_clock_roll')
        ) {
          updateClockValuePreview(tab);
          updateDraft(tab);
          scheduleAutoSave(tab);
          return;
        }
      };
      settingsPanel.addEventListener('change', delegatedClockRefresh);
      settingsPanel.addEventListener('input', delegatedClockRefresh);
      settingsPanel.dataset.clockLiveBound = '1';
    }
  }
