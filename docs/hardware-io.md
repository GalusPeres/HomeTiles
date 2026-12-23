# Local Hardware I/O

Connect up to eight switches, push buttons, rotary encoders, sensors, or LED strips to available GPIOs. Switches, sensors, and LED strips work locally, including when Home Assistant or MQTT is offline. Push buttons and encoders send events to Home Assistant.

Open **I/O** in the Web Admin. Assignments belong to the physical panel and are excluded from dashboard exports.

<figure class="ht-screenshot">
<img src="../images/v09-webadmin-io.png" alt="I/O page with one switch output" width="1450" height="1212" loading="lazy">
<figcaption>I/O tab with a switch output</figcaption>
</figure>

## Switch Outputs

1. Select **+ Switch** and enter a name.
2. Choose an offered GPIO.
3. Set the active **High / Low** level where configurable.
4. Choose the startup state, **Off / On**.
5. Select **Save** to apply the assignment. **Restart** reboots separately and does not save edits.

For the **86-Panel-ETH-2RO**, select **Relay 1** or **Relay 2** explicitly; the shared Waveshare 4B firmware also serves boards without these relays. **On** closes NO-COM, **Off** closes COM-NC, and their active-high polarity is fixed.

Relay-equipped Guition ESP32-4848S040 variants expose their first onboard relay. The Golden Security GS-T3E v2 offers the two relays every published variant has, on GPIO45 and GPIO46.

## Push Buttons

Select **+ Push button**, enter a name, choose a GPIO, then save. Wire the button between the GPIO and **GND**. For a button that switches 3.3 V, select **3.3 V** under **Connects to**. No resistor is needed.

Home Assistant receives `press`, `double_press`, and `long_press` (held for 0.6 seconds).

## Rotary Encoders

Select **+ Encoder**, enter a name, and choose the GPIOs. An encoder uses two, and a third for its push button. Select **None** under **GPIO Push button** if it has none. Up to four encoders are possible.

| Pin on the encoder | I/O page or display |
| --- | --- |
| CLK or A | **GPIO A** |
| DT or B | **GPIO B** |
| SW | **GPIO Push button** |
| + | 3.3 V, never 5 V |
| GND or C | GND |

- **Direction:** select **Reversed** if a turn to the right arrives as a turn to the left.
- **Pulses per click:** 4 fits most encoders. Select 2 if only every second click arrives, 1 if only every fourth does.

Home Assistant receives `turn_left` and `turn_right`, and the events of a push button. A fast turn arrives as one event with several `steps`.

??? example "Dim a light with an encoder"
    ```yaml
    alias: Dim the living room
    mode: queued
    triggers:
      - trigger: state
        entity_id: event.m5stacks_tab5_knob
        not_from: unavailable
    conditions:
      - "{{ trigger.to_state.attributes.event_type in ['turn_left', 'turn_right'] }}"
    actions:
      - action: light.turn_on
        target:
          entity_id: light.living_room
        data:
          brightness_step_pct: >
            {% set steps = trigger.to_state.attributes.steps * 5 %}
            {{ steps if trigger.to_state.attributes.event_type == 'turn_right' else -steps }}
    ```

## Sensors

Select **+ Sensor**, enter a name, choose a GPIO, the sensor, and its decimals, then save. Values are available to local Sensor tiles on the dashboard and screensaver.

- **DS18B20:** temperature. Use **one DS18B20 per GPIO**, external sensor power, and a **4.7 kΩ pull-up from data to 3.3 V**. The internal pull-up is disabled.
- **DHT22 or DHT11:** temperature and humidity, so it counts as two of the eight assignments; up to four. Power it from **3.3 V**. Modules with three pins have their pull-up; a bare sensor needs **10 kΩ from data to 3.3 V**.

## LED Strips

Select **+ LED strip**, enter a name, and choose a GPIO, the strip's chip, its number of LEDs, and its power supply. Up to two strips with up to 300 LEDs each.

- **Type:** WS2812B (most 5 V strips), WS2811 (most 12 V strips), or SK6812 RGBW (with a white LED).
- **Power supply:** the current it delivers. The display dims the strip so it never needs more. 500 mA is all a USB port or the display gives, enough for about ten LEDs in full white.
- Connect the strip's GND to the display's GND. Its 5 V or 12 V never goes to a GPIO.
- **After restart:** **On** turns it on with its last color, brightness, and effect.

A Switch tile on the same panel switches and colors it without Home Assistant. Home Assistant gets a light with the effects Rainbow, Color cycle, Breathe, Chase, Sparkle, and Fire, and a number for the effect's speed.

??? example "Rainbow at 40 %"
    ```yaml
    action: light.turn_on
    target:
      entity_id: light.m5stacks_tab5_frame
    data:
      effect: rainbow
      brightness_pct: 40
    ```

