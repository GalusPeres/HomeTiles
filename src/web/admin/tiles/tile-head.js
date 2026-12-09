  // The fixed head of the tile settings: Title and Icon side by side under
  // the heading with Type (web_admin_html.cpp). The title has at most two
  // lines like every tile title; the icon picker keeps the icon name in the
  // hidden `<tab>_tile_icon` input: empty = automatic (the entity's own
  // icon, also its state icons), "none" = no icon, else an MDI name from the
  // panel's own list (/api/mdi_icons).
  // The same picker sets a rule's own icon (tile_icon_colors_html.cpp): a
  // button with data-icon-input names its hidden field (data-icon-value, when
  // set, is the icon it shows); empty keeps the tile's own icon, and a rule
  // has no "No icon".

  const ICON_PICKER_STEP = 240;
  const tileHeadNativeTitle = typeof HTMLTextAreaElement === 'function'
    ? Object.getOwnPropertyDescriptor(HTMLTextAreaElement.prototype, 'value') : null;
  const tileHeadNativeInput = typeof HTMLInputElement === 'function'
    ? Object.getOwnPropertyDescriptor(HTMLInputElement.prototype, 'value') : null;
  let mdiIconNames = null;
  let mdiIconFetch = null;
  let iconPickerPopover = null;
  let iconPickerOpen = null;  // {tab, input, button, rule, query, matches, shown, active, state}

  function fetchMdiIconNames() {
    if (mdiIconNames) return Promise.resolve(mdiIconNames);
    if (!mdiIconFetch) {
      mdiIconFetch = fetch('/api/mdi_icons')
        .then(res => {
          if (!res.ok) throw new Error('MDI icons HTTP ' + res.status);
          return res.text();
        })
        .then(text => {
          mdiIconNames = text.split('\n').map(name => name.trim()).filter(Boolean);
          return mdiIconNames;
        })
        .finally(() => { mdiIconFetch = null; });
    }
    return mdiIconFetch;
  }

  // ---- Title: one line, two at most ----

  function syncTileTitleRows(textarea) {
    textarea?.classList.toggle('two', String(textarea.value || '').includes('\n'));
  }

  function tileHeadTab(element) {
    return String(element?.id || '').replace(/_tile_(icon|icon_picker|title|title_auto)$/, '');
  }

  // ---- Title: Auto = the entity's name from Home Assistant ----

  function tileEntityName(tab) {
    const entity = document.querySelector('#' + tab + '_tile_entity_slot input[data-entity-picker]');
    return entity && entity.value && typeof entityPickerName === 'function' ? entityPickerName(entity) : '';
  }

  // The name Auto puts in: the entity's, or a fixed one (Home's head title:
  // "Home" in the panel's language, data-auto-title).
  function tileAutoTitle(tab) {
    return document.getElementById(tab + '_tile_title_auto')?.dataset.autoTitle || tileEntityName(tab);
  }

  // Auto lights while the title is the entity's name: choosing an entity or
  // the switch puts the name in, typing turns it off. The title stays a plain
  // stored title, so nothing new is saved.
  function syncTileTitleAuto(tab) {
    const button = document.getElementById(tab + '_tile_title_auto');
    const title = document.getElementById(tab + '_tile_title');
    if (!button || !title) return;
    const name = tileAutoTitle(tab);
    const on = !!name && title.value === normalizeTileTitle(name);
    button.classList.toggle('on', on);
    button.setAttribute('aria-pressed', on ? 'true' : 'false');
    button.disabled = !name;
  }

  // ---- Icon button ----

  // The icon the tile shows without a choice of its own: its entity's icon,
  // else the icon its preview draws (type defaults such as a folder).
  function tileAutomaticIcon(tab) {
    // A fixed one (Home's head: the house, data-auto-icon).
    const fixed = document.getElementById(tab + '_tile_icon')?.dataset.autoIcon;
    if (fixed) return fixed;
    const entity = document.querySelector('#' + tab + '_tile_entity_slot input[data-entity-picker]');
    const entry = entity && entity.value && typeof entityPickerEntryFor === 'function'
      ? entityPickerEntryFor(entity, entity.value) : null;
    if (entry && entry.icon) return entry.icon;
    const preview = document.getElementById(tab + '-tile-' + currentTileIndex)?.querySelector('.tile-icon');
    const drawn = Array.from(preview?.classList || []).find(name => name.startsWith('mdi-'));
    return drawn ? drawn.substring(4) : 'shape-outline';
  }

  function renderTileIconButton(tab) {
    const input = document.getElementById(tab + '_tile_icon');
    const button = document.getElementById(tab + '_tile_icon_picker');
    if (!input || !button) return;
    const raw = String(input.value || '').trim();
    const none = isExplicitlyDisabledValue(raw);
    const icon = none ? 'cancel' : (normalizeMdiIconName(raw) || tileAutomaticIcon(tab));
    button.innerHTML = '<i class="mdi mdi-' + escapeHtml(icon) + '"></i>';
    button.classList.toggle('none', none);
    button.title = none ? t('iconPickerNone') : raw ? normalizeMdiIconName(raw) : t('iconPickerAuto');
  }

  // Also after names and icons of entities arrived from the Bridge.
  function refreshTileIconButtons(tab) {
    const selector = tab ? '#' + tab + '_tile_icon' : 'input[data-tile-icon]';
    document.querySelectorAll(selector).forEach(input => {
      renderTileIconButton(tileHeadTab(input));
      syncTileTitleAuto(tileHeadTab(input));
    });
  }

  // Programmatic loads (tile, draft, paste, import) redraw the head.
  function attachTileHead(element) {
    if (!element || Object.prototype.hasOwnProperty.call(element, 'value')) return;
    const title = element.tagName === 'TEXTAREA';
    const native = title ? tileHeadNativeTitle : tileHeadNativeInput;
    if (!native) return;
    Object.defineProperty(element, 'value', {
      configurable: true,
      get() { return native.get.call(this); },
      set(value) {
        native.set.call(this, value);
        if (title) {
          syncTileTitleRows(this);
          syncTileTitleAuto(tileHeadTab(this));
        } else {
          renderTileIconButton(tileHeadTab(this));
        }
      }
    });
    if (title) {
      syncTileTitleRows(element);
      syncTileTitleAuto(tileHeadTab(element));
    } else {
      renderTileIconButton(tileHeadTab(element));
    }
  }

  function setupTileHeads(root) {
    (root || document).querySelectorAll?.('input[data-tile-icon], textarea.tile-title-input').forEach(attachTileHead);
  }

  // ---- Icon list ----

  function iconPickerChoose(value) {
    const open = iconPickerOpen;
    if (!open) return;
    const input = document.getElementById(open.input);
    closeIconPicker(true);
    if (!input || iconPickerCurrent(open) === value) return;
    input.value = value;
    input.dispatchEvent(new Event('input', { bubbles: true }));
  }

  function iconPickerCurrent(open) {
    const shown = open.button?.dataset.iconValue;
    const raw = String(shown ?? document.getElementById(open.input)?.value ?? '').trim();
    return (!open.rule || open.entry) && isExplicitlyDisabledValue(raw) ? 'none' : normalizeMdiIconName(raw);
  }

  function iconPickerCellsHtml(from, to) {
    const open = iconPickerOpen;
    const current = iconPickerCurrent(open);
    let html = '';
    for (let index = from; index < to; index++) {
      const name = open.matches[index];
      html += '<button type="button" class="icon-picker-cell' + (name === current ? ' selected' : '') +
        (index === open.active ? ' active' : '') + '" data-icon="' + escapeHtml(name) + '" data-index="' + index +
        '" title="' + escapeHtml(name) + '"><i class="mdi mdi-' + escapeHtml(name) + '"></i></button>';
    }
    return html;
  }

  function renderIconPickerList() {
    const open = iconPickerOpen;
    const list = iconPickerPopover?.querySelector('.icon-picker-list');
    if (!open || !list) return;
    const current = iconPickerCurrent(open);
    const choice = (value, icon, name, hint) =>
      '<button type="button" class="icon-picker-choice' + (current === value ? ' selected' : '') + '" data-icon="' +
      value + '"><span class="entity-picker-icon"><i class="mdi mdi-' + escapeHtml(icon) + '"></i></span>' +
      '<span class="entity-picker-text"><span class="entity-picker-name">' + escapeHtml(name) + '</span>' +
      '<span class="entity-picker-context">' + escapeHtml(hint) + '</span></span></button>';
    // Home's head always shows its circle: no "No icon" there, nor for a
    // rule, whose Automatic keeps the tile's own icon.
    // A Camera tile's entry has both, like a tile (types/camera/admin.js).
    // A message rule's icon (data-icon-always): Automatic or an icon, like Home.
    const none = (open.rule && !open.entry) || open.button?.dataset.iconAlways ||
      (!open.entry && document.getElementById(open.tab + '_tile_icon')?.dataset.autoIcon)
      ? '' : choice('none', 'cancel', t('iconPickerNone'), t('iconPickerNoneHint'));
    let html = open.query ? '' : '<div class="icon-picker-choices' + (none ? '' : ' single') + '">' +
      choice('', open.entry ? open.button.dataset.iconAuto : tileAutomaticIcon(open.tab), t('iconPickerAuto'),
        t(open.rule && !open.entry ? 'iconPickerRuleHint' : 'iconPickerAutoHint')) + none + '</div>';
    if (open.state === 'loading') {
      html += '<div class="entity-picker-loading"><div></div><div></div><div></div></div>';
    } else if (open.state === 'failed') {
      html += '<div class="entity-picker-state"><i class="mdi mdi-lan-disconnect"></i>' + escapeHtml(t('networkError')) +
        '<button type="button" class="btn icon-picker-retry">' + escapeHtml(t('entityPickerRetry')) + '</button></div>';
    } else if (!open.matches.length) {
      html += '<div class="entity-picker-state">' + escapeHtml(tf('iconPickerNoMatch', { query: open.query })) + '</div>';
    } else {
      html += '<div class="icon-picker-grid">' + iconPickerCellsHtml(0, open.shown) + '</div>';
    }
    list.innerHTML = html;
    iconPickerShowName();
  }

  // More icons as the list scrolls near its end.
  function growIconPickerList() {
    const open = iconPickerOpen;
    const grid = iconPickerPopover?.querySelector('.icon-picker-grid');
    if (!open || !grid || open.shown >= open.matches.length) return;
    const next = Math.min(open.matches.length, open.shown + ICON_PICKER_STEP);
    grid.insertAdjacentHTML('beforeend', iconPickerCellsHtml(open.shown, next));
    open.shown = next;
  }

  function iconPickerShowName(name) {
    const footer = iconPickerPopover?.querySelector('.icon-picker-name');
    const open = iconPickerOpen;
    if (!footer || !open) return;
    footer.textContent = name || open.matches[open.active] || ' ';
  }

  function filterIconPicker() {
    const open = iconPickerOpen;
    const words = open.query.toLowerCase().split(/\s+/).filter(Boolean);
    open.matches = (mdiIconNames || []).filter(name => words.every(word => name.includes(word)));
    open.shown = Math.min(open.matches.length, ICON_PICKER_STEP);
    // A search marks its first match for Enter; without one only the chosen
    // icon is marked.
    open.active = open.query ? 0 : -1;
    if (!open.query) {
      const current = open.matches.indexOf(iconPickerCurrent(open));
      if (current >= 0) {
        open.active = current;
        open.shown = Math.min(open.matches.length, Math.max(open.shown, current + ICON_PICKER_STEP));
      }
    }
  }

  function loadIconPicker() {
    const open = iconPickerOpen;
    if (!open) return;
    open.state = mdiIconNames ? 'ready' : 'loading';
    if (mdiIconNames) filterIconPicker();
    renderIconPickerList();
    if (mdiIconNames) return;
    fetchMdiIconNames()
      .then(() => {
        if (iconPickerOpen !== open) return;
        open.state = 'ready';
        filterIconPicker();
        renderIconPickerList();
      })
      .catch(() => {
        if (iconPickerOpen !== open) return;
        open.state = 'failed';
        renderIconPickerList();
      });
  }

  function placeIconPicker() {
    const open = iconPickerOpen;
    // The tile head's row, or a rule's section across the panel at the
    // height of its button.
    const row = !open ? null : open.entry ? open.button?.closest('.tile-head-row')
      : open.rule ? open.button?.closest('.icon-color-section')
      : document.getElementById(open.tab + '_tile_title')?.closest('.tile-head-row');
    if (!row || !iconPickerPopover) return;
    const pop = iconPickerPopover;
    if (window.innerWidth <= 560) {
      pop.classList.add('sheet');
      pop.style.left = pop.style.top = pop.style.width = pop.style.maxHeight = '';
      return;
    }
    pop.classList.remove('sheet');
    const across = row.getBoundingClientRect();
    const own = open.rule && !open.entry ? open.button.getBoundingClientRect() : across;
    // Never wider than the tile panel's list (user 2026-12-09: across a
    // whole settings card it was far too wide): in a wider row it ends at
    // its button's right edge.
    const width = Math.min(across.width, 440);
    const edge = open.button ? open.button.getBoundingClientRect().right : across.right;
    const left = width < across.width ? Math.max(across.left, Math.min(edge, across.right) - width) : across.left;
    const rect = { left, width, top: own.top, bottom: own.bottom };
    const below = window.innerHeight - rect.bottom - 12;
    const above = rect.top - 12;
    const up = below < 300 && above > below;
    const height = Math.min(460, Math.max(180, up ? above : below));
    pop.style.left = rect.left + 'px';
    pop.style.width = rect.width + 'px';
    pop.style.maxHeight = height + 'px';
    pop.style.top = (up ? Math.max(8, rect.top - 6 - Math.min(height, pop.offsetHeight || height)) : rect.bottom + 6) + 'px';
  }

  // `button`: a rule's icon button (data-icon-input); without one the tile
  // head's picker.
  function openIconPicker(tab, button = null) {
    closeIconPicker(false);
    if (typeof closeEntityPicker === 'function') closeEntityPicker(false);
    if (!iconPickerPopover) {
      iconPickerPopover = document.createElement('div');
      iconPickerPopover.className = 'icon-picker-popover';
      iconPickerPopover.innerHTML = '<div class="icon-picker-search"><i class="mdi mdi-magnify"></i>' +
        '<input type="search" autocomplete="off" spellcheck="false"></div>' +
        '<div class="icon-picker-list" role="listbox"></div><div class="icon-picker-name"> </div>';
      document.body.appendChild(iconPickerPopover);
    }
    const search = iconPickerPopover.querySelector('input');
    search.value = '';
    search.placeholder = t('iconPickerSearch');
    const rule = !!button;
    if (!button) button = document.getElementById(tab + '_tile_icon_picker');
    iconPickerOpen = { tab, input: rule ? button.dataset.iconInput : tab + '_tile_icon', button, rule,
      entry: !!button?.dataset.iconEntry, query: '', matches: [], shown: 0, active: 0, state: 'loading' };
    button?.classList.add('open');
    button?.setAttribute('aria-expanded', 'true');
    iconPickerPopover.classList.add('open');
    iconPickerPopover.querySelector('.icon-picker-list').scrollTop = 0;
    loadIconPicker();
    placeIconPicker();
    iconPickerPopover.querySelector('.icon-picker-cell.active')?.scrollIntoView({ block: 'nearest' });
    search.focus();
  }

  function closeIconPicker(focusButton) {
    const open = iconPickerOpen;
    if (!open) return;
    iconPickerOpen = null;
    iconPickerPopover?.classList.remove('open');
    const button = open.button;
    button?.classList.remove('open');
    button?.setAttribute('aria-expanded', 'false');
    if (focusButton) button?.focus();
  }

  function moveIconPickerActive(step) {
    const open = iconPickerOpen;
    const grid = iconPickerPopover?.querySelector('.icon-picker-grid');
    if (!open || !grid || !open.matches.length) return;
    const next = Math.max(0, Math.min(open.matches.length - 1, open.active + step));
    while (next >= open.shown) growIconPickerList();
    grid.querySelector('.icon-picker-cell.active')?.classList.remove('active');
    open.active = next;
    const cell = grid.querySelector('[data-index="' + next + '"]');
    cell?.classList.add('active');
    cell?.scrollIntoView({ block: 'nearest' });
    iconPickerShowName();
  }

  document.addEventListener('click', event => {
    const target = event.target;
    const auto = target?.closest?.('.tile-title-auto');
    if (auto) {
      // Off: the entity's name comes back like typed (preview, draft, save).
      const tab = tileHeadTab(auto);
      const title = document.getElementById(tab + '_tile_title');
      const name = tileAutoTitle(tab);
      if (title && name && !auto.classList.contains('on')) {
        title.value = normalizeTileTitle(name);
        title.dispatchEvent(new Event('input', { bubbles: true }));
      }
      return;
    }
    const button = target?.closest?.('.tile-icon-picker:not([data-icon-input])');
    if (button) {
      const tab = tileHeadTab(button);
      if (iconPickerOpen?.button === button) closeIconPicker(true);
      else openIconPicker(tab);
      return;
    }
    const ruleButton = target?.closest?.('button[data-icon-input]');
    if (ruleButton) {
      const tab = ruleButton.closest('[data-tab]')?.dataset.tab || '';
      if (typeof closeEntityPicker === 'function') closeEntityPicker(false);
      if (iconPickerOpen?.button === ruleButton) closeIconPicker(true);
      else if (tab) openIconPicker(tab, ruleButton);
      return;
    }
    if (!iconPickerOpen) return;
    if (!target?.closest?.('.icon-picker-popover')) {
      closeIconPicker(false);
      return;
    }
    const choice = target.closest('[data-icon]');
    if (choice) iconPickerChoose(choice.dataset.icon);
    else if (target.closest('.icon-picker-retry')) loadIconPicker();
  });

  document.addEventListener('mouseover', event => {
    const cell = iconPickerOpen && event.target?.closest?.('.icon-picker-cell');
    if (cell) iconPickerShowName(cell.dataset.icon);
  });

  document.addEventListener('input', event => {
    const target = event.target;
    if (target?.classList?.contains('tile-title-input')) {
      syncTileTitleRows(target);
      syncTileTitleAuto(tileHeadTab(target));
    }
    if (!iconPickerOpen || !target?.closest?.('.icon-picker-search')) return;
    iconPickerOpen.query = target.value;
    if (iconPickerOpen.state === 'ready') filterIconPicker();
    renderIconPickerList();
  });

  document.addEventListener('keydown', event => {
    const target = event.target;
    // A third line is blocked; pasted lines join the second line
    // (normalizeTileTitle in the live editor).
    if (event.key === 'Enter' && target?.classList?.contains('tile-title-input') &&
        String(target.value || '').includes('\n')) {
      event.preventDefault();
      return;
    }
    if (!iconPickerOpen || !target?.closest?.('.icon-picker-search')) return;
    const grid = iconPickerPopover.querySelector('.icon-picker-grid');
    const first = grid?.querySelector('.icon-picker-cell');
    let columns = 1;
    if (first) {
      const top = first.offsetTop;
      columns = Array.from(grid.children).findIndex(cell => cell.offsetTop !== top);
      if (columns <= 0) columns = grid.children.length || 1;
    }
    const steps = { ArrowRight: 1, ArrowLeft: -1, ArrowDown: columns, ArrowUp: -columns };
    if (steps[event.key]) {
      event.preventDefault();
      moveIconPickerActive(steps[event.key]);
    } else if (event.key === 'Enter') {
      event.preventDefault();
      const name = iconPickerOpen.matches[iconPickerOpen.active];
      if (name) iconPickerChoose(name);
    } else if (event.key === 'Escape') {
      event.preventDefault();
      closeIconPicker(true);
    } else if (event.key === 'Tab') {
      closeIconPicker(false);
    }
  });

  // The open list follows its row once per frame while the page scrolls or
  // the window is resized; scrolling the list itself loads more icons.
  const placeIconPickerSoon = perFrame(placeIconPicker);
  window.addEventListener('resize', perFrame(placeIconPicker));
  document.addEventListener('scroll', event => {
    if (!iconPickerOpen) return;
    const list = event.target?.closest?.('.icon-picker-list');
    if (list) {
      if (list.scrollTop + list.clientHeight > list.scrollHeight - 200) growIconPickerList();
    } else if (!event.target?.closest?.('.icon-picker-popover')) {
      placeIconPickerSoon();
    }
  }, true);

  // Rows of choices (Icon color, Tile color) span the panel in equal parts;
  // every label stays on one line, the font steps down from 12 px to 10 px
  // at most until nothing overflows.
  const choiceRowObserver = typeof ResizeObserver === 'function'
    ? new ResizeObserver(entries => entries.forEach(entry => fitChoiceRow(entry.target))) : null;

  function fitChoiceRow(row) {
    if (!row || !row.offsetWidth) return;
    const buttons = Array.from(row.querySelectorAll('button'));
    buttons.forEach(button => { button.style.fontSize = ''; });
    row.style.gridAutoColumns = '';
    const shown = buttons.filter(button => button.offsetWidth);
    const overflows = () => shown.some(button => button.scrollWidth > button.clientWidth + 0.5);
    for (let size = 11.5; size >= 10 && overflows(); size -= 0.5) {
      shown.forEach(button => { button.style.fontSize = size + 'px'; });
    }
    // Still too narrow (a long label beside the row in a narrow panel): the
    // short choices give their spare room to the long one.
    if (overflows()) row.style.gridAutoColumns = 'auto';
  }

  function fitChoiceRows(tab) {
    for (const suffix of ['_tile_icon_color_modes', '_tile_color_modes']) {
      fitChoiceRow(document.getElementById(tab + suffix));
    }
  }

  function observeChoiceRows(root) {
    if (!choiceRowObserver) return;
    (root || document).querySelectorAll?.('.choice-row').forEach(row => choiceRowObserver.observe(row));
  }

  // The Type list opens down from the head; keep it inside the panel.
  function fitTileTypePicker(event) {
    const select = event.target;
    if (!select?.matches?.('.tile-head-top select')) return;
    const panel = select.closest('.tile-settings')?.getBoundingClientRect();
    if (!panel) return;
    const room = Math.round(panel.bottom - select.getBoundingClientRect().bottom - 12);
    select.style.setProperty('--picker-room', Math.max(160, room) + 'px');
  }
  document.addEventListener('pointerdown', fitTileTypePicker, true);
  document.addEventListener('focusin', fitTileTypePicker);

  // A newly chosen entity brings its icon to the button and its name (Auto).
  document.addEventListener('change', event => {
    const slot = event.target?.closest?.('.tile-entity-slot');
    if (!slot) return;
    const tab = slot.id.replace(/_tile_entity_slot$/, '');
    renderTileIconButton(tab);
    syncTileTitleAuto(tab);
  });

  document.addEventListener('DOMContentLoaded', () => {
    setupTileHeads(document);
    observeChoiceRows(document);
    if (typeof MutationObserver !== 'function') return;
    new MutationObserver(records => {
      for (const record of records) {
        for (const node of record.addedNodes) {
          if (node.nodeType !== 1) continue;
          if (node.matches?.('input[data-tile-icon], textarea.tile-title-input')) attachTileHead(node);
          else if (node.querySelector?.('input[data-tile-icon], textarea.tile-title-input')) setupTileHeads(node);
          if (node.matches?.('.choice-row')) observeChoiceRows(node.parentNode);
          else observeChoiceRows(node);
        }
      }
    }).observe(document.body, { childList: true, subtree: true });
  });
