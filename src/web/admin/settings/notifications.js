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
  let notifyTextAuto = false;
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

  // A rule's head: the message as the panel shows it, the condition beside.
  function paintNotifyHead(card, rule) {
    const color = /^[0-9a-fA-F]{6}$/.test(String(rule.color || '')) ? rule.color : '';
    const fill = !!(rule.fill && color);
    const pill = card.querySelector('.msg-pill');
    const disc = pill.querySelector('.msg-disc');
    disc.firstElementChild.className = 'mdi mdi-' + (notifyIconName(rule.icon) || notifyEntityIcon(rule.entity) || 'bell');
    disc.style.color = color ? '#' + color : '';
    disc.style.background = color ? 'color-mix(in srgb, #' + color + (fill ? ' 42%' : ' 30%') + ', #1a1a1a)' : '';
    pill.style.background = fill ? 'color-mix(in srgb, #' + color + ' 24%, #1a1a1a)' : '';
    pill.style.borderColor = fill ? 'transparent' : '';
    // What the rule does, each on its own: its message, a sound, a view.
    const message = rule.message !== false;
    const opens = rule.open ? t('notifyRuleOpens').replace('%s', notifyTargetLabel(rule.open)) : '';
    pill.classList.toggle('none', !message);
    if (!message) {
      disc.firstElementChild.className = 'mdi mdi-' + (rule.open ? 'monitor' : 'volume-high');
      disc.style.color = '';
      disc.style.background = '';
      pill.style.background = '';
      pill.style.borderColor = '';
    }
    pill.querySelector('b').textContent = message ? (rule.text || '\u00a0')
      : (opens ? opens.charAt(0).toUpperCase() + opens.slice(1) : t('notifySoundTitle'));
    pill.querySelector('.msg-text span').textContent = message ? notifyAgeText(0) : t('notifyRuleNoMessage');
    const parts = rule.entity ? [rule.entity + ' ' + notifyWhenText(rule.when) + ' ' + rule.value] : [];
    if (rule.for > 0) parts.push(notifyDelayText(rule.for));
    const does = [message ? t('notifyRuleMessage') : '', rule.sound ? t('notifySoundTitle') : '', opens];
    card.querySelector('.rule-when').textContent = parts.filter(Boolean).join(' \u00b7 ') + '\n' +
      does.filter(Boolean).join(' \u00b7 ');
  }

  // The views a rule can open, as the panel names them.
  function notifyTargets() {
    return Array.isArray(notifyState?.targets?.list) ? notifyState.targets.list : [];
  }

  function notifyTargetLabel(id) {
    return notifyTargets().find(target => target.id === id)?.label || id;
  }

  // The view list as the panel has it now; a stored view the panel does not
  // list (still collecting, or its tile is gone) stays what it is.
  function fillNotifyTargets(selected) {
    const select = notifyEl('notifyRuleOpen');
    if (!select) return;
    select.textContent = '';
    const targets = notifyTargets();
    const add = (id, label) => {
      const option = document.createElement('option');
      option.value = id;
      option.textContent = label;
      select.appendChild(option);
    };
    targets.forEach(target => add(target.id, target.label));
    if (selected && !targets.some(target => target.id === selected)) add(selected, selected);
    if (selected) select.value = selected;
  }

  // A block that is off lies flat; the sound block only on a panel that has
  // a speaker.
  function updateNotifyBlocks() {
    [['notifyRuleMessage'], ['notifyRuleSound'], ['notifyRuleOpenOn']].forEach(([id]) => {
      const box = notifyEl(id);
      if (box) box.closest('.rule-block').classList.toggle('off', !box.checked);
    });
    const sound = notifyEl('notifyRuleSoundBlock');
    if (sound) sound.hidden = !notifyState?.speaker;
    notifyEl('notifyRuleBlocks')?.classList.remove('is-invalid');
  }

  function notifyRuleCard(index) {
    const card = document.createElement('div');
    card.className = 'rule-card';
    card.dataset.index = String(index);
    const head = document.createElement('div');
    head.className = 'rule-head';
    const pill = document.createElement('div');
    pill.className = 'msg-pill';
    const disc = document.createElement('span');
    disc.className = 'msg-disc';
    disc.appendChild(document.createElement('i'));
    const text = document.createElement('span');
    text.className = 'msg-text';
    text.appendChild(document.createElement('b'));
    const age = document.createElement('span');
    age.textContent = notifyAgeText(0);
    text.appendChild(age);
    pill.appendChild(disc);
    pill.appendChild(text);
    const when = document.createElement('div');
    when.className = 'rule-when';
    const fold = document.createElement('button');
    fold.type = 'button';
    fold.className = 'msg-x';
    fold.title = t('notifyRuleEdit');
    fold.setAttribute('aria-label', t('notifyRuleEdit'));
    const glyph = document.createElement('i');
    glyph.className = 'mdi mdi-chevron-down';
    fold.appendChild(glyph);
    head.appendChild(pill);
    head.appendChild(when);
    head.appendChild(fold);
    // The head folds its own card in again, and unfolds another.
    head.addEventListener('click', () => {
      if (notifyEditing === index) closeNotifyRule();
      else openNotifyRule(index);
    });
    const body = document.createElement('div');
    body.className = 'rule-body';
    card.appendChild(head);
    card.appendChild(body);
    return card;
  }

  // The list: one card per rule, the edited one unfolded with the editor in
  // it. The unfolded card is kept as it is, so a field keeps its cursor.
  function renderNotifyRules() {
    const list = notifyEl('notifyRules');
    const editor = notifyEl('notifyRuleEdit');
    if (!list || !editor || !notifyState) return;
    const rules = notifyState.settings.rules;
    const kept = editor.parentElement?.closest('.rule-card') || null;
    const keep = kept && notifyEditing >= 0 && Number(kept.dataset.index) === notifyEditing ? kept : null;
    if (!keep) {
      editor.hidden = true;
      list.after(editor);
    }
    [...list.children].forEach(child => {
      if (child !== keep) child.remove();
    });
    const count = rules.length + (notifyEditing === rules.length ? 1 : 0);
    for (let index = 0; index < count; index++) {
      const open = index === notifyEditing;
      if (open && keep) continue;
      const card = notifyRuleCard(index);
      // In the page first: the editor's fields are found by their ids.
      list.insertBefore(card, keep && index < notifyEditing ? keep : null);
      if (open) {
        card.classList.add('open');
        card.querySelector('.rule-body').appendChild(editor);
        editor.hidden = false;
        paintNotifyHead(card, notifyRuleDraft());
      } else {
        paintNotifyHead(card, rules[index]);
      }
    }
    if (keep) paintNotifyHead(keep, notifyRuleDraft());
    list.hidden = count === 0;
    const add = notifyEl('notifyRuleAdd');
    if (add) add.disabled = rules.length >= NOTIFY_MAX_RULES || notifyEditing >= 0;
  }

  // The edited rule's head follows every change at once (user 2026-12-09:
  // the preview only came after Save).
  function paintNotifyOpenHead() {
    const card = notifyEl('notifyRuleEdit')?.parentElement?.closest('.rule-card');
    if (card && notifyEditing >= 0) paintNotifyHead(card, notifyRuleDraft());
  }

  function applyNotifyState(state) {
    if (!state || typeof state !== 'object' || !state.settings) return;
    if (!Array.isArray(state.settings.rules)) state.settings.rules = [];
    notifyState = state;
    const settings = state.settings;
    // A sound plays on the panel's own speaker or a media player of the Audio
    // page; without either the section stays away.
    const soundSection = notifyEl('notifySoundSection');
    if (soundSection) soundSection.hidden = !state.speaker;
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
    // The same for the card's time.
    const card = notifyEl('notifyCardTime');
    if (card && 'card_s' in settings && card.value !== String(settings.card_s)) {
      const option = document.createElement('option');
      option.value = String(settings.card_s);
      option.textContent = t('notifySeconds').replace('%d', String(settings.card_s));
      card.appendChild(option);
      card.value = option.value;
    }
    updateNotifyDependents();
    renderNotifyRules();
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
          // The views may still have been collected when the rule opened.
          const had = notifyTargets().length;
          notifyState.targets = state.targets;
          if (notifyEditing >= 0 && had !== notifyTargets().length) {
            fillNotifyTargets(notifyEl('notifyRuleOpen').value);
            paintNotifyOpenHead();
          }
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
      if (notifyState) notifyState.messages = state.messages;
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
    paintNotifyOpenHead();
  }

  function openNotifyRule(index) {
    if (!notifyState) return;
    const rules = notifyState.settings.rules;
    const rule = rules[index] || {entity: '', when: 'is', value: '', for: 0, text: '', icon: '', color: '', sound: true,
      fill: false, message: true, chime: -1, open: '', close: 60};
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
    notifyEl('notifyRuleMessage').checked = rule.message !== false;
    const chime = notifyEl('notifyRuleChime');
    chime.value = String(rule.chime ?? -1);
    if (chime.value !== String(rule.chime ?? -1)) chime.value = '-1';
    notifyEl('notifyRuleOpenOn').checked = !!rule.open;
    fillNotifyTargets(rule.open || '');
    const close = notifyEl('notifyRuleClose');
    const closes = String(rule.close ?? 0);
    close.value = closes;
    if (close.value !== closes) {
      // A stored time the list does not offer stays what it is.
      const option = document.createElement('option');
      option.value = closes;
      option.textContent = t('notifySeconds').replace('%d', closes);
      close.appendChild(option);
      close.value = option.value;
    }
    updateNotifyBlocks();
    notifyEl('notifyRuleDelete').hidden = index >= rules.length;
    notifyEl('notifyRuleFill').checked = !!rule.fill;
    ['notifyRuleEntity_picker', 'notifyRuleValue', 'notifyRuleText'].forEach(id => {
      document.getElementById(id)?.classList.remove('is-invalid');
    });
    // A new rule starts automatic; a stored one is while its text is still
    // the automatic one.
    setNotifyTextAuto(!rule.text || rule.text === notifyAutoText());
    setNotifyRuleColor(rule.color);
    renderNotifyRules();
    notifyEl('notifyRuleEdit').scrollIntoView({block: 'nearest', behavior: 'smooth'});
  }

  function closeNotifyRule() {
    notifyEditing = -1;
    renderNotifyRules();
  }

  // The automatic text: the entity's name with the condition, as the fields
  // stand ("Garage is open"); '' without an entity.
  function notifyAutoText() {
    const input = notifyEl('notifyRuleEntity');
    const entity = input.value.trim();
    if (!entity) return '';
    const name = entityPickerEntryFor(input, entity)?.name || entity;
    const text = [name, notifyWhenText(notifyEl('notifyRuleWhen').value), notifyEl('notifyRuleValue').value.trim()]
      .filter(Boolean).join(' ');
    return text.slice(0, 120);
  }

  // Auto is lit while the text is the automatic one; lit, the text follows
  // the entity and the condition.
  function setNotifyTextAuto(on) {
    notifyTextAuto = !!on;
    const auto = notifyEl('notifyRuleTextAuto');
    auto.classList.toggle('on', notifyTextAuto);
    auto.setAttribute('aria-pressed', notifyTextAuto ? 'true' : 'false');
    auto.disabled = !notifyEl('notifyRuleEntity').value.trim();
  }

  function followNotifyAutoText() {
    if (notifyTextAuto) notifyEl('notifyRuleText').value = notifyAutoText();
    setNotifyTextAuto(notifyTextAuto);
    paintNotifyOpenHead();
  }

  // The fields as they stand, unchecked: the head's preview and the rule to save.
  function notifyRuleDraft() {
    return {
      entity: notifyEl('notifyRuleEntity').value.trim(),
      when: notifyEl('notifyRuleWhen').value,
      value: notifyEl('notifyRuleValue').value.trim(),
      for: Number(notifyEl('notifyRuleDelay').value) || 0,
      text: notifyEl('notifyRuleText').value.trim(),
      icon: notifyIconName(notifyEl('notifyRuleIcon').value),
      color: notifyRuleColor(),
      sound: notifyEl('notifyRuleSound').checked,
      fill: !!notifyRuleColor() && notifyEl('notifyRuleFill').checked,
      message: notifyEl('notifyRuleMessage').checked,
      chime: Number(notifyEl('notifyRuleChime').value),
      open: notifyEl('notifyRuleOpenOn').checked ? notifyEl('notifyRuleOpen').value : '',
      close: Number(notifyEl('notifyRuleClose').value) || 0
    };
  }

  // The editor's rule, or null with the first field that needs a value marked.
  function readNotifyRule() {
    const fields = {
      entity: notifyEl('notifyRuleEntity'),
      value: notifyEl('notifyRuleValue'),
      text: notifyEl('notifyRuleText')
    };
    const rule = notifyRuleDraft();
    const when = rule.when;
    const numeric = when === 'above' || when === 'below';
    // A rule without a message still has a text: the panel's rule needs one.
    if (!rule.message && !rule.text) rule.text = notifyAutoText() || rule.entity;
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
    // An open view needs one chosen; a rule does at least one thing.
    const view = notifyEl('notifyRuleOpen');
    const no_view = notifyEl('notifyRuleOpenOn').checked && !rule.open;
    view.classList.toggle('is-invalid', no_view);
    if (no_view && !first) first = view;
    const nothing = !rule.message && !rule.sound && !rule.open;
    notifyEl('notifyRuleBlocks').classList.toggle('is-invalid', nothing);
    if (nothing && !first) first = notifyEl('notifyRuleMessage');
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
    if (!await saveNotificationsNow()) notifyState.settings.rules = previous;
    renderNotifyRules();
  }

  async function deleteNotifyRule() {
    if (!notifyState || notifyEditing < 0) return;
    const rules = notifyState.settings.rules;
    const previous = rules.slice();
    rules.splice(notifyEditing, 1);
    notifyEditing = -1;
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
    notifyEl('notifyRuleTextAuto').addEventListener('click', () => {
      setNotifyTextAuto(!notifyTextAuto);
      followNotifyAutoText();
    });
    // Typed: automatic only while it still is the automatic text.
    notifyEl('notifyRuleText').addEventListener('input', () => {
      setNotifyTextAuto(notifyEl('notifyRuleText').value === notifyAutoText() && !!notifyAutoText());
    });
    ['notifyRuleEntity', 'notifyRuleWhen', 'notifyRuleValue'].forEach(id => {
      notifyEl(id).addEventListener('input', followNotifyAutoText);
      notifyEl(id).addEventListener('change', followNotifyAutoText);
    });
    // Every change of a field shows in the unfolded rule's head at once.
    notifyEl('notifyRuleEdit').addEventListener('input', paintNotifyOpenHead);
    notifyEl('notifyRuleEdit').addEventListener('change', paintNotifyOpenHead);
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
    ['notifyRuleMessage', 'notifyRuleSound', 'notifyRuleOpenOn'].forEach(id => {
      notifyEl(id).addEventListener('change', updateNotifyBlocks);
    });
    // The rule's own sound, or the one of all messages, at their volume.
    notifyEl('notifyRuleListen').addEventListener('click', () => {
      const own = Number(notifyEl('notifyRuleChime').value);
      notifyAction('action=preview&chime=' + encodeURIComponent(own >= 0 ? own : notifyEl('notifyChime').value) +
        '&volume=100');
    });
    // The rule on the panel as the fields stand, without saving: its
    // message (text, the shown icon, color and fill), its sound, its view.
    notifyEl('notifyRuleTest').addEventListener('click', () => {
      const rule = notifyRuleDraft();
      const icon = notifyIconName(rule.icon) || notifyEntityIcon(rule.entity) || '';
      const text = rule.text || notifyAutoText();
      if (rule.message && !text) return;
      notifyAction('action=test&text=' + encodeURIComponent(text) + '&icon=' + encodeURIComponent(icon) +
        '&color=' + encodeURIComponent(rule.color || '') + (rule.fill && rule.color ? '&fill=1' : '') +
        '&message=' + (rule.message ? '1' : '0') + '&sound=' + (rule.sound ? '1' : '0') +
        (rule.chime >= 0 ? '&chime=' + rule.chime : '') +
        (rule.open ? '&open=' + encodeURIComponent(rule.open) + '&close=' + rule.close : ''));
    });
    const listen = notifyEl('notifyListen');
    if (listen) {
      listen.addEventListener('click', () => notifyAction('action=preview&chime=' +
        encodeURIComponent(notifyEl('notifyChime').value) + '&volume=100'));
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
