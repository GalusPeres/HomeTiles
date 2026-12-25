# Local hardware I/O

Many panels have free pins. Wire up a doorbell, a rotary knob, a temperature sensor or an LED strip, up to eight things per panel. Switches, sensors and LED strips also work without Home Assistant.

!!! danger "3.3 V only"
    Never connect 5 V, a relay coil, mains voltage or a motor directly to a pin. Use a driver or relay module made for 3.3 V.

Which pins your panel offers, you see in the Web Admin under **Settings > I/O** and in the [list below](#available-pins).

::: admin
admin-io | A push button, an encoder, a sensor, an LED strip and a switch on one panel | I/O page with five assignments
:::

1. Select what you want to connect, for example **+ Switch**.
2. Give it a name and choose the pin.
3. **Save**.

It is then available for tiles on this panel, and appears on the panel's device in Home Assistant:

| You connect | On a tile | In Home Assistant |
| --- | --- | --- |
| Switch, relay | [Switch](tiles.md#switch) | `switch` |
| Sensor | [Sensor](tiles.md#sensor) | `sensor` |
| LED strip | [Switch](tiles.md#switch), with color | `light` with effects |
| Push button, encoder | | `event`, for automations |

<a id="tiles-and-home-assistant"></a>

## Switches and relays { #switch-outputs }

Set whether the pin is **High** or **Low** when it is on, and what happens **After restart**.

- **Waveshare 86-Panel-ETH-2RO:** choose **Relay 1** or **Relay 2**. On closes NO and COM, off closes COM and NC. The 4B uses the same firmware but has no relays.
- **Guition ESP32-4848S040** with relay: offers its first relay.
- **Golden Security GS-T3E:** offers its relays, up to three.

## Push buttons { #push-buttons }

Wire the button between the pin and **GND**. For one that switches 3.3 V, set **Connects to** to **3.3 V**. No resistor is needed.

Home Assistant receives `press`, `double_press` and `long_press` (held for 0.6 seconds).

## Rotary encoders { #rotary-encoders }

| On the encoder | On the panel |
| --- | --- |
| CLK or A | **GPIO A** |
| DT or B | **GPIO B** |
| SW | **GPIO Push button**, or **None** |
| + | 3.3 V, never 5 V |
| GND or C | GND |

- **Direction:** choose **Reversed** if it turns the wrong way.
- **Pulses per click:** 4 fits most. Take 2 if only every second click arrives, 1 if only every fourth does.

Up to four are possible. Home Assistant receives `turn_left` and `turn_right`, and a fast turn as one event with several `steps`.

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

## Sensors { #sensors }

| Sensor | Measures | Wiring |
| --- | --- | --- |
| **DS18B20** | Temperature | One per pin, its own power, and 4.7 kΩ from data to 3.3 V |
| **DHT22**, **DHT11** | Temperature and humidity | Power from 3.3 V. Modules with three pins are ready; a bare sensor needs 10 kΩ from data to 3.3 V |

A DHT counts as two of the eight; up to four are possible.

## LED strips { #led-strips }

- **Type:** WS2812B (most 5 V strips), WS2811 (most 12 V strips) or SK6812 RGBW (with a white LED).
- **Power supply:** the current it delivers. The panel dims the strip so that it never needs more. A USB port gives about 500 mA, enough for ten LEDs in full white.
- Connect the GND of strip and panel. The strip's 5 V or 12 V never goes to a pin.

Up to two strips with 300 LEDs each. In Home Assistant the light has the effects Rainbow, Color cycle, Breathe, Chase, Sparkle and Fire, and a number for their speed.

??? example "Rainbow at 40 %"
    ```yaml
    action: light.turn_on
    target:
      entity_id: light.m5stacks_tab5_frame
    data:
      effect: rainbow
      brightness_pct: 40
    ```

## Which pins are free { #available-pins }

The Web Admin offers only pins that are safe on your panel. Do not use one that a module you plugged in already needs.

| Panel | Pins, as the Web Admin names them |
| --- | --- |
| M5Stack Tab5 | GPIO EXT 0, 1, 49, 50<br>Port A 53, 54<br>M5-Bus 2, 3, 4, 16, 17, 45, 47, 48, 51, 52 |
| Guition JC8012P4A1 | Expansion FPC 2 to 5, 28 to 34, 45 to 48 |
| Guition JC1060P470C | Expand 1 to 5, 20, 32, 33, 46, 47 |
| Guition ESP32-4848S040 with relay | Relay 40 |
| Waveshare P4 7-inch, 8-inch and 10.1-inch | GPIO 2 to 5, 21, 22, 28 to 32, 34, 46 to 52 |
| Waveshare P4 4B | P3 2 to 5, 21 |
| Waveshare 86 Panel ETH-2RO | P3 2 to 5, 21<br>Relays 32, 46 |
| Elecrow CrowPanel Advanced 10.1 | UART1 47, 48 |
| BIGTREETECH Panda Touch | Expansion header P2 3, 4 |
| Golden Security GS-T3E v2 | Relays 45, 46, 44 |
| Golden Security GS-T3E v2.4 | Relays 45, 46, 2 |
| All other panels | None, every pin is in use |

The lists come from the makers' schematics, and not every pin was tried on a real board.

The assignments belong to this one panel; they are not part of an [export](web-admin.md#import-export).
