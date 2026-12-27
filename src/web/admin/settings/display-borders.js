
  let normalTileBordersSaveSequence = 0;
  function applyNormalTileBordersPreview(enabled) {
    document.querySelectorAll('.normal-tile-border-toggle').forEach(input => {
      input.checked = !!enabled;
    });
    document.querySelectorAll('.tile-grid:not(.screensaver-tile-grid)').forEach(grid => {
      grid.classList.toggle('tiles-bordered', !!enabled);
    });
  }
  async function saveNormalTileBorders(enabled) {
    const wanted = !!enabled;
    const previous = !wanted;
    const sequence = ++normalTileBordersSaveSequence;
    applyNormalTileBordersPreview(wanted);
    try {
      const response = await fetch('/api/display/tile-borders', {
        method: 'POST',
        headers: {'Content-Type': 'application/x-www-form-urlencoded'},
        body: 'enabled=' + (wanted ? '1' : '0')
      });
      if (!response.ok) throw new Error('HTTP ' + response.status);
    } catch (error) {
      if (sequence !== normalTileBordersSaveSequence) return;
      applyNormalTileBordersPreview(previous);
      showNotification(t('networkErrorSave'), false);
    }
  }

// The head bar's time and the pages' overview on its dots (Global tab
// "Kopfleiste", every grid page's copy kept in step), saved at once.
async function saveHeadSwitch(part, enabled) {
  const show = value => {
    document.querySelectorAll('.head-bar-' + part).forEach(box => { box.checked = value; });
    if (part === 'clock') {
      document.querySelectorAll('.head-bar-preview .head-time').forEach(time => time.classList.toggle('is-off', !value));
    }
  };
  show(!!enabled);
  try {
    const response = await fetch('/api/display/head', {
      method: 'POST',
      headers: {'Content-Type': 'application/x-www-form-urlencoded'},
      body: 'part=' + encodeURIComponent(part) + '&enabled=' + (enabled ? '1' : '0')
    });
    if (!response.ok) throw new Error('HTTP ' + response.status);
  } catch (error) {
    show(!enabled);
    showNotification(t('networkErrorSave'), false);
  }
}

// The gear in Home's head with a bar layout (a Settings tile option): saved
// at once, the preview's head follows.
async function saveHeadGear(enabled) {
  const show = value => {
    document.querySelectorAll('.settings-head-gear').forEach(box => { box.checked = value; });
    document.querySelectorAll('.head-bar-preview .head-gear').forEach(gear => gear.classList.toggle('is-off', !value));
  };
  show(!!enabled);
  try {
    const response = await fetch('/api/display/head-gear', {
      method: 'POST',
      headers: {'Content-Type': 'application/x-www-form-urlencoded'},
      body: 'enabled=' + (enabled ? '1' : '0')
    });
    if (!response.ok) throw new Error('HTTP ' + response.status);
  } catch (error) {
    show(!enabled);
    showNotification(t('networkErrorSave'), false);
  }
}

