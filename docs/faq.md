# Troubleshooting

Look for what you see. Most problems are solved by a restart of the panel or an update of panel and Bridge.

<a id="connection-pairing"></a>

## Connection { #connection }

<a id="the-display-is-missing-in-home-assistant-i-deleted-it-there"></a><a id="display-not-discovered"></a>

### Home Assistant does not find the panel { #not-found }

1. Tap **Pair** again. Home Assistant can find the panel for two minutes.
2. Is the Bridge installed, and was Home Assistant restarted afterwards?
3. Are both in the same network? VLANs, guest networks and Docker without host networking block the search. Then add the panel [by its IP address](bridge.md#pair-a-panel).
4. Was this panel set up before? Then Home Assistant shows **Connect the panel** at its existing entry instead of a new one.

<a id="tiles-show-no-data"></a>

### Paired, but the tiles show no values { #no-values }

1. **Settings > System** on the panel should say **Connected**. If not, a firewall may block the [ports](bridge.md#ports).
2. Without a [Web Admin password](web-admin.md#web-admin-password), only entities you [released in the Bridge](bridge.md#entities) reach the panel.
3. With MQTT, **Device topic base** and **Home Assistant prefix** must be the same on both sides.

<a id="states-arrive-but-commands-or-updates-fail"></a>

### Values arrive, but nothing reacts { #stuck }

Lights do not switch, the Web Admin does not open, or an update stops halfway: the WiFi connection hangs. A restart from the menu may not be enough.

1. Unplug the panel for 10 seconds.
2. If that does not help, restart the router.

<a id="what-happens-if-home-assistant-or-the-mqtt-broker-is-offline"></a>

### Home Assistant is offline { #offline }

The panel keeps running and connects again by itself. Switches and sensors [wired to it](hardware-io.md) work meanwhile.

<a id="ap-mode-basics"></a>

### The hotspot { #hotspot }

Its password is `12345678`; the panel also shows a QR code. It turns off after 10 minutes. While it is on, the panel is not connected to Home Assistant.

## Tiles and camera { #tiles-camera }

<a id="the-camera-tile-asks-for-a-newer-bridge-or-never-shows-video"></a>

### No camera video { #no-camera-video }

1. Update the Bridge and restart Home Assistant.
2. Does the camera work in Home Assistant itself?
3. Allow the panel to reach Home Assistant on the ports `8124` to `8131`.
4. Look for FFmpeg or camera errors in the Home Assistant log.

A camera that only sends single pictures is as slow as its source.

### The Energy tile is empty { #empty-energy }

Set up Home Assistant's Energy Dashboard, and switch on electricity, gas or water in the [Bridge options](bridge.md#energy-dashboard).

<a id="a-local-hardware-entity-is-missing-in-home-assistant"></a>

### A wired switch or sensor is missing { #missing-io }

Save the assignment in the Web Admin under **Settings > I/O**. Tiles on this panel find it at once. If Home Assistant does not, update the Bridge, restart Home Assistant and save again.

<a id="display-behavior"></a>

## Screen { #screen }

<a id="forgot-the-settings-or-folder-pin"></a>

### Forgotten PIN { #forgotten-pin }

The factory PIN **466384537** (HOMETILES on a phone keypad) opens Settings and every protected folder. Then set a new one in the [Web Admin](web-admin.md#settings-access).

<a id="ghost-images-shadows-of-previous-content-waveshare"></a>

### Faint shadows of the last picture { #ghost-images }

Some LCDs keep a trace of a still picture for a while, above all when they are cold. It fades. A shorter **Sleep** time helps.

<a id="the-esp32-s3-screen-briefly-goes-black-while-saving"></a>

### ESP32-S3: black for a moment while saving { #s3-black }

This is intended: the light goes off while the panel writes, so you do not see a shifted picture. It must come back at once. If not, [report it](#report-a-crash).

<a id="the-display-briefly-flashes-blue-when-saving-or-updating-waveshare"></a>

### Waveshare: a short blue flash { #blue-flash }

It can appear while the panel saves or updates. It does no harm.

<a id="the-tab5-dims-itself-when-enabling-ap-mode-or-after-a-reboot"></a>

### Tab5: dark after a restart { #tab5-dim }

It dims for a moment to save power while the WiFi starts, then returns to your brightness.

## Updates and crashes { #updates-crashes }

<a id="the-screen-goes-black-during-a-web-admin-ota-upload"></a><a id="mqtt-disconnects-during-updates"></a>

### Black screen during an update { #black-update }

Normal. Keep the panel powered until it has restarted.

<a id="the-update-check-fails-even-though-wifi-works"></a><a id="the-update-check-says-up-to-date-but-i-expected-an-update"></a><a id="the-github-update-download-fails-or-the-device-restarts-during-it"></a>

### No update found, or the download fails { #no-update }

Restart the panel and check again. Compare the version with the [latest release](https://github.com/GalusPeres/HomeTiles/releases/latest). If the download keeps failing, update [with a file](updating.md#2-web-admin-ota-upload) or [over USB](updating.md#3-browser-installer-over-usb).

<a id="wifi-or-mqtt-stops-responding-and-the-panel-restarts"></a><a id="the-display-crashed-or-restarted-by-itself"></a>

### The panel restarts by itself { #report-a-crash data-toc-label="Report a crash" }

Please report it, with the logs:

1. In the Web Admin, open **Settings > Screenshot & Diagnostics** and select **Download crash log**.
2. If there is a core dump, download it too and put it into a `.zip`.
3. If the panel restarts again and again, read it over USB with [Device logs](device-logs.md).
4. [Open an issue](https://github.com/GalusPeres/HomeTiles/issues) with your exact panel, the version, what you did, and the files.

A core dump can contain names of tiles and values. If you do not want to share that, send only the crash log.