## Tiles And Home Assistant { data-toc-label="Tiles & HA" }

After saving, select a local switch or temperature in a Switch or Sensor tile on the same panel.

Bridge v0.6.32 or newer also adds it to the panel's Home Assistant device. Outputs become `switch` entities, temperatures and humidity `sensor` entities, LED strips `light` entities. Push buttons and encoders become `event` entities. Humidity, LED strips, push buttons, and encoders need HomeTiles and Bridge v0.9.12 or newer. Existing names changed manually in Home Assistant are preserved.

## Available Pins

The I/O selector offers only pins assigned for use by that device's firmware profile. Check connected expansion modules for conflicts; some listed profiles still need physical I/O validation.

??? info "Pin list by device"
    | Firmware target | Offered local I/O | Validation |
    | --- | --- | --- |
    | M5Stack Tab5 | GPIO EXT 0, 1, 49, 50; Port A 53, 54; M5-Bus 2, 3, 4, 16, 17, 45, 47, 48, 51, 52 | Profile-whitelisted; attached Units and M5-Bus modules can still create conflicts |
    | Waveshare 4B | P3 GPIO 2, 3, 4, 5, 21; 86 Panel relays GPIO 32 and 46 | P3 schematic-derived; onboard relays only for the exact 86-Panel-ETH-2RO |
    | Waveshare Touch LCD 4.3 inch | None | The exact board profile reserves its documented display, touch, microSD, USB and ESP-Hosted connections |
    | Waveshare Touch LCD 5 inch | None | The exact board profile reserves its documented display, touch, audio, microSD, USB and ESP-Hosted connections; community validation pending |
    | Waveshare 7 inch | GPIO 2, 3, 4, 5, 21, 22, 28, 29, 30, 31, 32, 34, 46, 47, 48, 49, 50, 51, 52 | Physical hardware validation needed |
    | Waveshare 8 inch | GPIO 2, 3, 4, 5, 21, 22, 28, 29, 30, 31, 32, 34, 46, 47, 48, 49, 50, 51, 52 | Profile-whitelisted; verify attached hardware |
    | Waveshare 10.1 inch | GPIO 2, 3, 4, 5, 21, 22, 28, 29, 30, 31, 32, 34, 46, 47, 48, 49, 50, 51, 52 | Physical hardware validation needed |
    | Guition JC8012P4A1 | Expansion FPC GPIO 2, 3, 4, 5, 28, 29, 30, 31, 32, 33, 34, 45, 46, 47, 48 | Schematic-derived; verify the connected expansion board |
    | Guition JC8012P4A1 V2 | Expansion FPC GPIO 2, 3, 4, 5, 28, 29, 30, 31, 32, 33, 34, 45, 46, 47, 48 | Separate V2 profile; same reported board wiring, community validation ongoing |
    | Guition JC1060P470C V1 / V2 | Expand GPIO 1, 2, 3, 4, 5, 20, 32, 33, 46, 47 | GPIO45 is reserved for the active-low SD-card power switch; physical validation needed |
    | Guition JC1060P470C V3 | Expand GPIO 1, 2, 3, 4, 5, 20, 32, 33, 46, 47 | The V2 header on the same board; GPIO45 is reserved for the SD-card power switch; physical validation needed |
    | Guition JC4880P443 | None | The exact board profile reserves its documented display, touch, microSD, USB and ESP-Hosted connections; contributor-tested |
    | Guition ESP32-4848S040 | Onboard Relay 1 on GPIO 40 for relay-equipped variants | Supported; relay-equipped variants only |
    | Golden Security GS-T3E v2 | Onboard relays on GPIO 45 and 46 | From openHASP and ESPHome configurations; the variant-specific third and fourth relays are not offered; community validation pending |
    | Golden Security GS-T3E v2.4 | Onboard relays on GPIO 45, 46 and 2 | From the ESPHome device page for PCB v2.4; community validation pending |
    | Elecrow CrowPanel Advanced 10.1 (V1.0 and newer) | UART1 header GPIO 47 and 48 | The I2C header is the touch bus and UART3-IN the power input, so both stay reserved; community validation pending |
    | Waveshare 7B / 7B-C | None | No configurable GPIOs in these profiles |
    | Waveshare S3 LCD-4 Rev 4.0 / S3 LCD-4B | None | No configurable GPIOs in these profiles |

!!! danger "3.3 V logic only"
    Never connect 5 V, a relay coil, mains voltage, or another high-current load directly to an ESP32 GPIO. Use a 3.3 V-compatible driver or relay module and follow the manufacturer's schematic. Do not assign a pin already used by an attached module.
