# Bridge

The HomeTiles Bridge is the integration that connects your panels with Home Assistant. It sends states to the panel and carries out what you tap, over an encrypted link in your own network. Nothing goes through a cloud.

<a id="requirements"></a><a id="installation"></a><a id="via-hacs-recommended"></a><a id="manual"></a>

## Install it { #install }

You need Home Assistant 2025.11 or newer.

1. Open the Bridge in the Home Assistant Marketplace with this button:

    [![Open the HomeTiles Bridge repository in the Marketplace](https://my.home-assistant.io/badges/hacs_repository.svg)](https://my.home-assistant.io/redirect/hacs_repository/?owner=GalusPeres&repository=HomeTiles-Bridge&category=integration)

2. Select **Download**.
3. Restart Home Assistant.

The Marketplace also brings the updates; restart Home Assistant after each one. Without the button or the Marketplace, see [Advanced setup](advanced-setup.md#without-the-button).

<a id="encrypted-commands"></a><a id="adding-a-panel"></a>

## Pair a panel { #pair-a-panel }

1. On the panel, tap **Pair**, in the first setup or later under **Settings > System**. Home Assistant can now find it for two minutes.
2. In Home Assistant, open **Settings > Devices & services**. The panel stands under **Discovered**: select **Add**.
3. Both show six digits. Confirm on both sides, but only if they are the same.

::: steps
setup-pair | On the panel: Pair | The panel's setup with the button Pair
ha-discovered | In Home Assistant: Add | Home Assistant shows the discovered panel with Add
ha-number | The numbers match: confirm | Home Assistant asks to compare the number 847 170
setup-number | On the panel: Confirm | The panel shows the same number 847 170
:::

Every panel becomes a device of its own. Pair further panels the same way.

**Home Assistant does not find it?** It searches with mDNS, which VLANs, guest networks and Docker without host networking often block. Tap **Pair**, then choose **Add integration > HomeTiles Bridge > Panel by IP address** and enter the address shown under **Settings > Network**. A fixed address in your router helps.

**Unpair** on the panel under **Pairing**, or in the Bridge options under **Security**. After that it counts as a new panel.

<a id="configuration"></a><a id="panel-settings"></a><a id="entity-configuration"></a>

<a id="retired-automatic-sensors"></a>

## Which entities a panel may use { #entities }

| Your panel | It finds |
| --- | --- |
| Paired, with a [Web Admin password](web-admin.md#web-admin-password) | Every entity. The Bridge learns from the panel which ones its tiles use. |
| Without a password | Only what you release here |

To release entities, open **Settings > Devices & services > HomeTiles Bridge > Configure** and choose them under **Entity configuration**. The selection counts for all panels.

Two options there concern [locks and alarm panels](tiles.md#lock-security):

- **Codes for locks and alarm panels:** for devices that accept a wrong code. The Bridge then checks it.
- **Allow opening without a code:** only for devices that have no code.

### Energy Dashboard { #energy-dashboard }

For [Energy](tiles.md#energy) tiles, switch on electricity, gas or water under **Configure > Energy Dashboard**. Each needs its data in Home Assistant's [Energy Dashboard](https://my.home-assistant.io/redirect/energy/).

<a id="experimental-camera-transport"></a>

## Network and ports { #ports }

If a firewall or VLAN stands between them, allow these connections from the panel to Home Assistant:

| TCP port | For |
| --- | --- |
| `8140` to `8147` | States, taps and everything else |
| `8124` to `8131` | Camera pictures and sound |

**A fixed port,** for a firewall rule or a container: in the options of the entry **HomeTiles Bridge**, under **Network ports**. It counts after a restart of Home Assistant. A panel keeps the first port it got; after a change, add it again.

**Home Assistant in a container without host networking:** the panel then gets an address it cannot reach. Give it the right one when you add it by IP address, or later under **Configure > Panel settings**: **Address of Home Assistant for the panel**.

The Bridge converts camera video to the size of the panel. This takes some computing power in Home Assistant while a camera is open.

<a id="rain-radar-and-webcams"></a>

## Rain radar and webcams { #radar }

The Bridge fetches the pictures of [Camera / Picture](tiles.md#camera) tiles every 10 minutes and keeps them for 24 hours, in the folder `hometiles_cameras` of your configuration. A radar place needs about 6 MB, a webcam up to 14 MB.

- Each place and webcam is also a camera in Home Assistant, for example `camera.ht_radar_home`.
- The radar comes from RainViewer. If it fails, the DWD steps in for Germany and NASA elsewhere. Only your location, rounded to about 10 km, leaves your network.
- **Radar source** in the Web Admin under **Settings > System** takes another address for emergencies. Empty is the normal setting.

## Security { #security }

| Protection | What it does |
| --- | --- |
| **Pairing** | Every message between panel and Bridge is encrypted and signed. A recorded command cannot be sent again. |
| **Web Admin password** | Only you can change the dashboard and the settings. |
| **Lock and alarm codes** | Home Assistant checks them. They work only on a paired panel with a password. |
| **PINs** | Keep children out of Settings and folders. They are no login. |

The protocol is described in [bridge-link.md](https://github.com/GalusPeres/HomeTiles/blob/main/docs-dev/bridge-link.md) and [command-encryption.md](https://github.com/GalusPeres/HomeTiles/blob/main/docs-dev/command-encryption.md).

<a id="display-settings"></a><a id="control-the-displayed-view"></a><a id="messages-and-notifications"></a><a id="voice-assistant"></a><a id="built-in-camera"></a><a id="local-hardware-entities"></a>

## What you can do with a panel { #in-home-assistant data-toc-label="Automations and voice" }

The panel's entities, opening a view from an automation, messages, the voice assistant and the built-in camera are described under [In Home Assistant](home-assistant.md).

<a id="mqtt-topics-reference"></a>

## MQTT { #mqtt }

Panels need no MQTT broker. If you still use one, [Advanced setup](advanced-setup.md#using-mqtt-instead) describes the setup, the move to the direct link and the topics.
