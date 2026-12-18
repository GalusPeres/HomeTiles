<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-brand-dark.png">
  <img src="docs/images/readme-brand-light.png" alt="HomeTiles" height="73">
</picture>

Touch dashboards for Home Assistant on ESP32 displays.<br>
Lights, climate, sensors, energy, weather, cameras and more on a 4 to 10.1 inch touch screen.

<a href="https://galusperes.github.io/"><img src="docs/images/readme-nav-docs.png" alt="Documentation" height="42"></a>
<a href="https://galusperes.github.io/installer/"><img src="docs/images/readme-nav-flasher.png" alt="Online flasher" height="42"></a>
<a href="https://github.com/GalusPeres/HomeTiles/releases/latest"><img src="docs/images/readme-nav-firmware-v0911.png" alt="Firmware v0.9.11" height="42"></a>
<a href="https://github.com/GalusPeres/HomeTiles-Bridge"><img src="docs/images/readme-nav-bridge-v0911.png" alt="HomeTiles Bridge v0.9.11" height="42"></a>
<a href="https://buymeacoffee.com/galusperes"><img src="docs/images/readme-nav-coffee.png" alt="Buy Me a Coffee" height="42"></a>
<a href="LICENSE"><img src="docs/images/readme-nav-license.png" alt="MIT License" height="42"></a>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-hero-v0910-panels-dark.png">
  <img src="docs/images/readme-hero-v0910-panels-light.png" align="top" alt="HomeTiles on a 10.1 inch display with a running timer and a message on the Status card, and on a 4 inch display with the page overview, to scale." width="100%">
</picture>

</div>

<h2>New since v0.9.10<br>New head bar, notifications and timers.</h2>

<p>Much faster on ESP32-S3 · Timer tile · Media on/off and volume<br>
Camera button · Screensaver from Home Assistant · Five new boards</p>

## Get started

You need a compatible display and Home Assistant. Setup takes three steps:

1. [Flash the display](https://galusperes.github.io/installer/) in the browser. Pick your exact model from the [device list](https://galusperes.github.io/#device-support).
2. Install [HomeTiles Bridge](https://github.com/GalusPeres/HomeTiles-Bridge) in Home Assistant through the Marketplace (HACS before Home Assistant 2026.11):

   [![Open your Home Assistant instance and open the HomeTiles Bridge repository in the Marketplace.](https://my.home-assistant.io/badges/hacs_repository.svg)](https://my.home-assistant.io/redirect/hacs_repository/?owner=GalusPeres&repository=HomeTiles-Bridge&category=integration)

3. Pair the display on its screen and add your tiles in the Web Admin.

## Screenshots

### Popups

<img src="docs/images/readme-popups-v099.png" alt="Popups for a light, climate, weather, the media player and its speakers, sensor history in the light theme, the rain radar, a webcam and a robot vacuum" width="100%">

### Tiles

<img src="docs/images/v0910-tiles.png" alt="Tiles for weather, lights, a fan, sensors, a timer, a lock, a coffee machine and status chips, and below them the power flow, sensor graphs and looks, energy bars, the rain radar and a webcam" width="100%">

### Web Admin

Build the dashboard in the browser; the Web Admin preview matches the display.

<img src="docs/images/readme-webadmin-v090.png" alt="Web Admin with the live preview of the Home page, its page fields and the tile settings" width="100%">

## New since v0.9.10

<p align="center">
<img src="docs/images/v0910-home.png" alt="Home page with titles beside the icons and the media tile's volume and more buttons" width="48%">
<img src="docs/images/v0910-status-timers.png" alt="Two voice timers in the head bar, on the Status card and on Timer tiles" width="48%"><br>
Home · Voice timers on the Status card
</p>

<p align="center">
<img src="docs/images/v0910-4b-home.png" alt="Home on a 4-inch display: clock, sensors with graphs and the weather" width="16%">
<img src="docs/images/v0910-4b-status.png" alt="The Status card on a 4-inch display" width="16%"><br>
The same on a 4-inch display (Waveshare ESP32-P4 4B), to scale
</p>

- **[Head bar and Status card](https://galusperes.github.io/device-ui/#notifications-and-timers), completely reworked:** messages and timers as pills in the head, live marks for the microphone and the camera, and the Status card with brightness, volume, messages, timers, the theme and the way to Settings.
- **Much faster on ESP32-S3:** touch, page turns and popups respond far more smoothly than in v0.9.9.
- **[Notifications](https://galusperes.github.io/device-ui/#notifications-and-timers):** messages and timers in the head bar and on the Status card, from Home Assistant's notifications, from automations, and from the panel's own [rules](https://galusperes.github.io/web-admin/#notifications) with sound, icon and a view to open.
- **[Voice timers](https://galusperes.github.io/tiles/#timer):** "Set a timer for 10 minutes" on displays with speaker and microphone, and a Timer tile that starts its own.
- **[Media players](https://galusperes.github.io/tiles/#media):** on/off and Stop in the popup's menu, an easier volume bar, and volume and more buttons on the tile.
- **[Camera button](https://galusperes.github.io/tiles/#camera):** a scene, script or button in the camera popup, for example to open the front door.
- **[Screensaver from Home Assistant](https://galusperes.github.io/bridge/#display-settings):** a switch and a View option to show it, and its times set from Home Assistant.
- **New boards:** Elecrow CrowPanel Advanced 10.1, BIGTREETECH Panda Touch, Golden Security GS-T3E PCB v2.4, Panlee ZX3D95CE01S and Guition JC1060P470C V3.

[All changes](docs/releases/v0.9.10.md)

## Updating from v0.8.0

1. Update HomeTiles Bridge to v0.9.0 and [export your dashboard](https://galusperes.github.io/web-admin/#import-export), then update the display.
2. **No MQTT broker needed:** on the display, tap **Pair** under **Settings → System → Security**. Home Assistant shows **Connect the panel**; select **Submit** and compare the number. [More](https://galusperes.github.io/advanced-setup/#moving-from-mqtt-to-the-direct-link)
3. **Every entity in the picker:** on the display, tap **Allow** next to **Web Admin password** under **Settings → System → Security**, then set the password in the Web Admin under **Settings → System** within two minutes. [More](https://galusperes.github.io/advanced-setup/#choosing-entities)
4. **New layout:** your tiles stay in the classic layout. In the Web Admin, open **Global → Change layout**, place the tiles for the head bar layout and select **Switch**. [More](https://galusperes.github.io/web-admin/#layouts)

[All changes](docs/releases/v0.9.0.md)

## Help

[Firmware updates](https://galusperes.github.io/updating/) · [Troubleshooting](https://galusperes.github.io/faq/) · [Report a problem](https://github.com/GalusPeres/HomeTiles/issues) · [Contribute](CONTRIBUTING.md) · [Architecture](ARCHITECTURE.md)

HomeTiles is free and open source under the [MIT License](LICENSE).
