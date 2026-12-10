
  // Timer tile (types/timer, type 30): the shared fields (title, icon, icon
  // colors) and the preset's length (timer_length in seconds, kept in
  // sensor_gauge_min; empty = a link tile, timer_preset.h). The field takes
  // "7:00", "1:30:00" or minutes alone.
  const TIMER_MAX_SECONDS = 24 * 3600;
  // The timer amber (timer_ui::kAmber): the icon's color without an own one.
  const TIMER_PREVIEW_AMBER = '#F5A524';

  function timerLengthSeconds(text) {
    const value = String(text ?? '').trim();
    if (!value) return 0;
    const parts = value.split(':').map(part => part.trim());
    if (parts.length > 3 || parts.some(part => !/^\d{1,5}$/.test(part))) return NaN;
    const n = parts.map(Number);
    const seconds = n.length === 1 ? n[0] * 60 : (n.length === 2 ? n[0] * 60 + n[1] : n[0] * 3600 + n[1] * 60 + n[2]);
    return Math.min(seconds, TIMER_MAX_SECONDS);
  }

  // voice_timer::formatClock(): "7:00", "1:30:00"; empty for a link tile.
  function timerLengthText(seconds) {
    const total = Math.min(Math.floor(Number(seconds) || 0), TIMER_MAX_SECONDS);
    if (total <= 0) return '';
    const h = Math.floor(total / 3600), m = Math.floor(total / 60) % 60, s = total % 60;
    const two = value => String(value).padStart(2, '0');
    return h ? h + ':' + two(m) + ':' + two(s) : m + ':' + two(s);
  }

  function loadTimerFields(tab, data) {
    loadIconColorFields(tab, data);
    const length = document.getElementById(tab + '_timer_length');
    if (length) length.value = timerLengthText(data ? data.sensor_gauge_min : 0);
  }

  function saveTimerFields(tab, formData) {
    saveIconColorFields(tab, formData);
    const seconds = timerLengthSeconds(document.getElementById(tab + '_timer_length')?.value);
    formData.append('timer_length', String(Number.isFinite(seconds) ? seconds : 0));
  }

  function resetTimerFields(tab) {
    resetIconColorFields(tab);
    const length = document.getElementById(tab + '_timer_length');
    if (length) length.value = '';
  }

  function timerPreviewText(key, fallback) {
    return (typeof TIMER_I18N === 'object' && TIMER_I18N && TIMER_I18N[key]) || fallback;
  }

  function timerPreviewIcon(rawIcon, iconName) {
    if (iconName || isExplicitlyDisabledValue(rawIcon)) return iconName;
    return 'timer-outline';
  }

  // The tile's classes (renderer.cpp): a link tile like a Folder, a preset
  // tile with the Light tile's header (.switch-bar).
  function applyTimerPreviewLayout(tileElem, seconds) {
    if (!tileElem) return;
    const preset = Number(seconds) > 0;
    tileElem.classList.toggle('timer-link', !preset);
    tileElem.classList.toggle('timer-preset', preset);
    tileElem.classList.toggle('switch-bar', preset);
  }

  // The tile as the panel shows it without its timer running: the name
  // ("Timer" without a title) under the circle, or beside it over the length
  // with the bar saying Start.
  function timerPreviewHtml(title, seconds, titleId) {
    const name = String(title || '').trim() || timerPreviewText('defaultName', 'Timer');
    const nameHtml = typeof tileTitleHtml === 'function' ? tileTitleHtml(name) : escapeHtml(name);
    let html = '<div class="tile-title"' + (titleId ? ' id="' + escapeHtml(titleId) + '"' : '') + '>' + nameHtml + '</div>';
    if (!(Number(seconds) > 0)) return html;
    html += '<div class="tile-value tile-switch-state">' + escapeHtml(timerLengthText(seconds)) + '</div>';
    return html + '<div class="tile-switch"><i class="mdi mdi-play"></i><span>' +
      escapeHtml(timerPreviewText('start', 'Start')) + '</span></div>';
  }
