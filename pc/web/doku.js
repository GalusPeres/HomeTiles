// The docs' Tiles page shows one running panel (panel.html?doku=1) with the
// docs dashboard (doku.tar): Home holds a folder per tile type, each folder
// that type's tiles, and a tile opens its popup as on a real panel. This file
// is the page's hand on that panel:
//  - it opens what the page asks for (a folder, or Home) the way Home
//    Assistant's View select does: the panel's own {base}/cmnd/view, answered
//    by {base}/stat/view. A touch on the panel ends an open request, so the
//    visitor's own way through the panel always wins.
//  - it tells the page where the panel is and which folders it has (its own
//    list of views), so the page follows the panel.
//  - it keeps the head bar from being touched while a page shows.
// Without ?doku the panel is the plain demo panel and this file does nothing.
'use strict';

(() => {
  if (!new URLSearchParams(location.search).has('doku')) return;

  const canvas = document.getElementById('panel');
  const decoder = new TextDecoder();
  const tell = (type, extra = {}) => {
    if (window.parent !== window) window.parent.postMessage({ source: 'hometiles-doku', type, ...extra }, location.origin);
  };

  let view = null;        // the panel's last stat/view, with the page time it came
  let wanted = null;      // what the page asked for ('home' or 'folder:<id>')
  let open = false;       // the page's request still waits for the panel
  let sequence = 0, lastSent = 0;

  const reached = () => !!view && (view.current === wanted || (view.mode === 'popup' && view.folder === wanted));

  function ask() {
    const session = demoBridge.session;
    if (!open || !wanted || !session || !view || !view.ready) return;
    if (reached()) { open = false; return; }
    const now = performance.now();
    if (now - lastSent < 500) return;
    lastSent = now;
    sequence = Math.max(sequence, view.sequence || 0) + 1;
    // The panel takes a command whose deadline lies up to 10 s ahead of its own clock.
    const deadline = (view.uptime + Math.round(now - view.at) + 5000) >>> 0;
    demoBridge.publish(session.base + '/cmnd/view',
      JSON.stringify({ session: view.session, sequence, deadline, target: wanted, revision: view.revision }), false);
  }
  setInterval(ask, 100);

  window.addEventListener('message', (event) => {
    if (event.origin !== location.origin || !event.data || event.data.source !== 'hometiles-doku-page') return;
    if (event.data.type === 'open') { wanted = event.data.target; open = true; lastSent = 0; ask(); }
  });

  const fromPanel = demoHouse.fromPanel;
  demoHouse.fromPanel = (topic, data, sealed) => {
    const session = demoBridge.session;
    if (session) {
      if (topic === session.base + '/stat/view') {
        try {
          const next = { ...JSON.parse(decoder.decode(data)), at: performance.now() };
          // The folder under a popup is the last folder the panel named.
          next.folder = next.mode === 'folder' ? next.current : (view && view.folder);
          view = next;
          if (open && reached()) open = false;
          // pending: the page's own request is still on its way, so this is
          // not where the visitor went.
          tell('view', { current: view.current, mode: view.mode, folder: view.folder, ready: !!view.ready, pending: open });
          ask();
        } catch (error) { /* not a state */ }
      }
      // The panel's own list of its views, a page per folder.
      if (topic.startsWith(session.base + '/view/catalog/')) {
        try { tell('catalog', { page: JSON.parse(decoder.decode(data)) }); } catch (error) { /* not a page */ }
      }
    }
    return fromPanel(topic, data, sealed);
  };

  // Before panel.js sees them: a touch on the head bar of a page never
  // reaches HomeTiles (a popup's X stays free); any other touch is the
  // visitor's and ends the page's open request.
  document.addEventListener('pointerdown', (event) => {
    if (event.target !== canvas) return;
    const box = canvas.getBoundingClientRect();
    const y = (event.clientY - box.top) * canvas.height / box.height;
    if ((!view || view.mode === 'folder') && y < canvas.height / 6) {
      event.stopPropagation();
      event.preventDefault();
      return;
    }
    open = false;
  }, true);
})();
