
  // Timer tile (types/timer, type 30): the shared fields (title, icon, icon
  // colors) and the preset's length (timer_length in seconds, kept in
  // sensor_gauge_min; 0 = a link tile, timer_preset.h), entered like the
  // panel's Timer tab in hours, minutes and seconds.
  const TIMER_MAX_SECONDS = 24 * 3600;
  const TIMER_LENGTH_FIELDS = ['_timer_hours', '_timer_minutes', '_timer_seconds'];
  // The timer amber (timer_ui::kAmber): the icon's color without an own one.
  const TIMER_PREVIEW_AMBER = '#F5A524';

  // The three fields' seconds: an empty field counts 0, all empty is a link
  // tile; anything but one or two digits is no length (NaN).
  function timerLengthFromParts(hours, minutes, seconds) {
    const part = value => {
      const text = String(value ?? '').trim();
      return /^\d{1,2}$/.test(text) ? Number(text) : (text ? NaN : 0);
    };
    const total = part(hours) * 3600 + part(minutes) * 60 + part(seconds);
    return Number.isFinite(total) ? Math.min(total, TIMER_MAX_SECONDS) : NaN;
  }

  function timerLengthSeconds(tab) {
    const values = TIMER_LENGTH_FIELDS.map(field => document.getElementById(tab + field)?.value);
    return timerLengthFromParts(...values);
  }

  // The fields for a stored length: "0", "07", "00"; all empty for a link tile.
  function timerLengthParts(seconds) {
    const total = Math.min(Math.floor(Number(seconds) || 0), TIMER_MAX_SECONDS);
    if (total <= 0) return ['', '', ''];
    const two = value => String(value).padStart(2, '0');
    return [String(Math.floor(total / 3600)), two(Math.floor(total / 60) % 60), two(total % 60)];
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
    const parts = timerLengthParts(data ? data.sensor_gauge_min : 0);
    TIMER_LENGTH_FIELDS.forEach((field, i) => {
      const input = document.getElementById(tab + field);
      if (input) input.value = parts[i];
    });
  }

  function saveTimerFields(tab, formData) {
    saveIconColorFields(tab, formData);
    const seconds = timerLengthSeconds(tab);
    formData.append('timer_length', String(Number.isFinite(seconds) ? seconds : 0));
  }

  function resetTimerFields(tab) {
    resetIconColorFields(tab);
    for (const field of TIMER_LENGTH_FIELDS) {
      const input = document.getElementById(tab + field);
      if (input) input.value = '';
    }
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
