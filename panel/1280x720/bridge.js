// The demo's HomeTiles Bridge, in the page. The panel is paired with it and
// reaches it over the direct link at 192.168.1.10:8140; the link's frames and
// the command channel are opened and sealed by platform/web/demo_bridge.cpp
// with the panel's own code, so this file only sees plain messages. Like the
// Bridge it is the panel's broker (link_broker.py): a subscribe delivers the
// stored retained message of its topic, later publishes arrive as they come,
// and the panel's own publishes are not sent back to it.
'use strict';

const demoBridge = (() => {
  const address = '192.168.1.10';
  const port = 8140;
  const encoder = new TextEncoder();
  const decoder = new TextDecoder();
  const retained = new Map();     // topic -> bytes
  const subscribed = new Set();   // the panel's topics
  const inbox = [];
  let session = null;             // {id, base, deviceId}
  let home = null;                // the demo home (house.js)

  const bytesOf = (value) => (value instanceof Uint8Array ? value : encoder.encode(String(value)));

  function copyIn(bytes) {
    const at = Module._malloc(Math.max(1, bytes.length));
    Module.HEAPU8.set(bytes, at);
    return at;
  }

  function send(topic, bytes, retain) {
    if (!session) return false;
    const name = Module.stringToNewUTF8(topic);
    const at = copyIn(bytes);
    const sent = Module._ht_web_bridge_publish(session.id, name, at, bytes.length, retain ? 1 : 0);
    Module._free(at);
    Module._free(name);
    if (!sent) console.warn('[DemoBridge] Not sent: ' + topic + ' (' + bytes.length + ' bytes)');
    return !!sent;
  }

  // demo_bridge.cpp calls this while it reads the panel's bytes.
  function message(kind, id, topic, data, retain) {
    inbox.push({ kind, id, topic, data, retain: !!retain });
  }

  function handle(m) {
    switch (m.kind) {
      case 1:  // The link is up (topic: base topic, data: device id).
        session = { id: m.id, base: m.topic, deviceId: decoder.decode(m.data) };
        subscribed.clear();
        console.log('[DemoBridge] Panel ' + session.deviceId + ' linked');
        if (home) home.linked(session);
        break;
      case 2:  // A plain publish of the panel.
        if (m.retain) {
          if (m.data.length) retained.set(m.topic, m.data);
          else retained.delete(m.topic);
        }
        if (home) home.fromPanel(m.topic, m.data, false);
        break;
      case 3: {
        subscribed.add(m.topic);
        const stored = retained.get(m.topic);
        if (stored) send(m.topic, stored, true);
        if (home) home.subscribed(m.topic);
        break;
      }
      case 4:
        subscribed.delete(m.topic);
        if (home && home.unsubscribed) home.unsubscribed(m.topic);
        break;
      case 5:
        if (session && session.id === m.id) session = null;
        break;
      case 6:  // A sealed command, opened (topic {base}/cmnd/<name>).
        if (home) home.fromPanel(m.topic, m.data, true);
        break;
    }
  }

  function drain() {
    while (inbox.length) {
      try { handle(inbox.shift()); } catch (error) { console.error('[DemoBridge] ' + error.stack); }
    }
  }

  panelNet.serve(port, (connection) => ({
    data(bytes) {
      const at = copyIn(bytes);
      Module._ht_web_bridge_feed(connection.id, at, bytes.length);
      Module._free(at);
      drain();
    },
    closed() {
      Module._ht_web_bridge_closed(connection.id);
      if (session && session.id === connection.id) session = null;
    },
  }), address);

  return {
    message,
    attach(demoHome) { home = demoHome; },
    get session() { return session; },
    // A publish to the panel; retained ones are kept for its next subscribe.
    publish(topic, payload, retain = true) {
      const bytes = bytesOf(payload);
      if (retain) {
        if (bytes.length) retained.set(topic, bytes);
        else retained.delete(topic);
      }
      if (session && subscribed.has(topic)) send(topic, bytes, false);
    },
    // Sealed data for the panel (entity search answers, messages).
    data(name, payload) {
      if (!session) return false;
      const bytes = bytesOf(payload);
      const text = Module.stringToNewUTF8(name);
      const at = copyIn(bytes);
      const sent = Module._ht_web_bridge_data(session.id, text, at, bytes.length);
      Module._free(at);
      Module._free(text);
      return !!sent;
    },
    isSubscribed: (topic) => subscribed.has(topic),
    retainedText: (topic) => (retained.has(topic) ? decoder.decode(retained.get(topic)) : null),
  };
})();
