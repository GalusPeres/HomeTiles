# Firmware updates

An update keeps your WiFi, the connection to Home Assistant and the dashboard. Keep the panel powered until it has restarted.

## On the panel { #1-on-device-updater-recommended }

Open **Settings > System** and tap **Update**. If there is a new version, install it. The panel restarts by itself.

::: screen
screen-settings-system | Settings > System with Update | Settings page with the firmware version and the button Update
:::

The same check is in the Web Admin under **Settings > System**.

## With a file { #2-web-admin-ota-upload }

If the panel cannot download the update, or for a test version:

1. Download the plain `.bin` of your exact panel from the [releases](https://github.com/GalusPeres/HomeTiles/releases), **not** the `_factory.bin`.
2. In the Web Admin, open **Settings > System** and choose it under **Firmware file**.
3. Select **Update**. The screen may stay black until the panel restarts.

## Over USB { #3-browser-installer-over-usb }

If the panel cannot be reached over the network, connect it to your computer and use the installer on [Get started](index.md#yours) with **Update**. Your settings stay.

<span id="4-factory-flash-first-installation-full-reset"></span>

**First install** there erases everything. Use it for a new panel or to start from scratch.

## The update fails { #troubleshooting-esp32-p4c6-github-downloads }

Restart the panel and try once more. If the download fails again, update [with a file](#2-web-admin-ota-upload). The panel may restart more than once; check the version afterwards. A stopped update leaves the old version in place.

If it still fails, [report it](faq.md#report-a-crash).

## Update the Bridge too { #bridge }

Panel and Bridge belong together. Newer functions need both up to date, while older panels keep working with a newer Bridge.

??? info "Which function needs which version"
    | Function | HomeTiles | Bridge |
    | --- | --- | --- |
    | Pages built by Claude, ChatGPT or automations | v0.9.14 | v0.9.14 |
    | Camera popup and full screen as a still picture | v0.9.14 | v0.9.14 |
    | Time from Home Assistant without internet | v0.9.14 | v0.9.14 |
    | Hours in the Weather tile, consumers in Power Flow | v0.9.14 | any |
    | Night mode in Home Assistant | v0.9.12 | v0.9.14 |
    | Swipe animation on ESP32-P4 v3.x, all relays of the Guition ESP32-4848S040 | v0.9.13 | any |
    | Correct running month in the Energy popup's Year | any | v0.9.13 |
    | Live video on tiles | v0.9.12 | v0.9.12 |
    | Push buttons, encoders, DHT sensors, LED strips | v0.9.12 | v0.9.12 |
    | Fixed ports and address of Home Assistant | any | v0.9.12 |
    | Night mode on the panel, swipe animation, exFAT cards, two sensors in Power Flow | v0.9.12 | any |
    | Sounds on media players, timers on ESP32-S3, Close Popup After | v0.9.11 | v0.9.11 |
    | Messages, timers, screensaver switch, Back to Home After | v0.9.10 | v0.9.10 |
    | Rain radar and webcams | v0.9.8 | v0.9.8 |
    | Vacuum tile | v0.9.7 | v0.9.7 |
    | Sensor history 30D and 1H, Energy Year and Week | v0.9.6 | v0.9.6 |
    | Media: speakers, source, library; pairing by IP address | v0.9.4 | v0.9.4 |
    | Voice assistant | v0.9.2 | v0.9.2 |
    | Direct link without MQTT | v0.9.0 | v0.9.0 |
    | Lock, Alarm Panel and Fan tiles | v0.8.0 | v0.8.0 |
    | Built-in camera | v0.7.0 | v0.7.0 |

## Back to an older version { #older-version }

The panel only offers newer versions. An older one goes in [with a file](#2-web-admin-ota-upload). Make an [export](web-admin.md#import-export) first.

<a id="going-back-to-v080"></a>

### To v0.8.0 { #to-v080 }

v0.8.0 only knows the classic layout and needs MQTT.

1. In the Web Admin, switch to **Classic** under **Global > Layout**, and make sure no tile is red. The panel now shows what v0.8.0 will show.
2. Upload the plain v0.8.0 `.bin`.
3. If the panel used the direct link: enter the MQTT broker again, delete the panel's entry of the Bridge in Home Assistant, and add it again over MQTT.

Layouts, pages and the light theme stay stored and come back with the next update.

<a id="going-back-to-v06x"></a>

### To v0.6.x { #to-v06x }

v0.6.x knows no half tiles; they appear whole and can overlap.

1. Give every tile a whole position and size, without 0.5. Think of back tiles, Climate tiles of 1.5 and the screensaver.
2. Upload the older plain `.bin`.

An export with half tiles cannot be imported there. Make a second export after step 1 if you need one.

<span id="building-from-source"></span>

To build your own firmware, see [CONTRIBUTING.md](https://github.com/GalusPeres/HomeTiles/blob/main/CONTRIBUTING.md).
