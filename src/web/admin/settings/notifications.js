  // Settings page "Notifications": where the panel's messages come from, its
  // own rules, their sound and how they ask for attention. The server renders
  // every field and label; this code fills in /api/notifications, saves each
  // change at once and draws the two lists (rules, current messages).
  const NOTIFY_MAX_RULES = 8;
  const NOTIFY_POLL_MS = 5000;
  let notifyState = null;
  let notifyBound = false;
  let notifyLoading = false;
  // -1: no rule is being edited; the rule count: a new one.
  let notifyEditing = -1;
  let notifySaveTimer = null;
  let notifySaveSequence = 0;
  let notifyPollTimer = null;

  function notifyEl(id) {
    return document.getElementById(id);
  }

  function notifyPageOpen() {
    return settingsTabActive() && activeSettingsPage === 'notifications';
  }

  // "HH:MM" <-> minutes of the day; -1: no time.
  function notifyMinutesToTime(minutes) {
    if (!Number.isInteger(minutes) || minutes < 0 || minutes >= 1440) return '';
    return String(Math.floor(minutes / 60)).padStart(2, '0') + ':' + String(minutes % 60).padStart(2, '0');
  }

  function notifyTimeToMinutes(text) {
    const match = /^(\d{1,2}):(\d{2})$/.exec(String(text || '').trim());
    if (!match) return -1;
    const minutes = Number(match[1]) * 60 + Number(match[2]);
    return minutes >= 0 && minutes < 1440 ? minutes : -1;
  }

  // An MDI name as the panel accepts it; '' when it is none.
  function notifyIconName(value) {
    const name = String(value || '').trim().toLowerCase().replace(/^mdi[:-]/, '');
    return /^[a-z0-9-]{1,48}$/.test(name) ? name : '';
  }

  function notifyAgeText(seconds) {
    const age = Math.max(0, Number(seconds) || 0);
    if (age < 60) return t('notifyAgeNow');
    if (age < 3600) return t('notifyAgeMinutes').replace('%d', String(Math.floor(age / 60)));
    if (age < 86400) return t('notifyAgeHours').replace('%d', String(Math.floor(age / 3600)));
    return t('notifyAgeDays').replace('%d', String(Math.floor(age / 86400)));
  }

  function notifyDelayText(seconds) {
    const select = notifyEl('notifyRuleDelay');
    const option = select ? Array.from(select.options).find(item => Number(item.value) === Number(seconds)) : null;
    return option ? option.textContent : '';
  }

  function notifyWhenText(when) {
    const select = notifyEl('notifyRuleWhen');
    const option = select ? Array.from(select.options).find(item => item.value === when) : null;
    return option ? option.textContent : String(when || '');
  }

  // One row like the status card's: disc, two lines, one round button.
  function notifyRow(icon, color, title, sub, buttonIcon, buttonLabel, onButton) {
    const row = document.createElement('div');
    row.className = 'msg-row';
    const disc = document.createElement('span');
    disc.className = 'msg-disc';
    if (/^[0-9a-fA-F]{6}$/.test(String(color || ''))) {
      disc.style.color = '#' + color;
      disc.style.background = 'color-mix(in srgb, #' + color + ' 30%, #1a1a1a)';
    }
    const glyph = document.createElement('i');
    glyph.className = 'mdi mdi-' + (notifyIconName(icon) || 'bell');
    disc.appendChild(glyph);
    const text = document.createElement('span');
    text.className = 'msg-text';
    const first = document.createElement('b');
    first.textContent = title;
    const second = document.createElement('span');
    second.textContent = sub;
    text.appendChild(first);
    text.appendChild(second);
    const button = document.createElement('button');
    button.type = 'button';
    button.className = 'msg-x';
    button.title = buttonLabel;
    button.setAttribute('aria-label', buttonLabel);
    const buttonGlyph = document.createElement('i');
    buttonGlyph.className = 'mdi mdi-' + buttonIcon;
    button.appendChild(buttonGlyph);
    button.addEventListener('click', onButton);
    row.appendChild(disc);
    row.appendChild(text);
    row.appendChild(button);
    return row;
  }

  function notifyEmptyRow(list) {
    const empty = document.createElement('div');
    empty.className = 'msg-empty';
    empty.textContent = t('notifyNone');
    list.appendChild(empty);
  }

  function renderNotifyRules() {
    const list = notifyEl('notifyRules');
    if (!list || !notifyState) return;
    const rules = notifyState.settings.rules;
    list.textContent = '';
    rules.forEach((rule, index) => {
      const parts = [rule.entity + ' ' + notifyWhenText(rule.when) + ' ' + rule.value];
      if (rule.for > 0) parts.push(notifyDelayText(rule.for));
      if (rule.sound) parts.push(t('notifyRuleSound'));
      // The message as the panel shows it, the condition beside it.
      const row = notifyRow(rule.icon || notifyEntityIcon(rule.entity), rule.color, rule.text, notifyAgeText(0),
        'pencil-outline', t('notifyRuleEdit'), () => openNotifyRule(index));
      row.classList.add('rule-row');
      const pill = document.createElement('div');
      pill.className = 'msg-pill';
      pill.appendChild(row.children[0]);
      pill.appendChild(row.children[0]);
      if (rule.fill && rule.color) {
        pill.style.background = 'color-mix(in srgb, #' + rule.color + ' 24%, #1a1a1a)';
        pill.style.borderColor = 'transparent';
        pill.firstElementChild.style.background = 'color-mix(in srgb, #' + rule.color + ' 42%, #1a1a1a)';
      }
      const when = document.createElement('div');
      when.className = 'rule-when';
      when.textContent = parts.filter(Boolean).join(' · ');
      row.insertBefore(when, row.firstChild);
      row.insertBefore(pill, when);
      list.appendChild(row);
    });
    list.hidden = rules.length === 0;
    const add = notifyEl('notifyRuleAdd');
    if (add) add.disabled = rules.length >= NOTIFY_MAX_RULES || notifyEditing >= 0;
  }

  function renderNotifyMessages() {
    const list = notifyEl('notifyMessages');
    if (!list || !notifyState) return;
    const messages = Array.isArray(notifyState.messages) ? notifyState.messages : [];
    list.textContent = '';
    const sources = [t('notifySourcePanel'), 'Home Assistant', t('notifySourceRule')];
    messages.forEach(message => {
      const source = sources[Number(message.src)] || sources[0];
      list.appendChild(notifyRow(message.icon, message.color, message.text,
        source + ' · ' + notifyAgeText(message.age), 'close', t('notifyRemove'),
        () => notifyAction('action=dismiss&id=' + encodeURIComponent(message.id))));
    });
    if (!messages.length) notifyEmptyRow(list);
    const clear = notifyEl('notifyClear');
    if (clear) clear.disabled = messages.length === 0;
  }

  function applyNotifyState(state) {
    if (!state || typeof state !== 'object' || !state.settings) return;
    if (!Array.isArray(state.settings.rules)) state.settings.rules = [];
    notifyState = state;
    const settings = state.settings;
    document.querySelectorAll('[data-notify]').forEach(field => {
      const key = field.dataset.notify;
      if (!key || !(key in settings)) return;
      if (field.type === 'checkbox') field.checked = !!settings[key];
      else if (field.type === 'time') field.value = notifyMinutesToTime(settings[key]);
      else field.value = String(settings[key]);
    });
    // A stored interval the list does not offer stays what it is.
    const every = notifyEl('notifyShakeEvery');
    if (every && every.value !== String(settings.shake_s)) {
      const option = document.createElement('option');
      option.value = String(settings.shake_s);
      option.textContent = t('notifySeconds').replace('%d', String(settings.shake_s));
      every.appendChild(option);
      every.value = option.value;
    }
    updateNotifyDependents();
    renderNotifyRules();
    renderNotifyMessages();
  }

  // What a switched-off option greys out, and the volume's number.
  function updateNotifyDependents() {
    const sound = notifyEl('notifySound');
    ['notifyChime', 'notifyListen', 'notifyVolume', 'notifyQuietFrom', 'notifyQuietTo'].forEach(id => {
      const field = notifyEl(id);
      if (field && sound) field.disabled = !sound.checked;
    });
    const shake = notifyEl('notifyShake');
    const every = notifyEl('notifyShakeEvery');
    if (shake && every) every.disabled = !shake.checked;
    const volume = notifyEl('notifyVolume');
    const shown = notifyEl('notifyVolumeValue');
    if (volume && shown) shown.textContent = volume.value + ' %';
    const rules = notifyEl('notifyRulesOn');
    const section = notifyEl('notifyRulesSection');
    if (rules && section) section.classList.toggle('is-off', !rules.checked);
  }

  // The page's fields into the settings object; the rules are edited apart.
  function readNotifyFields() {
    if (!notifyState) return;
    const settings = notifyState.settings;
    document.querySelectorAll('[data-notify]').forEach(field => {
      const key = field.dataset.notify;
      if (!key) return;
      if (field.type === 'checkbox') settings[key] = field.checked;
      else if (field.type === 'time') settings[key] = notifyTimeToMinutes(field.value);
      else settings[key] = Number(field.value);
    });
  }

  async function loadNotifications() {
    if (notifyLoading) return;
    notifyLoading = true;
    try {
      const response = await fetch('/api/notifications', {cache: 'no-store'});
      if (!response.ok) throw new Error('HTTP ' + response.status);
      const state = await response.json();
      // A change being typed or saved is newer than this answer.
      if (notifySaveTimer || notifyEditing >= 0) {
        if (notifyState) {
          notifyState.messages = state.messages;
          renderNotifyMessages();
        }
      } else {
        applyNotifyState(state);
      }
    } catch (error) {
      console.error('Notifications: load failed', error);
    } finally {
      notifyLoading = false;
    }
  }

  async function saveNotificationsNow() {
    clearTimeout(notifySaveTimer);
    notifySaveTimer = null;
    if (!notifyState) return false;
    const sequence = ++notifySaveSequence;
    try {
      const response = await fetch('/api/notifications', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify(notifyState.settings)
      });
      const state = await response.json().catch(() => ({}));
      if (!response.ok || !state.success) throw new Error('HTTP ' + response.status);
      if (sequence === notifySaveSequence && notifyEditing < 0) applyNotifyState(state);
      return true;
    } catch (error) {
      console.error('Notifications: save failed', error);
      showNotification(t('networkErrorSave'), false);
      if (sequence === notifySaveSequence) loadNotifications();
      return false;
    }
  }

  // Sliders and time fields fire often: one request after the last change.
  function saveNotificationsSoon() {
    readNotifyFields();
    updateNotifyDependents();
    clearTimeout(notifySaveTimer);
    notifySaveTimer = setTimeout(saveNotificationsNow, 400);
  }

  async function notifyAction(body) {
    try {
      const response = await fetch('/api/notifications/action', {
        method: 'POST',
        headers: {'Content-Type': 'application/x-www-form-urlencoded'},
        body
      });
      const state = await response.json().catch(() => ({}));
      if (!response.ok || !state.success) throw new Error('HTTP ' + response.status);
      if (notifyState) {
        notifyState.messages = state.messages;
        renderNotifyMessages();
      }
    } catch (error) {
      console.error('Notifications: action failed', error);
      showNotification(t('saveFailed'), false);
    }
  }

  // The entity's own icon as the picker knows it; '' without one. An entity
  // of no tile is asked for at the Bridge once, then list and button follow.
  function notifyEntityIcon(entity) {
    const input = notifyEl('notifyRuleEntity');
    if (!entity || !input) return '';
    entityPickerLearn(input.dataset.entityPicker, entity, () => {
      renderNotifyRules();
      updateNotifyIconButton();
    });
    return notifyIconName(entityPickerEntryFor(input, entity)?.icon);
  }

  // '' (automatic) or "RRGGBB".
  function notifyRuleColor() {
    return notifyEl('notifyRuleSwatch')?.classList.contains('own')
      ? notifyEl('notifyRuleColor').value.replace('#', '').toUpperCase() : '';
  }

  // The square shows the own color's dot, the palette while automatic; only
  // a color can fill the message.
  function setNotifyRuleColor(color) {
    const own = /^[0-9a-fA-F]{6}$/.test(String(color || ''));
    if (own) notifyEl('notifyRuleColor').value = '#' + color.toLowerCase();
    notifyEl('notifyRuleSwatch').classList.toggle('own', own);
    notifyEl('notifyRuleSwatch').querySelector('.rule-swatch-dot').style.background = own ? '#' + color : '';
    const fill = notifyEl('notifyRuleFill');
    fill.disabled = !own;
    if (!own) fill.checked = false;
    updateNotifyIconButton();
  }

  // The icon button shows what the message will: the rule's icon or the
  // entity's own (the bell without one), in the rule's color.
  function updateNotifyIconButton() {
    const button = notifyEl('notifyRuleIcon_button');
    const input = notifyEl('notifyRuleIcon');
    if (!button || !input) return;
    const auto = notifyEntityIcon(notifyEl('notifyRuleEntity').value) || 'bell';
    button.dataset.iconAuto = auto;
    button.firstElementChild.className = 'mdi mdi-' + (notifyIconName(input.value) || auto);
    const color = notifyRuleColor();
    button.style.color = color ? '#' + color : '';
  }

  function openNotifyRule(index) {
    if (!notifyState) return;
    const rules = notifyState.settings.rules;
    const rule = rules[index] || {entity: '', when: 'is', value: '', for: 0, text: '', icon: '', color: '', sound: true, fill: false};
    notifyEditing = index;
    notifyEl('notifyRuleEntity').value = rule.entity;
    notifyEl('notifyRuleWhen').value = rule.when;
    notifyEl('notifyRuleValue').value = rule.value;
    notifyEl('notifyRuleText').value = rule.text;
    notifyEl('notifyRuleIcon').value = rule.icon;
    const delay = notifyEl('notifyRuleDelay');
    delay.value = String(rule.for);
    if (delay.value !== String(rule.for)) delay.value = '0';
    notifyEl('notifyRuleSound').checked = !!rule.sound;
    notifyEl('notifyRuleDelete').hidden = index >= rules.length;
    notifyEl('notifyRuleEdit').hidden = false;
    notifyEl('notifyRuleFill').checked = !!rule.fill;
    setNotifyRuleColor(rule.color);
    renderNotifyRules();
    notifyEl('notifyRuleEdit').scrollIntoView({block: 'nearest', behavior: 'smooth'});
  }

  function closeNotifyRule() {
    notifyEditing = -1;
    notifyEl('notifyRuleEdit').hidden = true;
    renderNotifyRules();
  }

  // The editor's rule, or null with the first field that needs a value marked.
  function readNotifyRule() {
    const fields = {
      entity: notifyEl('notifyRuleEntity'),
      value: notifyEl('notifyRuleValue'),
      text: notifyEl('notifyRuleText')
    };
    const when = notifyEl('notifyRuleWhen').value;
    const rule = {
      entity: fields.entity.value.trim(),
      when,
      value: fields.value.value.trim(),
      for: Number(notifyEl('notifyRuleDelay').value) || 0,
      text: fields.text.value.trim(),
      icon: notifyIconName(notifyEl('notifyRuleIcon').value),
      color: notifyRuleColor(),
      sound: notifyEl('notifyRuleSound').checked,
      fill: !!notifyRuleColor() && notifyEl('notifyRuleFill').checked
    };
    const numeric = when === 'above' || when === 'below';
    const bad = {
      entity: !/^[a-z0-9_]+\.[a-z0-9_]+$/.test(rule.entity),
      value: !rule.value || (numeric && !/^[+-]?(\d+([.,]\d*)?|[.,]\d+)$/.test(rule.value)),
      text: !rule.text
    };
    let first = null;
    Object.keys(fields).forEach(key => {
      const marked = key === 'entity' ? document.getElementById('notifyRuleEntity_picker') : fields[key];
      if (marked) marked.classList.toggle('is-invalid', bad[key]);
      if (bad[key] && !first) first = marked;
    });
    if (first) {
      first.focus();
      return null;
    }
    return rule;
  }

  async function saveNotifyRule() {
    const rule = readNotifyRule();
    if (!rule || !notifyState) return;
    const rules = notifyState.settings.rules;
    const index = notifyEditing;
    const previous = rules.slice();
    if (index >= 0 && index < rules.length) rules[index] = rule;
    else rules.push(rule);
    notifyEditing = -1;
    notifyEl('notifyRuleEdit').hidden = true;
    if (!await saveNotificationsNow()) notifyState.settings.rules = previous;
    renderNotifyRules();
  }

  async function deleteNotifyRule() {
    if (!notifyState || notifyEditing < 0) return;
    const rules = notifyState.settings.rules;
    const previous = rules.slice();
    rules.splice(notifyEditing, 1);
    notifyEditing = -1;
    notifyEl('notifyRuleEdit').hidden = true;
    if (!await saveNotificationsNow()) notifyState.settings.rules = previous;
    renderNotifyRules();
  }

  function bindNotifications() {
    if (notifyBound || !notifyEl('notifySources')) return;
    notifyBound = true;
    document.querySelectorAll('[data-notify]').forEach(field => {
      field.addEventListener(field.type === 'range' ? 'input' : 'change', saveNotificationsSoon);
    });
    setupEntityPickers(notifyEl('notifyRuleEdit'));
    notifyEl('notifyRuleAdd').addEventListener('click', () => {
      if (notifyState) openNotifyRule(notifyState.settings.rules.length);
    });
    notifyEl('notifyRuleSave').addEventListener('click', saveNotifyRule);
    notifyEl('notifyRuleCancel').addEventListener('click', closeNotifyRule);
    notifyEl('notifyRuleDelete').addEventListener('click', deleteNotifyRule);
    notifyEl('notifyRuleIcon').addEventListener('input', updateNotifyIconButton);
    // The entity's icon may have come with its list since the button was
    // drawn (user screenshot 2026-12-09: the field showed the speaker, the
    // button and Automatic the bell): fresh before the icon list opens.
    notifyEl('notifyRuleIcon_button').addEventListener('click', updateNotifyIconButton);
    // Another entity: another automatic icon.
    notifyEl('notifyRuleEntity').addEventListener('change', updateNotifyIconButton);
    notifyEl('notifyRuleColor').addEventListener('input', event => {
      setNotifyRuleColor(event.target.value.replace('#', ''));
    });
    notifyEl('notifyRuleColorReset').addEventListener('click', () => setNotifyRuleColor(''));
    notifyEl('notifyTest').addEventListener('click', () => notifyAction('action=test'));
    notifyEl('notifyClear').addEventListener('click', () => notifyAction('action=clear'));
    const listen = notifyEl('notifyListen');
    if (listen) {
      listen.addEventListener('click', () => notifyAction('action=preview&chime=' +
        encodeURIComponent(notifyEl('notifyChime').value) + '&volume=' +
        encodeURIComponent(notifyEl('notifyVolume').value)));
    }
  }

  // Called while the page is on screen (settings/pages.js): the message list
  // follows the panel every few seconds, and stops when the page is left.
  function initNotifications() {
    bindNotifications();
    if (!notifyBound) return;
    loadNotifications();
    if (notifyPollTimer) return;
    notifyPollTimer = setInterval(() => {
      if (!notifyPageOpen()) {
        clearInterval(notifyPollTimer);
        notifyPollTimer = null;
        return;
      }
      if (!document.hidden) loadNotifications();
    }, NOTIFY_POLL_MS);
  }
