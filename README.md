<div align="center">

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-brand-dark.png">
  <img src="docs/images/readme-brand-light.png" alt="HomeTiles" height="73">
</picture>

Touch dashboards for Home Assistant on ESP32 displays.<br>
Lights, climate, sensors, energy, weather, cameras and more on a 4 to 10.1 inch touch screen.

<a href="https://galusperes.github.io/"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-nav-demo.png"><img src="docs/images/readme-nav-demo-light.png" alt="Live demo" height="42"></picture></a>
<a href="https://galusperes.github.io/first-dashboard/"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-nav-docs.png"><img src="docs/images/readme-nav-docs-light.png" alt="Documentation" height="42"></picture></a>
<a href="https://galusperes.github.io/"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-nav-flasher.png"><img src="docs/images/readme-nav-flasher-light.png" alt="Online flasher" height="42"></picture></a>
<a href="https://github.com/GalusPeres/HomeTiles/releases/latest"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-nav-firmware-v0914.png"><img src="docs/images/readme-nav-firmware-v0914-light.png" alt="Firmware v0.9.14" height="42"></picture></a>
<a href="https://github.com/GalusPeres/HomeTiles-Bridge"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-nav-bridge-v0914.png"><img src="docs/images/readme-nav-bridge-v0914-light.png" alt="HomeTiles Bridge v0.9.14" height="42"></picture></a>
<a href="https://buymeacoffee.com/galusperes"><picture><source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-nav-coffee.png"><img src="docs/images/readme-nav-coffee-light.png" alt="Buy Me a Coffee" height="42"></picture></a>

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-hero-v0912-dark.png">
  <img src="docs/images/readme-hero-v0912-light.png" alt="The Home page on a 10.1 inch panel: lights, weather, music, power flow, blinds, a timer and sensors" width="100%">
</picture>

</div>

## Features

- **Runs on the panel itself.** The firmware draws the dashboard, no tablet and no browser on the wall.
- **Set up in your browser.** Place the tiles in the Web Admin and see them the way the panel shows them. No YAML.
- **Or let an AI build it.** Tell Claude or ChatGPT what you want, and the page is on the panel a moment later. [How it works](https://galusperes.github.io/ai/)
- **Direct link to Home Assistant.** Encrypted and in your own network, without a cloud or an MQTT broker.
- **24 tile types,** from switches, climate and media to power flow, cameras, locks and a robot vacuum. [See all tiles](https://galusperes.github.io/tiles/)
- **Dark and light theme, landscape and upright, nine languages,** and updates over WiFi.

No panel yet? Try the [live demo](https://galusperes.github.io/) in your browser.

## Supported panels

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-sizes-dark.png">
  <img src="docs/images/readme-sizes-light.png" alt="The same dashboard on panels with 10.1, 8, 7, 5, 4.3 and 4 inches, to scale" width="100%">
</picture>

| Size | Panels |
| --- | --- |
| **10.1&nbsp;inch** | **Guition JC8012P4A1** · Waveshare LCD-10.1 (P4) · Elecrow CrowPanel Advanced 10.1 |
| **8&nbsp;inch** | **Waveshare LCD-8 (P4)** |
| **7&nbsp;inch** | Guition JC1060P470C · Waveshare LCD-7B (P4 and S3) · Guition JC1060F570C\* · Waveshare LCD-7 (P4 and S3)\* |
| **5&nbsp;inch** | **M5Stack Tab5** · BIGTREETECH Panda Touch · Waveshare LCD-5 (P4) · Waveshare LCD-5B (S3)\* |
| **4.3&nbsp;inch** | Guition JC4880P443 · Waveshare LCD-4.3 (P4) |
| **4&nbsp;inch** | **Waveshare LCD-4B (P4)** · Waveshare LCD-4B (S3) · Waveshare LCD-4 (S3) · Waveshare 86 Panel ETH-2RO · **Guition ESP32-4848S040** · Golden Security GS-T3E · Panlee ZX3D95CE01S · AVATTO HA-XS01\* |

**Bold:** the maintainer's own panels, every version is tested on them completely.<br>
\* New, not or only partly confirmed on a real panel yet. Some panels come in several revisions with their own firmware: see the [full list](https://galusperes.github.io/panels/) and [which one to buy](https://galusperes.github.io/panels/#which-one).

## Get started

1. **[Flash the panel](https://galusperes.github.io/)** in Chrome or Edge with a USB cable.
2. **Install [HomeTiles Bridge](https://github.com/GalusPeres/HomeTiles-Bridge)** in Home Assistant through the Marketplace (HACS before Home Assistant 2026.11):

   [![Open your Home Assistant instance and open the HomeTiles Bridge repository in the Marketplace.](https://my.home-assistant.io/badges/hacs_repository.svg)](https://my.home-assistant.io/redirect/hacs_repository/?owner=GalusPeres&repository=HomeTiles-Bridge&category=integration)

3. **Pair the panel:** Home Assistant finds it, and both show the same number.
4. **Add your tiles** in the Web Admin: [your first dashboard](https://galusperes.github.io/first-dashboard/). Or [let an AI build them](https://galusperes.github.io/ai/).

## Screenshots

### Pages

<picture>
  <source media="(prefers-color-scheme: dark)" srcset="docs/images/readme-pages-v0912-dark.png">
  <img src="docs/images/readme-pages-v0912-light.png" alt="Four pages: lights by room, climate and blinds, energy with power flow and graphs, and the house with lock, alarm, vacuum and a camera" width="100%">
</picture>

### Popups

<img src="docs/images/readme-popups-v099.png" alt="Popups for a light, climate, weather, the media player and its speakers, sensor history in the light theme, the rain radar, a webcam and a robot vacuum" width="100%">

### Web Admin

<img src="docs/images/readme-webadmin-v0912.webp" alt="Web Admin with the live preview of the Home page and the settings of the selected tile" width="100%">

## New in v0.9.14

- **Faster on every panel:** pages turn sooner, lists scroll without tearing, cameras play more smoothly on ESP32-S3 panels.
- **Built by Claude or ChatGPT:** say what you want, and the page is on the panel. [How to set it up](https://galusperes.github.io/ai/)
- **The next hours** in the Weather tile, and up to five consumers in Power Flow.
- **Camera as a still picture:** the popup shows a new one every few seconds instead of the video.
- **Swipes** that work the same on every panel, and one switch to turn them off.
- **[HomeTiles for Windows](https://galusperes.github.io/windows/):** no panel yet? Run it on your PC (preview).

[All changes](https://github.com/GalusPeres/HomeTiles/releases) · [Coming from v0.8.0 or older](https://galusperes.github.io/advanced-setup/#from-mqtt)

## Help

[Firmware updates](https://galusperes.github.io/updating/) · [Troubleshooting](https://galusperes.github.io/faq/) · [Report a problem](https://github.com/GalusPeres/HomeTiles/issues) · [Contribute](CONTRIBUTING.md) · [Architecture](ARCHITECTURE.md)

HomeTiles is free and open source under the [MIT License](LICENSE).
