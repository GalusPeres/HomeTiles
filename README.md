<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-brand-dark.png">
  <img src="docs/images/readme-brand-light.png" alt="HomeTiles" height="73">
</picture>

Touch dashboards for Home Assistant on ESP32 displays.<br>
Lights, climate, sensors, energy, weather, cameras and more on a 4 to 10.1 inch touch screen.

<a href="https://galusperes.github.io/"><img src="docs/images/readme-nav-docs.png" alt="Documentation" height="42"></a>
<a href="https://galusperes.github.io/installer/"><img src="docs/images/readme-nav-flasher.png" alt="Online flasher" height="42"></a>
<a href="https://github.com/GalusPeres/HomeTiles/releases/latest"><img src="docs/images/readme-nav-firmware-v099.png" alt="Firmware v0.9.9" height="42"></a>
<a href="https://github.com/GalusPeres/HomeTiles-Bridge/releases/latest"><img src="docs/images/readme-nav-bridge-v099.png" alt="HomeTiles Bridge v0.9.9" height="42"></a>
<a href="https://buymeacoffee.com/galusperes"><img src="docs/images/readme-nav-coffee.png" alt="Buy Me a Coffee" height="42"></a>
<a href="LICENSE"><img src="docs/images/readme-nav-license.png" alt="MIT License" height="42"></a>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-hero-v099-dark.png">
  <img src="docs/images/readme-hero-v099-light.png" alt="HomeTiles Home page with sensor graphs, the power flow and the media player on a 10.1 inch display, and in the light theme with the rain radar on a display mounted upright. Every tile opens a popup with its controls and history." width="100%">
</picture>

</div>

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

<img src="docs/images/v099-tiles.png" alt="Tiles for weather, lights, a fan, sensors, a vacuum, a lock, a coffee machine and status chips, and below them the power flow, sensor graphs and looks, energy bars, the rain radar and a webcam" width="100%">

### Web Admin

Build the dashboard in the browser; the Web Admin preview matches the display.

<img src="docs/images/readme-webadmin-v090.png" alt="Web Admin with the live preview of the Home page, its page fields and the tile settings" width="100%">

## New in v0.9.0

<p align="center">
<img src="docs/images/v09-overview.png" alt="Page overview" width="48%">
<img src="docs/images/v09-settings-0.png" alt="Settings on the display" width="48%"><br>
<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-caption-v09-row1-dark.svg">
  <img src="docs/images/readme-caption-v09-row1-light.svg" alt="Page overview · Settings on the display" width="97%">
</picture>
</p>

- **[Direct link to Home Assistant](https://galusperes.github.io/installer/#set-up-the-display):** press Pair on the display and add it in Home Assistant. No MQTT broker needed; existing MQTT setups keep working.
- **[Head bar and pages](https://galusperes.github.io/device-ui/#head-bar-and-pages):** fewer, larger tiles under a head with title, time and gear, up to five folders as pages beside Home, and an [upright layout](https://galusperes.github.io/device-ui/#layouts) for ESP32-P4 displays.
- **[Light theme](https://galusperes.github.io/device-ui/#light-theme):** Dark, Light or Automatic, on the display and in the Web Admin.
- **[New Settings](https://galusperes.github.io/device-ui/#settings):** on the display, with a first-start setup in four steps.
- **[Entity picker](https://galusperes.github.io/web-admin/#creating-a-tile):** searches every entity like Home Assistant, with Recent and Favorites on top.
- **[Clock](https://galusperes.github.io/tiles/#clock) and [Camera](https://galusperes.github.io/tiles/#camera) tiles:** analog and wall clocks, camera tiles that show the picture, and cameras in full screen.

## Updating from v0.8.0

1. Update HomeTiles Bridge to v0.9.0 and [export your dashboard](https://galusperes.github.io/web-admin/#import-export), then update the display.
2. **No MQTT broker needed:** on the display, tap **Pair** under **Settings → System → Security**. Home Assistant shows **Connect the panel**; select **Submit** and compare the number. [More](https://galusperes.github.io/advanced-setup/#moving-from-mqtt-to-the-direct-link)
3. **Every entity in the picker:** on the display, tap **Allow** next to **Web Admin password** under **Settings → System → Security**, then set the password in the Web Admin under **Settings → System** within two minutes. [More](https://galusperes.github.io/advanced-setup/#choosing-entities)
4. **New layout:** your tiles stay in the classic layout. In the Web Admin, open **Global → Change layout**, place the tiles for the head bar layout and select **Switch**. [More](https://galusperes.github.io/web-admin/#layouts)

[All changes](docs/releases/v0.9.0.md)

## Help

[Firmware updates](https://galusperes.github.io/updating/) · [Troubleshooting](https://galusperes.github.io/faq/) · [Report a problem](https://github.com/GalusPeres/HomeTiles/issues) · [Contribute](CONTRIBUTING.md) · [Architecture](ARCHITECTURE.md)

HomeTiles is free and open source under the [MIT License](LICENSE).
