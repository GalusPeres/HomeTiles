# Device logs

Read live what your panel writes while it runs, for example when it restarts by itself. You need a computer with **Chrome** or **Edge** and a USB data cable.

!!! note ht-device-logs-privacy "Your logs stay locally in your browser. Nothing is uploaded."

1. Connect the panel's USB data port with your computer, and close other serial programs.
2. Select **Connect** and choose the port.
3. Do what causes the problem.
4. Select **Copy log** and paste it into your [issue](faq.md#report-a-crash).

<div class="ht-installer ht-device-logs" data-device-logs>
  <div class="ht-installer-action">
    <div class="ht-device-logs-connection">
      <button type="button" data-log-connect disabled>Connect</button>
      <button type="button" data-log-disconnect disabled>Disconnect</button>
      <span class="ht-installer-status" data-log-status role="status" aria-live="polite">Loading log viewer…</span>
    </div>
  </div>
  <div class="ht-installer-log-panel">
    <div class="ht-installer-log-header">
      <strong>Device log</strong>
      <button type="button" data-log-copy aria-label="Copy device log to clipboard" disabled>Copy log</button>
      <button type="button" data-log-clear disabled>Clear log</button>
      <label class="ht-device-logs-follow"><input type="checkbox" data-log-follow checked> Follow log</label>
      <span class="ht-device-logs-action" data-log-action role="status" aria-live="polite"></span>
    </div>
    <pre data-log-output role="log" aria-label="Device serial log" aria-live="off" tabindex="0"></pre>
    <p class="ht-device-logs-limit" data-log-limit hidden>Older output or long lines were trimmed. Copy the log soon after reproducing the problem.</p>
    <p class="ht-device-logs-limit" data-log-storage role="status" hidden>Browser storage is unavailable. Copy your log before reloading, closing this tab, or leaving the documentation.</p>
    <p class="ht-device-logs-limit" data-log-serial role="status" hidden>Firmware flashing is using the serial connection. Wait for it to finish before connecting.</p>
  </div>
</div>

<noscript>Enable JavaScript to connect to your panel and read its serial log.</noscript>

The log keeps running while you read other pages here; the start page then opens in a new tab. It stays in this tab until you close it, so copy it first.

## Capture a restart

Select **Connect**, then restart the panel under **Settings > System**, or with its **RESET** button. If the connection drops, select **Connect** again.

## No output or no port

- Many cables only charge. Try another one.
- Some panels have two USB ports; use the one for data.
- Close other serial programs, and install the USB driver of your panel if Windows asks for one.

The panel also stores crash logs by itself, see [Report a crash](faq.md#report-a-crash).
