// The page's end of the panel's network (platform/web/sockets_web.cpp). A
// service answers the panel's outgoing connections to one port; open() makes a
// connection to one of the panel's own ports.
'use strict';

const panelNet = (() => {
  const services = [];        // {port, address, connect}
  const peers = new Map();    // connection id -> {data(bytes), closed()}
  const room = 65536;
  let event = 0, buffer = 0;

  const dotted = (n) => [n & 255, (n >>> 8) & 255, (n >>> 16) & 255, n >>> 24].join('.');

  function give(id, bytes) {
    if (!bytes.length) return;
    const at = Module._malloc(bytes.length);
    Module.HEAPU8.set(bytes, at);
    Module._ht_web_net_give(id, at, bytes.length);
    Module._free(at);
  }

  function link(id) {
    return {
      id,
      send: (bytes) => give(id, bytes),
      close: () => { peers.delete(id); Module._ht_web_net_close(id); },
    };
  }

  // Called by HomeTiles whenever something waits for the page.
  function pump() {
    if (!event) { event = Module._malloc(16); buffer = Module._malloc(room); }
    while (Module._ht_web_net_event(event)) {
      const [kind, id, a, b] = Module.HEAP32.subarray(event >> 2, (event >> 2) + 4);
      if (kind === 1) {
        const address = dotted(a >>> 0);
        const service = services.find((s) => s.port === b && (!s.address || s.address === address));
        if (service) peers.set(id, service.connect(link(id), address));
        Module._ht_web_net_answer(id, service ? 1 : 0);
      } else if (kind === 2) {
        const peer = peers.get(id);
        for (;;) {
          const n = Module._ht_web_net_take(id, buffer, room);
          if (!n) break;
          if (peer) peer.data(Module.HEAPU8.slice(buffer, buffer + n));
        }
      } else if (kind === 3) {
        const peer = peers.get(id);
        peers.delete(id);
        if (peer && peer.closed) peer.closed();
      }
    }
  }

  return {
    pump,
    // connect(link, address) returns {data(bytes), closed()}; link has send(bytes) and close().
    serve(port, connect, address) { services.push({ port, address, connect }); },
    // A connection to one of the panel's ports, or null when nothing listens there.
    open(port, peer) {
      const id = Module._ht_web_net_open(port);
      if (!id) return null;
      peers.set(id, peer);
      return link(id);
    },
  };
})();
