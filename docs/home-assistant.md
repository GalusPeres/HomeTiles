# In Home Assistant

Every panel is a device in Home Assistant, with its own entities. Use them in automations: dim the panel at night, open the door camera when the bell rings, show a message when the laundry is done.

<a id="display-settings"></a>

## The panel's entities { #entities }

| Entity | Type | What it does |
| --- | --- | --- |
| **Display Brightness** | `light` | The brightness of the screen |
| **Display Standby** | `switch` | On turns the screen off, off wakes it |
| **Screensaver** | `switch` | Shows the screensaver now |
| **View** | `select` | Shows and changes what is [on the screen](#open-a-view) |
| **Messages** | `notify` | Takes [messages](#send-a-message) |
| **Theme** | `select` | Dark, Light or Automatic |
| **Display Rotation** | `select` or `switch` | Turns the picture, in the steps the panel can do |
| **Screensaver Brightness** | `light` | The brightness while the screensaver shows |
| **Screensaver After**, **Display Standby After** | `select` | The time without a touch until then. **Never** switches it off. |
| **Back to Home After**, **Close Popup After** | `select` | The time without a touch until the panel goes Home or closes a popup |
| **Night Mode** | `select`, `time`, `number` | The [night mode](device-ui.md#display) with its times, brightness and the time until the screen is dark again |
| **Take screenshot**, **Screenshot** | `button`, `image` | Takes a picture of what the panel shows, and keeps the last one |

Panels with a camera, a speaker, a microphone or wired [hardware](hardware-io.md) have more; they are described below.

<a id="control-the-displayed-view"></a>

## Open a view { #open-a-view }

The **View** select lists Home, the screensaver, every page and folder, and every tile with a popup. Choose one and the panel opens it. When somebody uses the panel, the select follows.

These actions open a camera for 20 seconds. Put them into an automation that starts when your doorbell rings:

```yaml
actions:
  - action: select.select_option
    target:
      entity_id: select.hall_panel_view
    data:
      option: "Home / Entrance camera [t:12]"
  - delay: "00:00:20"
  - action: select.select_option
    target:
      entity_id: select.hall_panel_view
    data:
      option: "Home"
```

- Copy the option from the select of your own panel. It holds the way to the tile and a number that stays the same.
- For a camera there is a second option that ends in **(Full screen)**.
- If you rename or move the tile, update the text in your automation.
- A PIN of a folder still applies.

<a id="messages-and-notifications"></a>

## Send a message { #send-a-message }

In an automation or a script:

```yaml
actions:
  - action: notify.send_message
    target:
      entity_id: notify.hall_panel_messages
    data:
      message: "The laundry is done"
```

::: admin
head-message | It stands in the head bar, and first as a card in the middle of the screen | Head bar with the message The laundry is done
:::

With an icon and a color of its own:

```yaml
actions:
  - action: tab5_lvgl.send_message
    target:
      entity_id: notify.hall_panel_messages
    data:
      title: Washing machine
      message: The laundry is done
      message_id: washing_machine
      icon: mdi:washing-machine
      color: [33, 150, 243]
```

- A message with the same `message_id` replaces the earlier one.
- `tab5_lvgl.dismiss_message` removes one message, or all of them without an ID.
- The event `tab5_lvgl_message_dismissed` tells you when somebody dismissed one on the panel.

A panel keeps up to eight messages. Many cases need no automation at all: the panel's [own rules](web-admin.md#notifications) can watch an entity themselves.

## More automations { #automations }

Replace the entities with your own.

??? example "Wake the panel when somebody walks by"
    ```yaml
    alias: Wake the hall panel
    triggers:
      - trigger: state
        entity_id: binary_sensor.hall_motion
        to: "on"
    actions:
      - action: switch.turn_off
        target:
          entity_id: switch.hall_panel_display_standby
    ```

??? example "Dim it at sunset, brighten it at sunrise"
    ```yaml
    alias: Hall panel brightness
    triggers:
      - trigger: sun
        event: sunset
        id: evening
      - trigger: sun
        event: sunrise
        id: morning
    actions:
      - action: light.turn_on
        target:
          entity_id: light.hall_panel_display_brightness
        data:
          brightness_pct: "{{ 25 if trigger.id == 'evening' else 90 }}"
    ```

??? example "Screen off while nobody is home"
    ```yaml
    alias: Hall panel off when away
    triggers:
      - trigger: state
        entity_id: zone.home
    actions:
      - action: "switch.turn_{{ 'on' if states('zone.home') | int(0) == 0 else 'off' }}"
        target:
          entity_id: switch.hall_panel_display_standby
    ```

## Let Claude build your pages { #assistant }

Claude, ChatGPT and other AI apps can build and change the panel's pages through Home Assistant. Say "Make a page for the living room with the lights, the heating and the Sonos", and it is on the panel a moment later. "A bit wider", "move the lamp to Lights" and "take that back" work too.

You need v0.9.14 or later on the panel and for the Bridge, a panel connected directly to the Bridge, and an administrator account in Home Assistant. You set it up once:

1. **Allow it on the panel.** In the panel's Web Admin, open **Settings > System** and switch on **Allow setup from Home Assistant** under **Security**. It is off from the start, and every panel has its own switch.
2. **Copy the address.** In Home Assistant, open **Settings > System > AI**. If the **Model Context Protocol** card shows **Enable**, select it. Then copy the address of **HomeTiles** under **Individual URLs**. With this one, the app can set up your panels, but it cannot control anything else in your home.
3. **Connect your AI app** with that address, as shown below, and sign in to Home Assistant when it asks.
4. **Say what you want.** For a first try: "What is on my panel?"

??? example "Claude, on the website or in the app"
    Claude connects from the internet, so your Home Assistant has to be reachable from outside.

    1. Open **Connectors** in Claude's settings and select **Add > Add custom connector**.
    2. Enter `HomeTiles` as the name, paste the address and select **Add**.
    3. Choose **Sign in now** and **Use Claude's published identity**, and select **Add**.
    4. Select **Connect** and log in to Home Assistant.

??? example "ChatGPT"
    ChatGPT's website connects from the internet as well, so your Home Assistant has to be reachable from outside.

    1. Open **Plugins** in ChatGPT, on the website or in the desktop app's settings, and add an MCP server.
    2. Enter `HomeTiles` as the name, paste the address and choose **OAuth** for the authentication.
    3. Create the plugin, select **Continue to Home Assistant** and log in.

??? example "Claude Code, only in your home network"
    Home Assistant does not have to be reachable from outside for this. Create a long-lived access token in your Home Assistant profile under **Security**, then:

    ```bash
    claude mcp add --transport http hometiles http://homeassistant.local:8123/api/mcp/hometiles --header "Authorization: Bearer YOUR_TOKEN"
    ```

The names of buttons in these apps change now and then; Home Assistant keeps [its own guide](https://www.home-assistant.io/integrations/mcp_server/) for them.

**What it finds.** The assistant finds your entities by name, room or device. With a [Web Admin password](web-admin.md#web-admin-password) these are all of them, without one only those you [released in the Bridge](bridge.md#entities).

**What it can do.** It knows every tile type with its sizes and options, and gets a few rules for a tidy page. When a tile gets a new place or grows, the others make room, as when you drag it in the Web Admin. A whole page goes to the panel in one step, and "take that back" undoes one change after the other. It can also set the panel's brightness, standby, screensaver, theme, rotation and night mode, and take a screenshot. An app in your home network, like Claude Code, can look at that picture itself.

**What it cannot do.** It does not reach passwords, the network, files or updates, and only an administrator of Home Assistant can use it.

The same is there as actions for your automations and scripts:

| Action | What it does |
| --- | --- |
| **Read the dashboard** | The pages, or one page with its tiles and free places |
| **Add or change a tile**, **Move a tile**, **Delete a tile** | One tile at a time; tiles in its way make room, the other pages stay as they are |
| **Undo the last change** | Step by step, up to 20 changes back |
| **Export the dashboard**, **Import a dashboard** | The same file as the [backup](web-admin.md#import-export) in the Web Admin, for a panel with the same screen |

## Voice assistant { #voice-assistant }

ESP32-P4 panels with a speaker and a microphone work as a voice satellite for Assist. A card on the panel shows that it listens, what it understood, and the answer; a tap ends it.

1. Turn on **Microphone** on the panel's device in Home Assistant, or under **Settings > Display & Sound** on the panel. It then listens for its wake word.
2. Choose the **Wake word**: Okay Nabu, Hey Jarvis or Alexa.
3. Choose the **Assistant**, the Assist pipeline that answers.

| Entity | What it does |
| --- | --- |
| **Speaker** | A media player: music, announcements and spoken answers |
| **Assist** | The voice satellite |
| **Start Assist** | A button that starts a request without a wake word |
| **Finished speaking detection** | How soon a request ends after you stop talking |

Where sounds and answers play, you set in the Web Admin under [Audio](web-admin.md#audio). While the panel itself plays something, it does not listen for its wake word.

To limit which devices each panel's voice may control or read, see [Voice access per display](voice-access.md).

??? info "Which panels have voice"
    All with an ESP32-P4, except the Guition JC1060P470C V1. Panels with only a speaker connector need a speaker fitted. The maintainer tests it on the Guition JC8012P4A1 V2, Waveshare LCD-4B and LCD-8, and the M5Stack Tab5; owners confirmed the Waveshare LCD-7B. ESP32-S3 panels have no voice; their timers and messages can sound on a media player.

## Built-in camera { #built-in-camera }

A panel with a camera can share it, for example as a baby or door camera.

1. In the Web Admin, open **Settings > Built-in camera**, switch on **Allow Home Assistant to use the built-in camera**, and save.
2. The panel's device gets a **Camera** entity, and a **Camera** switch that pauses it.
3. Open it in Home Assistant, or show it on another panel with a [Camera tile](tiles.md#camera).

The panel takes pictures only while somebody looks, and shows that with a [green dot](device-ui.md#camera-indicator).

| Panel | Camera |
| --- | --- |
| Guition JC8012P4A1 | Built in, OV02C10 |
| Waveshare ESP32-P4 7-inch, 8-inch, 10.1-inch | Built in, OV5647 |
| M5Stack Tab5 | Built in, SC2356 |
| Elecrow CrowPanel Advanced 10.1 | In the variant "With 2MP Camera", SC2336 |
| Guition JC1060P470C V2 and V3, JC4880P443 | Optional OV02C10 module |
| Waveshare ESP32-P4 7B, 4.3-inch, 5-inch, 4B | Optional OV5647 module |

Tested on the JC8012P4A1 V2, the Waveshare 8-inch and the Tab5. If the picture is turned or has wrong colors on another panel, correct it under [Built-in camera, Advanced](web-admin.md#built-in-camera).

## Wired hardware { #local-hardware }

<a id="local-hardware-entities"></a>

Switches, buttons, sensors and LED strips you [wire to the panel](hardware-io.md) appear on its device by themselves. If you delete an assignment, its entity becomes unavailable. Names you changed in Home Assistant stay.