// Home's own title and icon in its head (the head bar tab, user 2026-10-13):
// Auto is "Home" in the panel's language and the house, stored empty. Every
// grid page's copy and Home's head previews follow; the title is saved after
// a short pause, an icon at once.
let homeHeadSaveTimer = 0;
function homeHeadState(tab) {
  const autoTitle = document.getElementById(tab + '_head_tile_title_auto')?.dataset.autoTitle || '';
  const typed = String(document.getElementById(tab + '_head_tile_title')?.value || '').replace(/\s+/g, ' ').trim();
  const title = typed === autoTitle ? '' : typed;
  const icon = normalizeMdiIconName(String(document.getElementById(tab + '_head_tile_icon')?.value || ''));
  return {title, icon, shownTitle: title || autoTitle, shownIcon: icon || 'home'};
}
function showHomeHead(state, tab) {
  document.querySelectorAll('textarea.home-head-title').forEach(field => {
    if (field.id !== tab + '_head_tile_title' && field.value !== state.shownTitle) field.value = state.shownTitle;
  });
  document.querySelectorAll('input.home-head-icon').forEach(field => {
    if (field.value !== state.icon) field.value = state.icon;
  });
  document.querySelectorAll('.head-bar-preview.home-head').forEach(head => {
    const title = head.querySelector('.head-title');
    if (title) title.textContent = state.shownTitle;
    const icon = head.querySelector('.head-disc > i');
    if (icon) icon.className = 'mdi mdi-' + state.shownIcon;
  });
}
async function saveHomeHead(state) {
  try {
    const response = await fetch('/api/display/home-head', {
      method: 'POST',
      headers: {'Content-Type': 'application/x-www-form-urlencoded'},
      body: 'title=' + encodeURIComponent(state.title) + '&icon=' + encodeURIComponent(state.icon)
    });
    if (!response.ok) throw new Error('HTTP ' + response.status);
  } catch (error) {
    showNotification(t('networkErrorSave'), false);
  }
}
document.addEventListener('input', event => {
  const field = event.target;
  const title = field?.classList?.contains('home-head-title');
  if (!title && !field?.classList?.contains('home-head-icon')) return;
  // One line: a pasted line break becomes a space.
  if (title && field.value.includes('\n')) field.value = field.value.replace(/\s*\n\s*/g, ' ');
  const tab = field.id.replace(/_head_tile_(title|icon)$/, '');
  const state = homeHeadState(tab);
  showHomeHead(state, tab);
  clearTimeout(homeHeadSaveTimer);
  homeHeadSaveTimer = setTimeout(() => saveHomeHead(state), title ? 600 : 0);
});
document.addEventListener('keydown', event => {
  if (event.key === 'Enter' && event.target?.classList?.contains('home-head-title')) event.preventDefault();
});
// An emptied title shows Auto's name again when the field is left.
document.addEventListener('change', event => {
  const field = event.target;
  if (!field?.classList?.contains('home-head-title')) return;
  const shown = homeHeadState(field.id.replace(/_head_tile_title$/, '')).shownTitle;
  if (field.value !== shown) field.value = shown;
});

// A layout (grid_layout.h) is read at boot: the layout window restarts the
// panel after choosing one.
function restartPanelForLayout() {
  const restartForm = document.getElementById('admin_restart_form');
  // form.submit() cannot carry the CSRF header a password-protected panel
  // requires (hardware/editor.js restartHardwareIoNow).
  if (restartForm && !window.HomeTilesAuth?.csrfToken()) {
    window.setTimeout(() => restartForm.submit(), 100);
    return;
  }
  fetch('/restart', {method: 'POST'}).catch(() => {}).finally(() => {
    window.setTimeout(() => window.location.assign('/'), 300);
  });
}
// The head bar preview's time (web_admin_html.cpp), from the browser clock
// in the panel's 12/24-hour format.
function refreshHeadBarTime() {
  const now = new Date();
  document.querySelectorAll('.head-bar-preview .head-time').forEach(el => {
    let hour = now.getHours();
    // The panel's format (PANEL_TIME_FORMAT follows a change, localization.js).
    const hour12 = typeof PANEL_TIME_FORMAT === 'number' ? PANEL_TIME_FORMAT === 2 : el.dataset.hour12 === '1';
    if (hour12) hour = hour % 12 || 12;
    const text = String(hour).padStart(2, '0') + ':' + String(now.getMinutes()).padStart(2, '0');
    // Fixed-width digits like the panel's head (tabular_digits).
    if (typeof setClockDigits === 'function') setClockDigits(el, text);
    else el.textContent = text;
  });
}
// The layout window shows the head with any layout.
if (typeof window !== 'undefined' && window.setInterval) {
  window.setInterval(refreshHeadBarTime, 30000);
}

