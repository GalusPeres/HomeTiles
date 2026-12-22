
  let hardwareIoModel = null;
  let hardwareIoLoaded = false;
  let hardwareIoLoading = false;
  let hardwareIoBound = false;
  let hardwareIoSaving = false;
  let hardwareIoDirty = false;
  let hardwareIoEditVersion = 0;
  let hardwareIoEntityRefreshTimers = [];
  // What the page knows of a type: its name, the beginning of its hidden ID,
  // its Home Assistant domain, its pins and what a pin must be able to do: a
  // relay's own output, or a free header pin (offered for 1-Wire sensors).
  // A DHT is two sensors and takes two of the channels.
  const hardwareIoTypes = {
    relay: {label: 'ioSwitch', id: 'switch_', domain: 'switch.', pins: ['gpio'], use: 'relay'},
    button: {label: 'ioButton', id: 'button_', domain: 'event.', pins: ['gpio'], use: 'temperature'},
    encoder: {label: 'ioEncoder', id: 'encoder_', domain: 'event.', pins: ['gpio', 'gpio_b', 'gpio_key'], use: 'temperature'},
    temperature: {label: 'ioSensor', id: 'temperature_', domain: 'sensor.', pins: ['gpio'], use: 'temperature'},
    dht: {label: 'ioSensor', id: 'dht_', domain: 'sensor.', pins: ['gpio'], use: 'temperature', slots: 2},
    led: {label: 'ioLedStrip', id: 'led_', domain: 'light.', pins: ['gpio'], use: 'temperature'}
  };
  const hardwareIoStripModels = [['ws2812b', 'WS2812B'], ['ws2811', 'WS2811'], ['sk6812', 'SK6812 RGBW']];
  const hardwareIoSupplies = [500, 1000, 2000, 3000, 5000, 10000];

  function hardwareIoUsedSlots(channels) {
    return channels.reduce((sum, channel) => sum + (hardwareIoTypes[channel.type].slots || 1), 0);
  }

  function hardwareIoCount(type) {
    return (hardwareIoModel?.channels || []).filter(channel => channel.type === type).length;
  }

  function setHardwareIoSaveState(text, state = '') {
    const el = document.getElementById('hardwareIoSaveState');
    if (!el) return;
    el.textContent = text || '';
    el.className = 'hardware-io-save-state' + (state ? ' ' + state : '');
  }

  function updateHardwareIoSaveActions() {
    const save = document.getElementById('hardwareIoSave');
    const restart = document.getElementById('hardwareIoRestart');
    if (save) save.disabled = hardwareIoSaving || !hardwareIoDirty;
    if (restart) restart.disabled = hardwareIoSaving;
  }

  function markHardwareIoDirty() {
    hardwareIoEditVersion++;
    hardwareIoDirty = true;
    setHardwareIoSaveState(t('ioUnsavedChanges'));
    updateHardwareIoSaveActions();
  }

  function hardwareIoSupportsPin(pin, type) {
    if (!hardwareIoModel || !Array.isArray(hardwareIoModel.pin_options)) return false;
    const option = hardwareIoModel.pin_options.find(item => Number(item.gpio) === Number(pin));
    if (!option || !option[hardwareIoTypes[type].use]) return false;
    return !option.requires_variant ||
      option.requires_variant === hardwareIoModel.board_variant;
  }

  // The pins nothing uses yet; those of `field` of `except` count as free.
  function hardwareIoUnusedPins(type, except = null, field = '', includeOtherVariants = false) {
    if (!hardwareIoModel || !Array.isArray(hardwareIoModel.pin_options)) return [];
    const used = new Set((hardwareIoModel.channels || []).flatMap(channel =>
      hardwareIoTypes[channel.type].pins
        .filter(name => channel !== except || name !== field)
        .map(name => Number(channel[name]))));
    return hardwareIoModel.pin_options.filter(option => {
      if (!option || !option[hardwareIoTypes[type].use] || used.has(Number(option.gpio))) return false;
      return includeOtherVariants || hardwareIoSupportsPin(option.gpio, type);
    });
  }

  function syncHardwareIoBoardVariant() {
    const selectedVariant = (hardwareIoModel?.channels || [])
      .flatMap(channel => hardwareIoTypes[channel.type].pins.map(name => Number(channel[name])))
      .map(pin => (hardwareIoModel.pin_options || []).find(option =>
        Number(option.gpio) === pin)?.requires_variant || '')
      .find(Boolean);
    hardwareIoModel.board_variant = selectedVariant || 'standard';
  }

  function nextHardwareIoId(type) {
    const prefix = hardwareIoTypes[type].id;
    const existing = new Set((hardwareIoModel?.channels || []).map(channel => String(channel.id || '')));
    for (let i = 1; i < 100; i++) {
      const candidate = prefix + i;
      if (!existing.has(candidate)) return candidate;
    }
    return prefix + Date.now().toString(36);
  }

  function hardwareIoAsciiSlug(value) {
    let slug = String(value || '').replace(/[A-Z]/g, character => character.toLowerCase());
    slug = slug.replace(/[^a-z0-9]+/g, '_').replace(/^_+|_+$/g, '');
    return slug;
  }

  function hardwareIoDeviceSlug() {
    const slug = hardwareIoAsciiSlug(
      hardwareIoModel?.entity_prefix || hardwareIoModel?.device_name || 'panel');
    return slug || 'panel';
  }

  function hardwareIoNameSlug(channel) {
    const slug = hardwareIoAsciiSlug(channel?.name || '');
    return slug || String(channel?.id || 'channel');
  }

  function hardwareIoLocalEntityId(channel) {
    const id = hardwareIoTypes[channel.type].domain + hardwareIoDeviceSlug() + '_' + hardwareIoNameSlug(channel);
    return channel.type === 'dht' ? id + '_temperature \u00b7 \u2026_humidity' : id;
  }

  function updateHardwareIoActions() {
    const channels = hardwareIoModel?.channels || [];
    const atLimit = hardwareIoUsedSlots(channels) >= Number(hardwareIoModel?.max_channels || 8);
    const onboardSwitchAvailable = (hardwareIoModel.pin_options || []).some(option =>
      option.onboard && option.relay &&
      !channels.some(channel => Number(channel.gpio) === Number(option.gpio)));
    const encoders = channels.filter(channel => channel.type === 'encoder').length;
    const blocked = {
      relay: !onboardSwitchAvailable && hardwareIoUnusedPins('relay').length === 0,
      button: hardwareIoUnusedPins('button').length === 0,
      // An encoder needs two pins; its push button can stay unconnected.
      encoder: hardwareIoUnusedPins('encoder').length < 2 ||
        encoders >= Number(hardwareIoModel?.max_encoders || 4),
      temperature: hardwareIoUnusedPins('temperature').length === 0,
      led: hardwareIoUnusedPins('led').length === 0 ||
        hardwareIoCount('led') >= Number(hardwareIoModel?.max_strips || 2)
    };
    document.querySelectorAll('[data-hardware-io-add]').forEach(button => {
      button.disabled = atLimit || blocked[button.dataset.hardwareIoAdd];
    });
    updateHardwareIoSaveActions();
  }

  function createHardwareIoField(labelText, control, fieldClass = '') {
    const field = document.createElement('div');
    field.className = 'hardware-io-field' + (fieldClass ? ' ' + fieldClass : '');
    const label = document.createElement('label');
    label.textContent = labelText;
    field.appendChild(label);
    field.appendChild(control);
    return field;
  }

  function makeHardwareIoSelect(options, value) {
    const select = document.createElement('select');
    options.forEach(item => {
      const option = document.createElement('option');
      option.value = String(item.value);
      option.textContent = item.label;
      select.appendChild(option);
    });
    select.value = String(value);
    return select;
  }

  function makeHardwareIoToggle(options, value, onChange) {
    const group = document.createElement('div');
    group.className = 'hardware-io-toggle';
    group.setAttribute('role', 'group');
    const buttons = [];
    const activate = nextValue => {
      buttons.forEach(button => {
        const active = button.dataset.value === String(nextValue);
        button.classList.toggle('active', active);
        button.setAttribute('aria-pressed', active ? 'true' : 'false');
      });
    };
    options.forEach(item => {
      const button = document.createElement('button');
      button.type = 'button';
      button.dataset.value = String(item.value);
      button.textContent = item.label;
      button.disabled = !!item.disabled;
      button.addEventListener('click', () => {
        activate(item.value);
        onChange(item.value);
      });
      buttons.push(button);
      group.appendChild(button);
    });
    activate(value);
    return group;
  }

  // Two toggles that share one column.
  function pairHardwareIoFields(...fields) {
    const pair = document.createElement('div');
    pair.className = 'hardware-io-pair hardware-io-wide';
    pair.append(...fields);
    return pair;
  }

  function makeHardwareIoPinSelect(channel, field, optional = false) {
    const type = channel.type;
    const available = hardwareIoUnusedPins(type, channel, field);
    if (type === 'relay') {
      hardwareIoUnusedPins(type, channel, field, true).forEach(option => {
        if (!available.some(existing => Number(existing.gpio) === Number(option.gpio))) {
          available.push(option);
        }
      });
    }
    const selected = (hardwareIoModel.pin_options || []).find(option =>
      Number(option.gpio) === Number(channel[field]) && option[hardwareIoTypes[type].use]);
    if (selected && !available.some(option => Number(option.gpio) === Number(channel[field]))) {
      available.unshift(selected);
    }
    const options = available.map(option => ({
      value: option.gpio, label: option.label || ('GPIO ' + option.gpio)
    }));
    if (optional) options.unshift({value: -1, label: t('ioNone')});
    else if (!options.length) options.push({value: -1, label: t('ioNoFreeGpio')});
    const select = makeHardwareIoSelect(options, channel[field] ?? -1);
    select.disabled = available.length === 0;
    select.addEventListener('change', () => {
      channel[field] = Number(select.value);
      syncHardwareIoBoardVariant();
      renderHardwareIo();
      markHardwareIoDirty();
    });
    return select;
  }

  // One of a few values next to each other; the change marks the page unsaved.
  function makeHardwareIoChoice(options, value, onChange) {
    return makeHardwareIoToggle(options, value, next => {
      onChange(next);
      markHardwareIoDirty();
    });
  }

  function renderHardwareIoCard(channel, index) {
    const card = document.createElement('div');
    card.className = 'hardware-io-card';

    const header = document.createElement('div');
    header.className = 'hardware-io-card-header';
    const typeLabel = document.createElement('div');
    typeLabel.className = 'hardware-io-card-type';
    typeLabel.textContent = t(hardwareIoTypes[channel.type].label);
    const idPreview = document.createElement('div');
    idPreview.className = 'hardware-io-card-id';
    idPreview.textContent = hardwareIoLocalEntityId(channel);
    header.append(typeLabel, idPreview);
    card.appendChild(header);

    const fields = document.createElement('div');
    fields.className = 'hardware-io-fields';
    const nameInput = document.createElement('input');
    nameInput.type = 'text';
    nameInput.maxLength = 48;
    nameInput.required = true;
    nameInput.value = channel.name || '';
    nameInput.placeholder = t(hardwareIoTypes[channel.type].label);
    nameInput.addEventListener('input', () => {
      channel.name = nameInput.value;
      idPreview.textContent = hardwareIoLocalEntityId(channel);
      markHardwareIoDirty();
    });
    fields.appendChild(createHardwareIoField(t('ioName'), nameInput));

    const encoder = channel.type === 'encoder';
    fields.appendChild(createHardwareIoField(
      t('ioGpio') + (encoder ? ' A' : ''), makeHardwareIoPinSelect(channel, 'gpio')));

    if (channel.type === 'relay') {
      const pinDescriptor = (hardwareIoModel.pin_options || []).find(option =>
        Number(option.gpio) === Number(channel.gpio));
      const fixedOutputLogic = String(pinDescriptor?.fixed_output_logic || '');
      if (fixedOutputLogic === 'high') channel.inverted = false;
      if (fixedOutputLogic === 'low') channel.inverted = true;
      let logicControl;
      if (fixedOutputLogic) {
        logicControl = document.createElement('div');
        logicControl.className = 'hardware-io-fixed-value';
        logicControl.textContent = fixedOutputLogic === 'low'
          ? t('ioActiveLow') : t('ioActiveHigh');
      } else {
        logicControl = makeHardwareIoChoice([
          {value: 'high', label: t('ioHigh')},
          {value: 'low', label: t('ioLow')}
        ], channel.inverted ? 'low' : 'high', value => { channel.inverted = value === 'low'; });
      }
      const boot = makeHardwareIoChoice([
        {value: 'off', label: t('ioOff')},
        {value: 'on', label: t('ioOn')}
      ], channel.boot_state || 'off', value => { channel.boot_state = value; });
      fields.appendChild(pairHardwareIoFields(
        createHardwareIoField(t('ioOutputLogic'), logicControl),
        createHardwareIoField(t('ioAfterRestart'), boot)));
    } else if (channel.type === 'button') {
      const level = makeHardwareIoChoice([
        {value: 'ground', label: t('ioGround')},
        {value: 'supply', label: t('ioSupply')}
      ], channel.inverted ? 'ground' : 'supply', value => { channel.inverted = value === 'ground'; });
      fields.appendChild(createHardwareIoField(t('ioConnectsTo'), level, 'hardware-io-wide'));
    } else if (encoder) {
      const direction = makeHardwareIoChoice([
        {value: 'normal', label: t('ioDirectionNormal')},
        {value: 'reversed', label: t('ioDirectionReversed')}
      ], channel.reversed ? 'reversed' : 'normal', value => { channel.reversed = value === 'reversed'; });
      const pulses = makeHardwareIoChoice(
        [1, 2, 4].map(value => ({value, label: String(value)})),
        channel.counts_per_click ?? 4, value => { channel.counts_per_click = value; });
      fields.append(
        createHardwareIoField(t('ioGpio') + ' B', makeHardwareIoPinSelect(channel, 'gpio_b')),
        createHardwareIoField(t('ioDirection'), direction),
        createHardwareIoField(t('ioGpio') + ' ' + t('ioButton'),
          makeHardwareIoPinSelect(channel, 'gpio_key', true)),
        createHardwareIoField(t('ioPulsesPerClick'), pulses));
    } else if (channel.type === 'led') {
      const model = makeHardwareIoSelect(hardwareIoStripModels.map(([value, label]) => ({value, label})),
        channel.model || 'ws2812b');
      model.addEventListener('change', () => {
        channel.model = model.value;
        markHardwareIoDirty();
      });
      const boot = makeHardwareIoChoice([
        {value: 'off', label: t('ioOff')},
        {value: 'on', label: t('ioOn')}
      ], channel.boot_state || 'off', value => { channel.boot_state = value; });
      const count = document.createElement('input');
      count.type = 'number';
      count.min = '1';
      count.max = String(hardwareIoModel.max_leds || 300);
      count.value = String(channel.count || 30);
      count.addEventListener('input', () => {
        const value = Number(count.value);
        if (!Number.isInteger(value) || value < 1 || value > Number(count.max)) return;
        channel.count = value;
        markHardwareIoDirty();
      });
      const supplies = hardwareIoSupplies.includes(Number(channel.supply_ma)) || !channel.supply_ma
        ? hardwareIoSupplies : [...hardwareIoSupplies, Number(channel.supply_ma)].sort((a, b) => a - b);
      const supply = makeHardwareIoSelect(supplies.map(ma => ({
        value: ma, label: ma < 1000 ? ma + ' mA' : ma / 1000 + ' A'
      })), channel.supply_ma || 500);
      supply.addEventListener('change', () => {
        channel.supply_ma = Number(supply.value);
        markHardwareIoDirty();
      });
      fields.append(
        createHardwareIoField(t('ioType'), model),
        createHardwareIoField(t('ioAfterRestart'), boot),
        createHardwareIoField(t('ioLeds'), count),
        createHardwareIoField(t('ioPowerSupply'), supply));
    } else {
      // DS18B20, DHT22 or DHT11. A DHT takes a second channel.
      const dht = channel.type === 'dht';
      const sensor = makeHardwareIoSelect([
        {value: 'ds18b20', label: 'DS18B20'},
        {value: '22', label: 'DHT22'},
        {value: '11', label: 'DHT11'}
      ], dht ? String(channel.model || 22) : 'ds18b20');
      const dhtFits = dht || (
        hardwareIoUsedSlots(hardwareIoModel.channels) < Number(hardwareIoModel.max_channels || 8) &&
        hardwareIoCount('dht') < Number(hardwareIoModel.max_dht || 4));
      [...sensor.options].forEach(option => { option.disabled = option.value !== 'ds18b20' && !dhtFits; });
      sensor.addEventListener('change', () => {
        const type = sensor.value === 'ds18b20' ? 'temperature' : 'dht';
        if (type !== channel.type) {
          channel.type = type;
          channel.id = nextHardwareIoId(type);
        }
        channel.model = type === 'dht' ? Number(sensor.value) : 0;
        renderHardwareIo();
        markHardwareIoDirty();
      });
      const decimals = makeHardwareIoChoice([0, 1, 2, 3].map(value => ({value, label: String(value)})),
        channel.precision ?? 1, value => { channel.precision = value; });
      fields.appendChild(pairHardwareIoFields(
        createHardwareIoField(t('ioSensor'), sensor),
        createHardwareIoField(t('ioPrecision'), decimals)));
    }

    const remove = document.createElement('button');
    remove.type = 'button';
    remove.className = 'hardware-io-delete mdi mdi-delete-outline';
    remove.title = t('ioRemoveAssignment');
    remove.addEventListener('click', () => {
      if (!window.confirm(tf('ioRemoveConfirm', {
        name: channel.name || channel.id
      }))) return;
      hardwareIoModel.channels.splice(index, 1);
      syncHardwareIoBoardVariant();
      renderHardwareIo();
      markHardwareIoDirty();
    });
    fields.appendChild(remove);
    card.appendChild(fields);
    return card;
  }

  function renderHardwareIo() {
    const list = document.getElementById('hardwareIoList');
    if (!list || !hardwareIoModel) return;
    list.innerHTML = '';
    const channels = hardwareIoModel.channels || [];
    if (!channels.length) {
      const empty = document.createElement('div');
      empty.className = 'hardware-io-empty';
      empty.textContent = (hardwareIoModel.pin_options || []).length
        ? t('ioEmpty') : t('ioNoProfile');
      list.appendChild(empty);
    } else {
      channels.forEach((channel, index) => list.appendChild(renderHardwareIoCard(channel, index)));
    }
    updateHardwareIoActions();
  }

  function addHardwareIoChannel(type) {
    if (!hardwareIoModel) return;
    const channels = hardwareIoModel.channels || (hardwareIoModel.channels = []);
    if (hardwareIoUsedSlots(channels) >= Number(hardwareIoModel.max_channels || 8)) return;
    let pins = hardwareIoUnusedPins(type);
    if (type === 'relay' && !pins.length) pins = hardwareIoUnusedPins(type, null, '', true);
    if (pins.length < (type === 'encoder' ? 2 : 1)) {
      setHardwareIoSaveState(t('ioNoCompatibleGpio'), 'error');
      return;
    }
    const label = hardwareIoTypes[type].label;
    const sequence = channels.filter(channel => hardwareIoTypes[channel.type].label === label).length + 1;
    const channel = {
      id: nextHardwareIoId(type),
      name: t(hardwareIoTypes[type].label) + ' ' + sequence,
      type,
      gpio: Number(pins[0].gpio),
      // A push button connects to ground unless it is set otherwise.
      inverted: type === 'button' || pins[0].fixed_output_logic === 'low',
      boot_state: 'off',
      precision: 1
    };
    if (type === 'encoder') {
      channel.gpio_b = Number(pins[1].gpio);
      channel.gpio_key = Number(pins[2]?.gpio ?? -1);
      channel.reversed = false;
      channel.counts_per_click = 4;
    }
    if (type === 'led') {
      channel.model = 'ws2812b';
      channel.count = 30;
      channel.supply_ma = 500;
    }
    channels.push(channel);
    syncHardwareIoBoardVariant();
    renderHardwareIo();
    markHardwareIoDirty();
  }

  function bindHardwareIo() {
    if (hardwareIoBound) return;
    hardwareIoBound = true;
    document.querySelectorAll('[data-hardware-io-add]').forEach(button => {
      button.addEventListener('click', () => addHardwareIoChannel(button.dataset.hardwareIoAdd));
    });
    document.getElementById('hardwareIoSave')?.addEventListener('click', () => {
      saveHardwareIoNow();
    });
    document.getElementById('hardwareIoRestart')?.addEventListener('click', () => {
      const confirmKey = hardwareIoDirty
        ? 'ioRestartUnsavedConfirm' : 'restartConfirm';
      if (!window.confirm(t(confirmKey))) return;
      restartHardwareIoNow();
    });
  }

  function scheduleHardwareIoEntityOptionsRefresh() {
    hardwareIoEntityRefreshTimers.forEach(timer => window.clearTimeout(timer));
    hardwareIoEntityRefreshTimers = [0, 2500, 7500].map(delay => window.setTimeout(() => {
      fetchEntityOptions(true).then(() => {
        refreshEntityPickers();
        fetchSensorMetaCache(true);
      }).catch(() => {});
    }, delay));
  }

  function restartHardwareIoNow() {
    setHardwareIoSaveState(t('ioRestarting'), 'saving');
    const restartForm = document.getElementById('admin_restart_form');
    // form.submit() cannot carry the CSRF header a password-protected panel
    // requires; send the same request with fetch and reload as before.
    if (restartForm && !window.HomeTilesAuth?.csrfToken()) {
      window.setTimeout(() => restartForm.submit(), 100);
      return;
    }
    fetch('/restart', {method: 'POST'}).catch(() => {}).finally(() => {
      if (restartForm) window.setTimeout(() => window.location.assign('/'), 300);
    });
  }

  async function saveHardwareIoNow() {
    if (!hardwareIoModel || hardwareIoSaving) return false;
    if (!hardwareIoDirty) return true;
    if ((hardwareIoModel.channels || []).some(channel =>
      !String(channel.name || '').trim())) {
      setHardwareIoSaveState(t('ioNameRequired'), 'error');
      return false;
    }
    hardwareIoSaving = true;
    updateHardwareIoSaveActions();
    const saveVersion = hardwareIoEditVersion;
    const channels = (hardwareIoModel.channels || []).map(channel => ({
      id: String(channel.id || ''),
      name: String(channel.name || '').trim(),
      type: channel.type,
      gpio: Number(channel.gpio),
      inverted: !!channel.inverted,
      boot_state: channel.boot_state === 'on' ? 'on' : 'off',
      precision: Math.max(0, Math.min(3, Number(channel.precision ?? 1))),
      ...(channel.type === 'encoder' ? {
        gpio_b: Number(channel.gpio_b),
        gpio_key: Number(channel.gpio_key ?? -1),
        reversed: !!channel.reversed,
        counts_per_click: Number(channel.counts_per_click ?? 4)
      } : {}),
      ...(channel.type === 'dht' ? {model: Number(channel.model || 22)} : {}),
      ...(channel.type === 'led' ? {
        model: String(channel.model || 'ws2812b'),
        count: Number(channel.count || 30),
        supply_ma: Number(channel.supply_ma || 500)
      } : {})
    }));
    setHardwareIoSaveState(t('ioSaving'), 'saving');
    let saved = false;
    try {
      const response = await fetch('/api/hardware-io', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify({
          board_variant: hardwareIoModel.board_variant || 'standard',
          channels
        })
      });
      const result = await response.json().catch(() => ({}));
      if (!response.ok || !result.success) {
        console.error('Hardware I/O save rejected:', result.error || response.status);
        throw new Error(t('saveFailed'));
      }
      if (saveVersion === hardwareIoEditVersion) {
        hardwareIoDirty = false;
        setHardwareIoSaveState(t('ioSaved'), 'saved');
        saved = true;
      } else {
        setHardwareIoSaveState(t('ioUnsavedChanges'));
      }
      scheduleHardwareIoEntityOptionsRefresh();
    } catch (error) {
      console.error('Hardware I/O save failed:', error);
      if (saveVersion === hardwareIoEditVersion) {
        setHardwareIoSaveState(t('saveFailed'), 'error');
      }
    } finally {
      hardwareIoSaving = false;
      updateHardwareIoSaveActions();
    }
    return saved;
  }

  async function initHardwareIo() {
    bindHardwareIo();
    if (hardwareIoLoaded || hardwareIoLoading) {
      if (hardwareIoLoaded) renderHardwareIo();
      return;
    }
    hardwareIoLoading = true;
    try {
      const response = await fetch('/api/hardware-io');
      const data = await response.json();
      if (!response.ok || !data?.success) throw new Error(data?.error || ('HTTP ' + response.status));
      data.channels = Array.isArray(data.channels) ? data.channels : [];
      data.pin_options = Array.isArray(data.pin_options) ? data.pin_options : [];
      data.board_variant = data.board_variant || 'standard';
      hardwareIoModel = data;
      hardwareIoLoaded = true;
      hardwareIoDirty = false;
      renderHardwareIo();
      setHardwareIoSaveState(t('ioSaved'), 'saved');
      updateHardwareIoSaveActions();
    } catch (error) {
      const list = document.getElementById('hardwareIoList');
      if (list) {
        list.innerHTML = '';
        const failed = document.createElement('div');
        failed.className = 'hardware-io-empty';
        failed.textContent = t('ioCouldNotLoad');
        list.appendChild(failed);
      }
      setHardwareIoSaveState(t('ioLoadFailed'), 'error');
    } finally {
      hardwareIoLoading = false;
    }
  }
