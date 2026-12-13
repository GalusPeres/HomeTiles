  // Settings page "Audio" (audio_out.h, user 2026-12-12): one list of
  // speakers, each with its volume, four switches (message and timer sounds,
  // the wake word's sound, Assist's answer, lowering; user 2026-12-13),
  // Listen and remove. "This panel" is the panel's
  // own speaker (only where there is one, its volume is the panel's); the
  // others are Home Assistant media players added with the entity picker.
  // The server renders the frame and labels; this code fills in /api/audio,
  // draws the rows and saves each change at once.
  const AUDIO_MAX_SPEAKERS = 4;
  // The switches as the settings store them (prefix "panel_" for the panel).
  const AUDIO_ROLES = [['notify', 'mdi-bell', 'audioRoleNotify'], ['wake', 'mdi-microphone', 'audioRoleWake'],
                       ['assist', 'mdi-account-voice', 'audioRoleAssist'],
                       ['lower', 'mdi-volume-minus', 'audioRoleDuck']];
  // The wake word's and the answer's switches need a microphone on the panel.
  const AUDIO_MIC_ROLES = ['wake', 'assist'];
  const AUDIO_DEFAULT_VOLUME = 50;
  const AUDIO_ENTITY = /^media_player\.[a-z0-9_]+$/;
  let audioState = null;
  let audioBound = false;
  let audioSaveTimer = null;
  let audioSaveSequence = 0;

  function audioEl(id) {
    return document.getElementById(id);
  }

  // The settings list's short line, like the server's audio_out::summary().
  function audioSummary(state) {
    const parts = [];
    if (state.panel_available && state.settings.panel) parts.push(t('audioPanelShort'));
    state.settings.speakers.forEach(speaker => parts.push(speaker.name || speaker.entity));
    return parts.length ? parts.join(' · ') : t('audioNone');
  }

  // A switch is on unless stored as false (lists from before the switches).
  function audioRoleOn(entry, prefix, role) {
    return entry[prefix + role] !== false;
  }

  function audioRowHtml(target, icon, title, volume, entry, prefix) {
    const value = Math.max(0, Math.min(100, Math.round(Number(volume) || 0)));
    const roles = AUDIO_ROLES.map(([role, roleIcon, label]) => {
      if (AUDIO_MIC_ROLES.includes(role) && !audioState.assist) return '';
      const on = audioRoleOn(entry, prefix, role);
      return '<button class="audio-role' + (on ? ' on' : '') + '" type="button" data-audio-role="' + role +
        '" aria-pressed="' + (on ? 'true' : 'false') + '" title="' + escapeHtml(t(label)) + '" aria-label="' +
        escapeHtml(t(label)) + '"><i class="mdi ' + roleIcon + '"></i></button>';
    }).join('');
    return '<div class="msg-row audio-row" data-audio-target="' + escapeHtml(target) + '">' +
      '<span class="msg-disc"><i class="mdi mdi-' + escapeHtml(icon) + '"></i></span>' +
      '<span class="msg-text"><b>' + escapeHtml(title) + '</b></span>' +
      '<div class="sound-row audio-volume"><input type="range" min="0" max="100" step="5" value="' + value +
      '" aria-label="' + escapeHtml(t('audioVolume')) + '"><span class="vol">' + value + ' %</span></div>' +
      '<span class="audio-roles">' + roles + '</span>' +
      '<button class="btn btn-secondary audio-listen" type="button">' + escapeHtml(t('audioListen')) + '</button>' +
      '<button class="msg-x" type="button" aria-label="' + escapeHtml(t('notifyRemove')) + '" title="' +
      escapeHtml(t('notifyRemove')) + '"><i class="mdi mdi-close"></i></button></div>';
  }

  // A media player's own icon as the picker knows it; a speaker without one.
  function audioSpeakerIcon(entity) {
    const entry = entityPickerEntryFor(audioEl('audioAddSpeaker'), entity);
    return normalizeMdiIconName(entry?.icon || '') || 'speaker';
  }

  function renderAudio() {
    const list = audioEl('audioList');
    if (!list || !audioState) return;
    const s = audioState.settings;
    let html = '';
    if (audioState.panel_available && s.panel) {
      html += audioRowHtml('panel', 'monitor-speaker', t('audioThisPanel'), audioState.panel_volume, s, 'panel_');
    }
    s.speakers.forEach(speaker => {
      html += audioRowHtml(speaker.entity, audioSpeakerIcon(speaker.entity), speaker.name || speaker.entity,
                           speaker.volume, speaker, '');
    });
    list.innerHTML = html;
    list.hidden = !html;
    const addPanel = audioEl('audioAddPanel');
    if (addPanel) addPanel.hidden = !(audioState.panel_available && !s.panel);
    const addSpeaker = audioEl('audioAddSpeaker')?.parentElement;
    if (addSpeaker) addSpeaker.hidden = s.speakers.length >= AUDIO_MAX_SPEAKERS;
    const sub = document.querySelector('.settings-nav-item[data-settings-page="audio"] .settings-nav-sub');
    if (sub) sub.textContent = audioSummary(audioState);
    // Assist (boards with a microphone): its switch, the legend's entry and
    // the Tones section with the wake word's sound.
    const tones = audioEl('audioTones');
    if (tones) tones.hidden = !audioState.assist;
    ['audioLegendWake', 'audioLegendAssist'].forEach(id => {
      const legend = audioEl(id);
      if (legend) legend.hidden = !audioState.assist;
    });
    const chime = audioEl('audioWakeChime');
    if (chime) {
      // A sound the list does not offer shows as Off.
      chime.value = String(Number.isInteger(s.wake_chime) ? s.wake_chime : -1);
      if (chime.selectedIndex < 0) chime.value = '-1';
    }
    // How much lower the music goes: the store keeps the volume it goes to.
    const duck = audioEl('audioDuck');
    if (duck && Number.isInteger(s.duck_percent)) {
      const lower = 100 - s.duck_percent;
      duck.value = String(lower);
      const label = audioEl('audioDuckValue');
      if (label) label.textContent = lower + ' %';
    }
    // The panel's highest volume (#182); the section exists only with a
    // speaker of its own.
    const limit = audioEl('audioLimit');
    if (limit && Number.isInteger(audioState.panel_limit) && audioState.panel_limit > 0) {
      limit.value = String(audioState.panel_limit);
      const label = audioEl('audioLimitValue');
      if (label) label.textContent = audioState.panel_limit + ' %';
    }
  }

  function applyAudioState(state) {
    const audio = state?.audio;
    if (!audio || !audio.settings || !Array.isArray(audio.settings.speakers)) return;
    audioState = audio;
    renderAudio();
  }

  async function loadAudio() {
    try {
      const response = await fetch('/api/audio', {cache: 'no-store'});
      if (!response.ok) throw new Error('HTTP ' + response.status);
      const state = await response.json();
      // A change waiting to be saved is newer than this answer.
      if (!audioSaveTimer) applyAudioState(state);
    } catch (error) {
      console.error('Audio: load failed', error);
    }
  }

  async function saveAudioNow() {
    clearTimeout(audioSaveTimer);
    audioSaveTimer = null;
    if (!audioState) return false;
    const sequence = ++audioSaveSequence;
    const s = audioState.settings;
    const roles = (entry, prefix) => Object.fromEntries(AUDIO_ROLES.map(([role]) =>
      [prefix + role, audioRoleOn(entry, prefix, role)]));
    const body = Object.assign({panel: !!s.panel, wake_chime: Number.isInteger(s.wake_chime) ? s.wake_chime : -1,
                                duck_percent: Number.isInteger(s.duck_percent) ? s.duck_percent : 30,
                                speakers: s.speakers.map(entry => Object.assign(
                                  {entity: entry.entity, name: entry.name, volume: entry.volume}, roles(entry, '')))},
                               roles(s, 'panel_'));
    if (audioState.panel_available) {
      body.panel_volume = audioState.panel_volume;
      if (Number.isInteger(audioState.panel_limit) && audioState.panel_limit > 0) {
        body.panel_limit = audioState.panel_limit;
      }
    }
    try {
      const response = await fetch('/api/audio', {
        method: 'POST',
        headers: {'Content-Type': 'application/json'},
        body: JSON.stringify(body)
      });
      const state = await response.json().catch(() => ({}));
      if (!response.ok || !state.success) throw new Error('HTTP ' + response.status);
      if (sequence === audioSaveSequence && !audioSaveTimer) applyAudioState(state);
      return true;
    } catch (error) {
      console.error('Audio: save failed', error);
      showNotification(t('networkErrorSave'), false);
      if (sequence === audioSaveSequence) loadAudio();
      return false;
    }
  }

  // Sliders fire often: one request after the last change.
  function saveAudioSoon(delay) {
    clearTimeout(audioSaveTimer);
    audioSaveTimer = setTimeout(saveAudioNow, delay);
  }

  function audioRowTarget(element) {
    return element?.closest?.('.audio-row')?.dataset.audioTarget || '';
  }

  async function testAudio(target, volume, chime) {
    // The speaker list reaches the Bridge with the save: it goes first.
    if (audioSaveTimer && !(await saveAudioNow())) return;
    try {
      const response = await fetch('/api/audio/test', {
        method: 'POST',
        headers: {'Content-Type': 'application/x-www-form-urlencoded'},
        body: new URLSearchParams(Number.isInteger(chime)
          ? {target, volume: String(volume), chime: String(chime)}
          : {target, volume: String(volume)}).toString()
      });
      const state = await response.json().catch(() => ({}));
      if (!response.ok || !state.success) throw new Error('HTTP ' + response.status);
    } catch (error) {
      console.error('Audio: test failed', error);
      showNotification(t('saveFailed'), false);
    }
  }

  function bindAudio() {
    if (audioBound) return;
    const list = audioEl('audioList');
    const add = audioEl('audioAddSpeaker');
    if (!list || !add) return;
    audioBound = true;
    list.addEventListener('input', event => {
      const slider = event.target;
      if (!audioState || slider?.type !== 'range') return;
      const target = audioRowTarget(slider);
      const value = Math.max(0, Math.min(100, Math.round(Number(slider.value) || 0)));
      const label = slider.parentElement?.querySelector('.vol');
      if (label) label.textContent = value + ' %';
      if (target === 'panel') {
        audioState.panel_volume = value;
      } else {
        const speaker = audioState.settings.speakers.find(entry => entry.entity === target);
        if (!speaker) return;
        speaker.volume = value;
      }
      saveAudioSoon(400);
    });
    list.addEventListener('click', event => {
      if (!audioState) return;
      const button = event.target?.closest?.('button');
      const target = audioRowTarget(button);
      if (!button || !target) return;
      if (button.classList.contains('audio-listen')) {
        const slider = button.closest('.audio-row').querySelector('input[type="range"]');
        testAudio(target, Number(slider?.value) || 0);
        return;
      }
      const role = button.dataset.audioRole;
      if (role) {
        const entry = target === 'panel' ? audioState.settings
          : audioState.settings.speakers.find(speaker => speaker.entity === target);
        if (!entry) return;
        const prefix = target === 'panel' ? 'panel_' : '';
        entry[prefix + role] = !audioRoleOn(entry, prefix, role);
        renderAudio();
        saveAudioSoon(0);
        return;
      }
      if (!button.classList.contains('msg-x')) return;
      if (target === 'panel') {
        audioState.settings.panel = false;
      } else {
        audioState.settings.speakers = audioState.settings.speakers.filter(entry => entry.entity !== target);
      }
      renderAudio();
      saveAudioSoon(0);
    });
    audioEl('audioAddPanel')?.addEventListener('click', () => {
      if (!audioState) return;
      audioState.settings.panel = true;
      AUDIO_ROLES.forEach(([role]) => { audioState.settings['panel_' + role] = true; });
      renderAudio();
      saveAudioSoon(0);
    });
    const limit = audioEl('audioLimit');
    limit?.addEventListener('input', () => {
      if (!audioState) return;
      const value = Math.max(20, Math.min(100, Math.round(Number(limit.value) || 0)));
      const label = audioEl('audioLimitValue');
      if (label) label.textContent = value + ' %';
      audioState.panel_limit = value;
      saveAudioSoon(400);
    });
    // The loudest the panel plays now: the test sound at full volume.
    audioEl('audioLimitListen')?.addEventListener('click', () => testAudio('panel', 100));
    audioEl('audioWakeChime')?.addEventListener('change', event => {
      if (!audioState) return;
      audioState.settings.wake_chime = Number(event.target.value);
      saveAudioSoon(0);
    });
    audioEl('audioWakeListen')?.addEventListener('click', () => {
      const chime = Number(audioEl('audioWakeChime')?.value);
      if (chime >= 0) testAudio('wake', 0, chime);
    });
    const duck = audioEl('audioDuck');
    duck?.addEventListener('input', () => {
      if (!audioState) return;
      const lower = Math.max(0, Math.min(100, Math.round(Number(duck.value) || 0)));
      const label = audioEl('audioDuckValue');
      if (label) label.textContent = lower + ' %';
      audioState.settings.duck_percent = 100 - lower;
      saveAudioSoon(400);
    });
    // The lowering's Test: the test chime while the lowering speakers go down.
    audioEl('audioDuckTest')?.addEventListener('click', () => testAudio('lower', 0));
    add.addEventListener('change', () => {
      const entity = add.value;
      if (!entity || !audioState) return;
      const speakers = audioState.settings.speakers;
      if (AUDIO_ENTITY.test(entity) && !speakers.some(entry => entry.entity === entity) &&
          speakers.length < AUDIO_MAX_SPEAKERS) {
        const entry = entityPickerEntryFor(add, entity);
        speakers.push({entity, name: String(entry?.label || entry?.name || '').slice(0, 60),
                       volume: AUDIO_DEFAULT_VOLUME, notify: true, assist: true, lower: true});
        renderAudio();
        saveAudioSoon(0);
      }
      // Back to "+ Add speaker".
      add.value = '';
    });
  }

  function initAudio() {
    bindAudio();
    if (audioBound) loadAudio();
  }
