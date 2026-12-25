# Advanced setup

Everything beyond the normal way on [Get started](index.md): flashing without the browser, the panel's first setup in detail, the Bridge without the Marketplace, and MQTT.

<a id="the-first-start-setup"></a>

## The panel's first setup { #first-setup }

A new panel starts with a setup in four steps. You can leave it at any time and finish it later under **Settings > System > Setup**.

::: popups
setup-basics | 1. Language, time zone, theme, layout | First setup, step 1: basic settings
setup-wifi | 2. Your WiFi | First setup, step 2: the networks around
:::

1. **Basic settings:** language, time zone, dark or light, landscape or portrait, and the rotation.
2. **Connect to WiFi:** choose your network. **Set up with your phone** opens a hotspot of the panel instead (password `12345678`).
3. **Add to Home Assistant:** tap **Pair** and follow [Pair a panel](bridge.md#pair-a-panel).
4. **Add your tiles:** shows the address of the Web Admin. Continue with [Your first dashboard](first-dashboard.md).

<a id="pairing"></a><a id="choosing-entities"></a><a id="security"></a><a id="multiple-displays"></a>

## Flash without the browser { #manual-flashing }

If the installer on [Get started](index.md#yours) does not work for you, use [esptool](https://docs.espressif.com/projects/esptool/en/latest/esp32/installation.html) or [Espressif's Flash Download Tool](https://www.espressif.com/en/support/download/other-tools). This erases everything on the panel, so [export your dashboard](web-admin.md#import-export) first.

1. Download the `_factory.bin` of your exact panel from the [latest release](https://github.com/GalusPeres/HomeTiles/releases/latest). Model and revision must match; V1 and V2, LCD-7 and LCD-7B, P4 and S3 are not interchangeable.
2. Erase the flash and write the file at `0x0`:

    ```text
    python -m esptool --port COM3 chip-id
    python -m esptool --port COM3 write-flash --erase-all 0x0 your_panel_factory.bin
    ```

    Replace `COM3` with your port, on Linux for example `/dev/ttyACM0`. In the Flash Download Tool, choose the chip, **UART** and the port.

3. Wait until the check at the end is done, then restart the panel.

!!! warning "ESP32-P4: check the revision of the chip"
    `chip-id` shows it. Normal images are for revisions before v3 (1 to 199). Images with `_rev3` and those for the JC8012P4A1 V3 and JC1060P470C V3 are for v3.1 and newer (301 to 399). esptool does not stop you from writing the wrong one.

Never write a plain update `.bin` at `0x0`. To keep your settings, use [Firmware updates](updating.md).

## Flashing does not work { #flashing-problems }

- **No serial port:** use a data cable and another USB port, and close other serial programs.
- **It cannot connect:** hold **BOOT** while connecting, and let go when it starts.
- **Wrong chip or revision:** compare the label on the back with the model you chose.
- **It stopped halfway:** connect again and repeat it. A stopped update leaves the old version in place; a stopped first install has to be done again.

A black screen afterwards? See [Troubleshooting](faq.md).

## The Bridge without the button { #without-the-button }

<a id="manual"></a>

- **By hand in the Marketplace:** open **Settings > Marketplace**, select **Add from link**, enter `https://github.com/GalusPeres/HomeTiles-Bridge`, download **HomeTiles Bridge** and restart Home Assistant. Before Home Assistant 2026.11 the Marketplace was HACS: there, use **Custom repositories** in its menu and the type **Integration**.
- **Without the Marketplace:** copy `custom_components/tab5_lvgl` from the [Bridge repository](https://github.com/GalusPeres/HomeTiles-Bridge) into the `custom_components` folder of Home Assistant and restart it.

<a id="moving-from-mqtt-to-the-direct-link"></a>

## From MQTT to the direct link { #from-mqtt }

A panel set up over MQTT keeps working. The direct link is encrypted and needs no broker. To move:

1. Update the Bridge and the panel.
2. On the panel, tap **Pair** under **Settings > System**.
3. Home Assistant shows **Connect the panel** for the existing device. Select **Submit** and compare the number.

::: steps
ha-connect | The panel is already known: connect it | Home Assistant: Connect the panel, with Submit
:::

The device keeps its area, names and entities. The panel forgets the broker by itself. If it shows **Paired** although it uses MQTT, unpair it first, then tap **Pair**.

<a id="using-mqtt-instead"></a>

## With an MQTT broker { #using-mqtt }

Only if you want to use the panel's topics elsewhere:

1. Install a broker. On Home Assistant OS, install the **Mosquitto broker** app under **Settings > Apps**, add a user for it under **Settings > People > Users**, and confirm the discovered **MQTT** integration. For other installations see the [MQTT integration](https://www.home-assistant.io/integrations/mqtt/#setting-up-a-broker).
2. In the panel's Web Admin, open **Settings > System > MQTT** and enter the broker's IP address, port `1883`, user and password. With the Mosquitto app, use the IP address of Home Assistant, not `core-mosquitto`. Keep **Device topic base** and **Home Assistant prefix**.
3. Save. Home Assistant shows **Panel discovered** under **Settings > Devices & services**; select **Add**.

If it is not discovered, choose **Add integration > HomeTiles Bridge** and enter the same topic base and prefix. Each panel needs its own base, all share one prefix (`ha/statestream`).

Entity states use `<prefix>/<entity>/...`. The Bridge sends them itself; Home Assistant's Statestream integration is not needed. On the direct link the same topics travel over the link.

??? info "List of topics"
    `{id}` is the panel's device ID, `<base>` its topic base.

    | Topic | Direction | Purpose |
    | --- | --- | --- |
    | `<base>/stat/connected` | Panel to HA | Connection status |
    | `<base>/view/catalog/*` | Panel to HA | Available navigation targets |
    | `<base>/stat/view` | Panel to HA | Confirmed current view |
    | `<base>/cmnd/view` | HA to panel | Navigate to a current target |
    | `<base>/cmnd/value` | Panel to HA | Validated Number, Select, or Date/Time edit |
    | `<base>/stat/value` | HA to panel | Editable command result |
    | `tab5_lvgl/config/{id}/bridge` | Panel to HA | Device and local I/O announcement |
    | `tab5_lvgl/config/{id}/bridge/apply` | HA to panel | Configuration |
    | `tab5_lvgl/config/{id}/bridge/icons` | HA to panel | Icon updates |
    | `tab5_lvgl/config/{id}/history/*` | Both | Sensor history |
    | `tab5_lvgl/config/{id}/weather/*` | Both | Weather forecasts |
    | `tab5_lvgl/config/{id}/energy/*` | Both | Energy data |
    | `<base>/cmnd/light` | Panel to HA | Light controls |
    | `<base>/cmnd/switch` | Panel to HA | Compatible on/off controls |
    | `<base>/cmnd/media` | Panel to HA | Media controls |
    | `<base>/cmnd/climate` | Panel to HA | Climate controls |
    | `<base>/cmnd/cover` | Panel to HA | Cover controls |
    | `<base>/cmnd/scene` | Panel to HA | Scene/script activation or button press |
    | `<base>/cmnd/camera` | Panel to HA | Open/close a camera session |
    | `<base>/stat/camera` | HA to panel | Camera connection and status |
    | `<base>/cmnd/local_camera` | HA to panel | Still image or live stream request for the built-in camera |
    | `<base>/stat/local_camera` | Panel to HA | Built-in camera status (`ready`, `disabled`, `error`) |
    | `<base>/cmnd/display_brightness` | HA to panel | Display brightness (1 to 100 %) |
    | `<base>/stat/display_brightness` | Panel to HA | Current display brightness |
    | `<base>/cmnd/screensaver_brightness` | HA to panel | Screensaver brightness (1 to 100 %) |
    | `<base>/stat/screensaver_brightness` | Panel to HA | Current screensaver brightness |
    | `<base>/cmnd/display_theme` | HA to panel | Theme (`dark`, `light`, `auto`) |
    | `<base>/stat/display_theme` | Panel to HA | Current theme setting |
    | `<base>/cmnd/display_rotation` | HA to panel | Rotation in degrees (one of the panel's steps) |
    | `<base>/stat/display_rotation` | Panel to HA | Rotation and steps, `{"degrees":90,"options":[0,90,180,270]}` |
    | `<base>/cmnd/io/{channel_id}` | HA to panel | Local Switch command (`ON` / `OFF`), or an LED strip's, `{"state":"on","rgb_color":[255,0,0],"effect":"rainbow"}` |
    | `<base>/stat/io/{channel_id}` | Panel to HA | Local Switch, temperature, humidity, or LED strip state, or an event of a push button or encoder, `{"event_type":"turn_right","steps":3}` |

