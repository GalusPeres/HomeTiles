// The log reader and flasher share one document after an internal page change.
// Keep ownership exclusive until the current operation has released its port.
// Another tab of this site may hold it, too (serial-guard.mjs opens them): its
// log gives way in the same manner before a flash starts here.
export class SerialAccess {
  constructor(channel = null) {
    this.owner = null;
    this.installerPending = false;
    this.disconnectLogs = null;
    this.listeners = new Set();
    this.channel = channel;
    channel?.addEventListener("message", ({ data }) => this.answer(data));
  }

  async answer(data) {
    if (data?.type !== "installer-needs-usb" || this.owner !== "logs") return;
    this.channel.postMessage({ type: "log-holds-usb", id: data.id });
    try { await this.disconnectLogs(); } catch { /* the flash then says why */ }
    this.channel.postMessage({ type: "log-gave-usb", id: data.id });
  }

  // Resolves once no other tab's log holds a port, soon where none answers.
  freeOtherTabs(answerMs = 250, releaseMs = 4000) {
    const { channel } = this;
    if (!channel) return Promise.resolve();
    const id = crypto.randomUUID();
    return new Promise((resolve) => {
      let holding = 0;
      let timer;
      const done = () => { clearTimeout(timer); channel.removeEventListener("message", heard); resolve(); };
      const heard = ({ data }) => {
        if (data?.id !== id) return;
        if (data.type === "log-holds-usb") {
          holding += 1;
          clearTimeout(timer);
          timer = setTimeout(done, releaseMs);
        } else if (data.type === "log-gave-usb" && --holding <= 0) done();
      };
      channel.addEventListener("message", heard);
      timer = setTimeout(done, answerMs);
      channel.postMessage({ type: "installer-needs-usb", id });
    });
  }

  acquire(owner) {
    if (this.owner !== null || (owner === "logs" && this.installerPending)) return false;
    this.owner = owner;
    this.notify();
    return true;
  }

  release(owner) {
    if (this.owner !== owner) return;
    this.owner = null;
    this.notify();
  }

  async requestInstallerPort(serial) {
    if (this.installerPending || this.owner === "installer") throw new Error("The installer is already using USB.");
    this.installerPending = true;
    this.notify();
    try {
      // Open the chooser in the click gesture. Cancelling it leaves capture
      // untouched; only a selected port triggers the awaited reader cleanup.
      const port = await serial.requestPort();
      if (this.owner === "logs") await this.disconnectLogs();
      await this.freeOtherTabs();
      if (!this.acquire("installer")) throw new Error("The serial connection is still in use.");
      return port;
    } finally {
      this.installerPending = false;
      this.notify();
    }
  }

  subscribe(listener) {
    this.listeners.add(listener);
    return () => this.listeners.delete(listener);
  }

  notify() {
    for (const listener of this.listeners) listener(this.owner);
  }
}

export const serialAccess = new SerialAccess(
  typeof window !== "undefined" && "BroadcastChannel" in window ? new BroadcastChannel("hometiles-usb") : null);