// The fixed Circle strength (icon_glow::kDefault, user 2026-10-11: no circle
// settings): previews read the root variable --icon-glow-pct.
function currentIconGlow() {
  const raw = String(getComputedStyle(document.documentElement).getPropertyValue('--icon-glow-pct')).trim();
  const value = Number(raw);
  return raw !== '' && Number.isFinite(value) ? value : 25;
}
// The theme (ui_theme.h): the panel switches while running; every grid's
// field shows the saved choice.
let themeSaveSequence = 0;
let themeChosen = null;
let themeSaveBusy = 0;
// The preview follows the theme at once: the roles (--pv-*) switch with
// html[data-panel-theme], and what the script computes from them (circles,
// tints, readable icons, bars, the head circle) is computed again.
function applyPanelThemePreview(theme) {
  document.documentElement.dataset.panelTheme = theme === '1' ? 'light' : 'dark';
  const glow = currentIconGlow();
  const parse = hex => /^#[0-9a-f]{6}$/i.test(hex) ? [1, 3, 5].map(i => parseInt(hex.slice(i, i + 2), 16)) : null;
  const card = parse(panelVar('--tile-card', '')) || [26, 26, 26];
  // The neutral circle for tiles the script does not tint (web_admin_styles).
  const disc = toneFill(card, [255, 255, 255], false, glow, false);
  document.documentElement.style.setProperty('--icon-disc-bg',
    'rgba(' + disc.discColor.join(',') + ',' + (disc.discOpa / 255).toFixed(3) + ')');
  // The head's circle: the gear's circle over the screen (light) or the tile
  // color (dark), like home_bar.cpp.
  const headBase = panelLight() ? (panelRole('screen') || card) : card;
  document.documentElement.style.setProperty('--head-disc-color',
    toneHex(toneFill(headBase, [0x9E, 0x9E, 0x9E], false, glow, false).disc));
  tileDataLoadedTabs.forEach(tab => {
    getTilesData(tab).forEach((tile, index) => { if (tile) renderTileFromData(tab, index, tile, sensorMetaCache); });
  });
  // The parked Settings tile keeps its card color from its last render: draw
  // it again in the new theme (settings/access.js).
  const parked = document.getElementById('settingsHiddenTile');
  if (parked && typeof renderSettingsHiddenSlot === 'function') renderSettingsHiddenSlot(parked.dataset.hidden === '1');
  document.querySelectorAll('.tile').forEach(tile => applyIconDiscTint(tile));
  if (typeof currentTileTab === 'string' && currentTileTab) updateTilePreview(currentTileTab);
}
// Automatic ('2', theme_schedule.h) shows what the panel picked for the time
// of day: the answer's "effective" theme.
function shownPanelTheme() {
  return document.documentElement.dataset.panelTheme === 'light' ? '1' : '0';
}
// The design's segmented choice in every Global tab (web_admin_html.cpp).
function showThemeChoice(theme, scope = document) {
  scope.querySelectorAll('.global-theme [data-theme]').forEach(button => {
    const active = button.dataset.theme === theme;
    button.classList.toggle('active', active);
    button.setAttribute('aria-pressed', active ? 'true' : 'false');
  });
}
async function saveTheme(value) {
  const theme = ['0', '1', '2'].includes(String(value)) ? String(value) : '0';
  const previous = themeChosen !== null ? themeChosen
    : (document.querySelector('.global-theme [data-theme].active')?.dataset.theme || shownPanelTheme());
  const previousShown = shownPanelTheme();
  themeChosen = theme;
  showThemeChoice(theme);
  if (theme !== '2') applyPanelThemePreview(theme);
  const sequence = ++themeSaveSequence;
  ++themeSaveBusy;
  try {
    const response = await fetch('/api/display/theme', {
      method: 'POST',
      headers: {'Content-Type': 'application/x-www-form-urlencoded'},
      body: 'theme=' + theme
    });
    if (!response.ok) throw new Error('HTTP ' + response.status);
    const answer = await response.json().catch(() => null);
    if (sequence !== themeSaveSequence) return;
    const shown = String(answer?.effective ?? (theme === '2' ? previousShown : theme));
    if (shown !== shownPanelTheme()) applyPanelThemePreview(shown === '1' ? '1' : '0');
  } catch (error) {
    if (sequence !== themeSaveSequence) return;
    themeChosen = previous;
    showThemeChoice(previous);
    if (previousShown !== shownPanelTheme()) applyPanelThemePreview(previousShown);
    showNotification(t('networkErrorSave'), false);
  } finally {
    --themeSaveBusy;
  }
}
// A design chosen on the panel (Settings > Display, the setup) or Automatic
// turning at dusk (user 2026-10-14: the page kept the old one): the poll
// (localization.js) brings the stored choice and the shown look, the fields
// and the previews follow. Not while this page saves one itself.
function applyPanelThemeFromDevice(stored, shown) {
  const theme = String(stored);
  if (themeSaveBusy || !['0', '1', '2'].includes(theme)) return;
  if (document.querySelector('.global-theme [data-theme].active')?.dataset.theme !== theme) {
    themeChosen = theme;
    showThemeChoice(theme);
  }
  const look = String(shown) === '1' ? '1' : '0';
  if (look !== shownPanelTheme()) applyPanelThemePreview(look);
}
function syncGlobalDisplayControls(tabEl) {
  if (themeChosen !== null) showThemeChoice(themeChosen, tabEl);
}
