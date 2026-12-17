# Tile Types

Create and configure tiles in the [Web Admin](web-admin.md#creating-a-tile) and choose their entity in the entity picker.

<a id="create-a-tile"></a>

**Home Assistant tiles** show entity data or control your devices. **Local tiles** provide clocks, text, folders, animations, and spacing.

All tiles share title, icon, color, size, and position settings. For types with a popup, choose whether a tap or long press opens it; the popup takes on the tile's icon, circle, and color. See [On-Device UI](device-ui.md#popups) for how popups behave.

The title stands beside the icon at the top of the tile, aligned left. Press **Enter** in the title field for a second line; text that does not fit ends in `...`. The display, popup header, and Web Admin preview use the same title.

**Sizes:** every tile resizes in half steps from 1×1. All tiles except Weather, Media, and Animation can also be half a cell high; they then show the title and state or value next to the icon, without a bar.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-sensor-half.png" alt="Half-height sensor tile with the indoor temperature" width="194" height="68" loading="lazy">
<figcaption>Sensor</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-light-half.png" alt="Half-height light tile at 69 percent" width="194" height="68" loading="lazy">
<figcaption>Switch</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-number-half.png" alt="Half-height number tile at 45 degrees" width="194" height="68" loading="lazy">
<figcaption>Number</figcaption>
</figure>
</div>

**Colors:** a tile's color always comes from its icon: the icon's own color, the color of a light, or the color you pick for the icon. **Fill** fills the tile with that color. [Rules](web-admin.md#colors-and-rules) color the icon by an entity's value or state, and a rule row with **Fill** fills the tile while it matches. Clock, Text and Animation tiles have their own color, and Clock and Text tiles can be **Transparent**.

## Home Assistant Tiles

These types show or control a Home Assistant entity.

### Sensor

Shows a numeric or text-valued `sensor.*` entity. Configure the unit, decimals, and value size. **Display mode** adds a gauge, a graph of the last 24 hours, a bar, an arc, or a ring below the header with a minimum and maximum: filled, as a line, or striped, with the value in the header or inside the arc or ring.

<div class="ht-type-shots ht-type-pair" markdown>
<div class="ht-type-stack" markdown>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-sensor.png" alt="Sensor tile with a green CO2 icon showing 638 ppm" width="194" height="152" loading="lazy">
<figcaption>Icon color</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-sensor-fill.png" alt="Sensor tile filled in blue showing 50 percent" width="194" height="152" loading="lazy">
<figcaption>With Fill</figcaption>
</figure>
</div>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-sensor.png" alt="Solar power over 24 hours with a read value" width="800" height="800" loading="lazy">
<figcaption>Popup, 24 hours</figcaption>
</figure>
</div>

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot">
<img style="width:232px" src="../images/tile-sensor-graph.png" alt="Sensor tile with the solar power of the day as a graph" width="299" height="152" loading="lazy">
<figcaption>Graph</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:232px" src="../images/tile-sensor-stripes.png" alt="Sensor tile with a striped bar" width="299" height="152" loading="lazy">
<figcaption>Stripes</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:232px" src="../images/tile-sensor-arc.png" alt="Battery tile with a striped arc and the value inside" width="299" height="152" loading="lazy">
<figcaption>Striped arc</figcaption>
</figure>
</div>

**Popup:** the current value in the header and its history: a graph for numbers with **30D**, **7D**, **24H**, **6H**, and **1H**, or a timeline and Activity list for text states with **7D** or **24H**. The **30D** and **1H** ranges need HomeTiles Bridge v0.9.6 or newer. Touch the graph and move your finger to read an earlier value; the time and value appear above the graph, and the marker stays where you let go. Set **Open popup** to **Never** for a value whose history helps nobody, such as departure times: the tile then does nothing when tapped.

A local [DS18B20 input](hardware-io.md) can also supply the value without Home Assistant; local inputs have no Home Assistant history popup.

### Binary Sensor

Shows a `binary_sensor.*` entity with the matching state and icon, such as Open/Closed or Motion/Clear. Unknown and unavailable states are shown separately.

<div class="ht-type-shots ht-type-pair" markdown>
<div class="ht-type-stack" markdown>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-binary.png" alt="Half-height binary sensor tile showing the front door open" width="194" height="68" loading="lazy">
<figcaption>Tile</figcaption>
</figure>
</div>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-binary.png" alt="Binary sensor timeline and Activity" width="800" height="800" loading="lazy">
<figcaption>Popup</figcaption>
</figure>
</div>

**Popup:** a **7D** or **24H** state timeline and Activity list.

### Number

Changes a `number.*` or `input_number.*` entity. The tile shows its current value and unit; the popup uses the minimum, maximum, step, and input mode supplied by Home Assistant.

<div class="ht-type-shots ht-type-pair" markdown>
<div class="ht-type-stack" markdown>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-number.png" alt="Number tile with the hot water temperature" width="194" height="152" loading="lazy">
<figcaption>Tile</figcaption>
</figure>
</div>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-number.png" alt="Number popup with a temperature stepper and history" width="800" height="800" loading="lazy">
<figcaption>Popup</figcaption>
</figure>
</div>

- Slider values use a centered slider with the value above it. Release the slider to send the final value.
- Temperatures use **− / value / +**, like the Climate target control.
- Other box-mode values use a bounded roller or step buttons, depending on their range.

**Popup:** the control above a numeric history graph and Activity for **7D** or **24H**. History requires the entity to be recorded by Home Assistant.

### Select

Changes a `select.*` or `input_select.*` entity using its current Home Assistant options. The tile shows the selected value; the popup uses the same dropdown interaction as Settings.

<div class="ht-type-shots ht-type-pair" markdown>
<div class="ht-type-stack" markdown>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-select.png" alt="Select tile showing the robot vacuum mode" width="194" height="152" loading="lazy">
<figcaption>Tile</figcaption>
</figure>
</div>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-select.png" alt="Select popup with dropdown, timeline and Activity" width="800" height="800" loading="lazy">
<figcaption>Popup</figcaption>
</figure>
</div>

**Popup:** the dropdown above a compact timeline and Activity for **7D** or **24H**. An unavailable entity or incomplete option list disables selection. To operate another display's view, choose that display's [View entity](bridge.md#control-the-displayed-view).

### Date/Time

Changes `time.*`, `date.*`, `datetime.*`, or `input_datetime.*` entities. Available controls follow whether the entity contains a time, a date, or both.

<div class="ht-type-shots ht-type-pair" markdown>
<div class="ht-type-stack" markdown>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-datetime.png" alt="Date/Time tile showing a wake-up time" width="194" height="152" loading="lazy">
<figcaption>Tile</figcaption>
</figure>
</div>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-datetime.png" alt="Date/Time popup with time rollers and Activity" width="800" height="800" loading="lazy">
<figcaption>Popup</figcaption>
</figure>
</div>

Time uses a single visible row of large, swipeable **hh / mm / ss** values, with wraparound between 23 and 00 or 59 and 00. Date fields use step controls without a keyboard.

**Popup:** the controls above Activity for **7D** or **24H**. Home Assistant's time zone is used for date/time commands.

Slider edits are sent on release; step and time edits are grouped after a short pause, and the display keeps your edit while a slow device confirms it. Unavailable entities cannot be changed.

### Energy

Shows Home Assistant **Energy Dashboard** statistics for electricity, gas, water, or cost. Enable the matching [Bridge energy category](bridge.md#energy-dashboard). Configure the energy entity, unit, decimals, and value size. **Display mode: Graph** shows today's hours as bars below the header.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot">
<img style="width:156px" src="../images/tile-energy-yield.png" alt="Energy tile with today's solar yield" width="260" height="145" loading="lazy">
<figcaption>Tile</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:101px" src="../images/tile-energy-yield-half.png" alt="Half-height energy tile with today's solar yield" width="168" height="64" loading="lazy">
<figcaption>Half height</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:232px" src="../images/tile-energy-graph.png" alt="Energy tile with today's solar yield as hourly bars" width="299" height="152" loading="lazy">
<figcaption>Graph</figcaption>
</figure>
</div>

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/8in-energy-24h.png" alt="Energy day view with a read bar" width="792" height="792" loading="lazy">
<figcaption>Popup, today</figcaption>
</figure>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/8in-energy-7d.png" alt="Energy week view with a read bar" width="792" height="792" loading="lazy">
<figcaption>Popup, 7 days</figcaption>
</figure>
</div>

**Popup:** **Year** (a bar per month), **Month** and **Week** (a bar per day), and **Today** (a bar per hour), each from its start up to now. The week starts on the day chosen under **Web Admin → Localization → First day of the week**. Tap a bar to read its time and value; a dot marks the bar you read. **Year** and **Week** need HomeTiles Bridge v0.9.6 or newer.

### Power Flow

Shows the power of the solar panels, the grid, a battery, and the home as nodes, with dots that move along the lines in the direction the power flows and faster when more power flows. Choose a power sensor for each node; a node without a sensor stays hidden. A battery charge sensor adds its level to the battery node.

Grid and battery each take one sensor for both directions. The tile expects **positive** values when you draw power from the grid and when the battery **discharges**, as Home Assistant does. If your sensor counts the other way, switch on **Invert sign** for it. **Show title and icon** adds the tile header, and **Show card** draws the tile's card behind the nodes.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot">
<img style="width:312px" src="../images/tile-power-flow.png" alt="Power flow tile: the battery supplies the home with 4.1 kW" width="404" height="320" loading="lazy">
<figcaption>Battery to home</figcaption>
</figure>
</div>

Tap a node to open its sensor's popup.

### Switch

Toggles a compatible entity and reflects its state. Choose the entity, **Layout**, and popup trigger.

| Layout | Tile |
| --- | --- |
| **Automatic** | A dimmer bar for lights that can dim, otherwise the switch bar. Default for new tiles. |
| **Dimmer** | A brightness bar across the tile: press or drag to set the level, like the popup's brightness slider. Lights without dimming get the switch bar. |
| **Switch** | An on/off bar with a thumb, like the popup's switch. |
| **Icon button** | No bar: tap the tile to toggle. |

**Orientation:** **Horizontal** lays the bar across the tile; **Upright** stands it up next to the header, the dimmer filling from the bottom and the switch on at the top.

The tile shows the state (`On`, `Off`, or the brightness) under its title. Half-height tiles show the state only; tap toggles, and the other gesture opens the popup. Commands while dragging are paced like Home Assistant, and the last level is always sent. A light fills its tile in its own color.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-light.png" alt="Light tile with a dimmer bar in warm white" width="194" height="152" loading="lazy">
<figcaption>Dimmer</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-light-color.png" alt="Light tile with a dimmer bar in green" width="194" height="152" loading="lazy">
<figcaption>Dimmer, colored light</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-switch.png" alt="Light tile with an on/off switch bar" width="194" height="152" loading="lazy">
<figcaption>Switch</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-switch-off.png" alt="Switch tile while off" width="194" height="152" loading="lazy">
<figcaption>Switch, off</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-switch-button.png" alt="Switch tile as an icon button" width="194" height="152" loading="lazy">
<figcaption>Icon button</figcaption>
</figure>
</div>

| Home Assistant domain | Tile action |
| --- | --- |
| `switch`, `light` | Turn on/off |
| `input_boolean` | Set a Toggle helper on/off |
| `automation` | Enable/disable the automation's triggers |
| `fan`, `humidifier`, `remote`, `siren` | Turn the entity on/off using its configured defaults |

Fan and Siren controls require both HA on/off feature flags. Missing, unavailable, or unsupported entities cannot be operated.

An [automation switch](https://www.home-assistant.io/docs/automation/services/) enables/disables the automation; it does not run its actions immediately. Turning it off follows HA's default behavior and stops running actions. For fan speed, presets, and direction use the [Fan](#fan) tile; humidity, remote commands/activities, and siren tones are outside this tile's on/off controls.

Local [outputs and relays](hardware-io.md) appear in the same selector and work without Home Assistant.

**Popup for lights:** brightness, color, and color temperature; only the controls the light supports appear. The bottom icons switch views, and the power button toggles the light.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-light-brightness.png" alt="Brightness slider" width="800" height="800" loading="lazy">
<figcaption>Brightness</figcaption>
</figure>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-light-color.png" alt="Color wheel" width="800" height="800" loading="lazy">
<figcaption>Color</figcaption>
</figure>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-light-temperature.png" alt="Color temperature" width="800" height="800" loading="lazy">
<figcaption>Color temperature</figcaption>
</figure>
</div>

**Popup for other compatible entities:** the on/off slider in the same popup.

### Cover

Controls a `cover` entity and shows its state and position when available.

<div class="ht-type-shots ht-type-pair" markdown>
<div class="ht-type-stack" markdown>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-cover.png" alt="Blinds tile showing Open and 36 percent" width="194" height="152" loading="lazy">
<figcaption>Tile</figcaption>
</figure>
</div>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-cover.png" alt="Cover popup with the position slider" width="800" height="800" loading="lazy">
<figcaption>Popup</figcaption>
</figure>
</div>

The tile shows the position as a bar, like the Switch dimmer; half-height tiles show the state only. While the cover opens or closes, its arrow pulses.

**Popup:** separate position and tilt sliders, or open, close, and stop buttons. Controls depend on the cover's capabilities and availability. A slider sends its position once on release, like Home Assistant, and then follows the reported position.

### Button

Runs a scene, script or button with a tap; there is no popup. Its picker finds every scene, script and button through the Bridge, like the other tiles. Before v0.9.2 this tile was called Scene; existing tiles keep working.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-scene.png" alt="Button tile Movie night" width="194" height="152" loading="lazy">
<figcaption>Button</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-scene-2.png" alt="Button tile Dinner" width="194" height="152" loading="lazy">
<figcaption>Button</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-scene-3.png" alt="Button tile Relax" width="194" height="152" loading="lazy">
<figcaption>Button</figcaption>
</figure>
</div>

| Home Assistant domain | Tile action |
| --- | --- |
| `scene` | Activate the scene (`scene.turn_on`) |
| `script` | Start the script without additional fields (`script.turn_on`) |
| `button` | Press the button once (`button.press`) |
| `input_button` | Press the Button helper once (`input_button.press`) |

A never-pressed button remains usable even when HA reports an unknown timestamp. Missing or unavailable actions are ignored. Existing aliases remain stable when you reorder the selection or add entities with the same object name; custom aliases remain supported.

Use an HA script with defaults when an action needs parameters. Read-only `binary_sensor` and `event` entities cannot be pressed or switched. Locks, alarm panels, and fans have their own tiles; vacuums, valves, and update entities have different actions and are not mapped to these tile types; Cover, Climate, and Media keep their dedicated tiles.

### Weather

Shows current conditions and the next days from a `weather` entity. The number of days follows the tile's width.

<div class="ht-type-shots ht-type-pair" markdown>
<div class="ht-type-stack" markdown>
<figure class="ht-screenshot">
<img style="width:312px" src="../images/v09-tile-weather.png" alt="Weather tile with current conditions and three days" width="404" height="320" loading="lazy">
<figcaption>Tile</figcaption>
</figure>
</div>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-weather.png" alt="Weather popup with the forecast for the next days" width="800" height="800" loading="lazy">
<figcaption>Popup, next days</figcaption>
</figure>
</div>

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-weather-hours.png" alt="Weather popup with the hourly forecast for tomorrow" width="800" height="800" loading="lazy">
<figcaption>Popup, by hour</figcaption>
</figure>
</div>

**Popup:** temperatures, precipitation, and rain probability for the next days or by hour. Use the arrows to browse the available forecast.

**Icons:** weather icons are filled and colored (sun gold, clouds grey, rain blue, snow ice blue, thunderstorms purple, wind teal, night grey blue). Turn off **Colored weather icons** in the tile settings to keep the white outlines. With **Fill**, the tile takes the color of the current weather; an icon color you set yourself draws the whole icon in that color. When the Bridge sends sunrise and sunset, partly cloudy and clear hours after sunset show the moon.

**Own sensors:** choose a **Temperature sensor** to show your own outdoor sensor instead of the weather entity's current temperature, and a **Humidity sensor** to add its humidity, as in `21.5 °C · 64 %`. The tile and the popup header use them, in the weather entity's unit; the forecast still comes from the weather entity. A chosen sensor without a numeric state shows `--`.

### Media

Shows cover art, title, and playback controls for a `media_player` entity. Media tiles need at least 2×2 cells. With **From cover**, the icon and the tile take the color of the cover art. The icon shows whether the player plays, pauses or is off (for example `speaker-play`), and while a song plays or pauses, bars stand over its title and move while it plays. Previous, play and next follow Home Assistant's media card: previous and next only while the player plays or is paused, play while it is paused or idle, pause while it plays, nothing while it is off.

<div class="ht-type-shots ht-type-pair" markdown>
<div class="ht-type-stack" markdown>
<figure class="ht-screenshot">
<img style="width:312px" src="../images/v0910-tile-media.png" alt="Media tile with cover art, title and artist, the speaker and the more button beside the playback controls" width="404" height="320" loading="lazy">
<figcaption>Tile</figcaption>
</figure>
</div>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-media.png" alt="Media popup with cover art, progress, controls and volume" width="800" height="800" loading="lazy">
<figcaption>Popup</figcaption>
</figure>
</div>

The tile shows the player's name with its state below it. The cover grows with the tile.

**Also on the tile** in the Web Admin adds controls to the tile's row of previous, play and next:

- **Volume:** a speaker at the left of the row. A tap opens a volume bar in place of previous, play and next; it closes after 10 seconds alone or with another tap on the speaker.
- **More buttons:** **⋯** at the right of the row. It opens a small box with on/off, **Stop**, shuffle and repeat, each where the player offers it, and closes like the volume bar.

While a box or bar is open, a tap elsewhere on the tile only closes it.

<div class="ht-type-shots ht-type-pair" markdown>
<figure class="ht-screenshot">
<img style="width:312px" src="../images/v0910-tile-media-volume.png" alt="Media tile with its volume bar open at 6 percent" width="404" height="320" loading="lazy">
<figcaption>Volume on the tile</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:312px" src="../images/v0910-tile-media-more.png" alt="Media tile with the box of more buttons: stop, shuffle and repeat" width="404" height="320" loading="lazy">
<figcaption>More buttons</figcaption>
</figure>
</div>

**Popup:** cover art with title, artist and album, the time bar, playback controls and volume. **Popup** in the Web Admin chooses **Cover left** or **Cover centered**. The popup shows only the controls the player offers in Home Assistant, by the same rule as the tile: shuffle, previous, next and repeat only while the player plays or is paused. Shuffle and repeat take the icon's color and a dot when they are on. The time follows the position Home Assistant reports. A player that is off shows its on button in the place of play.

**Volume:** the first two thirds of the bar cover 0 to 30 %, where most listening happens, the last third 30 to 100 %. Tap the bar to move the knob there, or drag the knob from where it is. The speaker in the bottom left corner mutes the player; it shows low, medium or high by the bar's thirds.

The **⋯** button in the bottom right corner opens the menu row: **on/off** first and **Stop** second, where the player offers them (#179), then up to three lists, each where the player offers it:

- **Speakers:** play on several speakers together. The button shows how many play together.
- **Source:** the player's sources and sound modes.
- **Library:** browse Home Assistant's media for the player and start a title, album or playlist. The library keeps its place until the popup closes.

The menu and the library need HomeTiles Bridge v0.9.4 or newer.

<div class="ht-type-shots ht-type-pair" markdown>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v094-popup-media-speakers.png" alt="Media popup menu with the speakers to play together, two of them joined" width="800" height="800" loading="lazy">
<figcaption>Speakers</figcaption>
</figure>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v094-popup-media-library.png" alt="Media popup menu with the media library's folders" width="800" height="800" loading="lazy">
<figcaption>Library</figcaption>
</figure>
</div>

### Climate

Controls a `climate` entity. The icon and accent indicate active heating, cooling, drying, or fan operation.

Configure mini-tiles for temperatures, humidity, targets, and mode, or choose **Automatic**. Arrange them in the [Climate mini-tile editor](web-admin.md#editing-climate-mini-tiles). A small tile with only the target shows the mode and room temperature in its head and the target between **−** and **+**.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot">
<img style="width:231px" src="../images/v09-tile-climate-heat.png" alt="Climate tile while heating, with the target between minus and plus" width="299" height="152" loading="lazy">
<figcaption>Heating</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:231px" src="../images/v09-tile-climate-cool.png" alt="Climate tile while cooling" width="299" height="152" loading="lazy">
<figcaption>Cooling</figcaption>
</figure>
</div>

**Popup:** adjust the target with the dial or plus/minus buttons. Available controls may include heating/cooling targets, humidity, mode, presets, fan, and swing; longer option lists scroll.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-climate.png" alt="Climate popup with the target dial and the mode" width="800" height="800" loading="lazy">
<figcaption>Popup</figcaption>
</figure>
</div>

### Fan

Controls a `fan` entity.

The tile shows the state and speed. Its bar sets the speed: stepless like the Switch dimmer, in segments for fans with only a few speeds, or as an on/off switch for fans without speed control. **Orientation: Upright** stands the bar up like the Switch tile's, the speeds stacking from the bottom. Tap or long press, whichever does not open the popup, switches the fan on or off.

<div class="ht-type-shots ht-type-pair" markdown>
<div class="ht-type-stack" markdown>
<figure class="ht-screenshot">
<img style="width:312px" src="../images/v09-tile-fan.png" alt="Fan tile at 69 percent with its speed bar" width="404" height="152" loading="lazy">
<figcaption>On</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:312px" src="../images/v09-tile-fan-off.png" alt="Fan tile while off" width="404" height="152" loading="lazy">
<figcaption>Off</figcaption>
</figure>
</div>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-fan.png" alt="Fan popup with speed slider, preset, oscillation and direction" width="800" height="800" loading="lazy">
<figcaption>Popup</figcaption>
</figure>
</div>

**Popup:** the speed above a large slider, and below it the power button and, when the fan supports them, preset, oscillation, and direction. Only the controls the fan reports appear.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-fan-presets.png" alt="Fan popup with the preset list open" width="800" height="800" loading="lazy">
<figcaption>Presets</figcaption>
</figure>
</div>

### Lock

Controls a `lock` entity.

The tile shows the state in Home Assistant's colors: green while locked, red while unlocked, open, or jammed, orange while locking or unlocking. Its bar locks and unlocks; when the state is unknown or jammed it shows separate **Unlock** and **Lock** buttons.

<div class="ht-type-shots ht-type-pair" markdown>
<div class="ht-type-stack" markdown>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-lock.png" alt="Lock tile, locked, in green" width="194" height="152" loading="lazy">
<figcaption>Locked</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-lock-unlocked.png" alt="Lock tile, unlocked, in red" width="194" height="152" loading="lazy">
<figcaption>Unlocked</figcaption>
</figure>
</div>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-lock.png" alt="Lock popup with the lock switch and Open door" width="800" height="800" loading="lazy">
<figcaption>Popup</figcaption>
</figure>
</div>

**Popup:** a switch (up = locked) and, for locks that can open the door, **Open door** with a second tap to confirm. When Home Assistant needs a code, the code entry opens first.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-lock-code.png" alt="Code entry for the lock" width="800" height="800" loading="lazy">
<figcaption>Code entry</figcaption>
</figure>
</div>

### Alarm Panel

Controls an `alarm_control_panel` entity.

The tile shows the state in Home Assistant's colors: green while armed, orange while arming, pending, or disarming, red when triggered, grey while disarmed. Its bar holds **Disarm** and the arming modes that fit.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot">
<img style="width:312px" src="../images/v09-tile-alarm.png" alt="Alarm panel tile armed for vacation, with its mode bar" width="404" height="152" loading="lazy">
<figcaption>Armed</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:312px" src="../images/v09-tile-alarm-triggered.png" alt="Alarm panel tile while triggered" width="404" height="152" loading="lazy">
<figcaption>Triggered</figcaption>
</figure>
</div>

**Popup:** the modes the panel supports (**Home**, **Away**, **Night**, **Vacation**, **Custom**) and **Disarm**. While the panel arms, waits, disarms, or is triggered, only **Disarm** remains. When Home Assistant needs a code, the code entry opens first.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-alarm.png" alt="Alarm panel popup with Home, Away, Night, Vacation, Custom and Disarm" width="800" height="800" loading="lazy">
<figcaption>Popup</figcaption>
</figure>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-alarm-code.png" alt="Code entry for the alarm panel" width="800" height="800" loading="lazy">
<figcaption>Code entry</figcaption>
</figure>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-alarm-triggered.png" alt="Triggered alarm panel with only Disarm" width="800" height="800" loading="lazy">
<figcaption>Triggered</figcaption>
</figure>
</div>

**Lock and Alarm Panel security:** both run commands only on a [paired](bridge.md#encrypted-commands) display with a [Web Admin password](web-admin.md#web-admin-password); otherwise the tile and popup say what is missing. Home Assistant checks every code as in its own UI; unlocking, opening, and disarming always need the entity's code. A device without its own code can only be unlocked, opened, or disarmed when it is listed under **Allow opening without a code** in the Bridge options. For devices that ignore a wrong code, enter their codes under **Codes for locks and alarm panels** so the Bridge checks them; after five wrong codes, code entry is blocked for a while. Numeric codes are supported; devices that need a text code must be operated in Home Assistant.

Lock and Alarm Panel tiles show only states the device reports: a command waits with the icon pulsing, and the popup says so when the device does not answer. They are not available on the screensaver.

<a id="camera-experimental"></a>

### Camera / Picture { #camera }

Shows pictures and video. Choose the tile's **Source**; the tile holds up to eight entries of that source, and the popup's **…** button switches between them.

- **Home Assistant:** `camera` and `image` entities. A camera can also be the [built-in camera](bridge.md#built-in-camera) of another HomeTiles display.
- **Rain radar:** a place: **Home** (Home Assistant's location), a Home Assistant **Zone**, a town found by its name, or **Own coordinates** (latitude and longitude). The Bridge draws the radar from RainViewer (in Germany the DWD, elsewhere NASA, when it fails), with nothing to set up.
- **Webcam:** the `https` address of a webcam picture, or of a webcam's own page that names its picture (Foto-Webcam, Panomax, snow-online and many others). See [Add a webcam](#add-a-webcam).

The Bridge keeps the rain radar's and the webcams' pictures for 24 hours, at fixed times every 10 minutes. The popup shows **Synced 10:20** in its head, and a time bar with **Play** once there are two pictures: the radar brings its last two hours at once, Foto-Webcam and snow-online their last day, other webcams collect from when they are added. Webcam pictures belong to the webcam's operator: show only pictures the site allows you to use. Some portals ask for consent first, some do not allow it at all.

#### Add a webcam

1. Open the webcam in your browser: the page of that one webcam, not an overview of several. Copy the address from the browser's address bar.
2. In the tile, choose **Source: Webcam**, then **Add webcam**, and paste the address.
3. After a few seconds the tile shows the picture. What the Web Admin may say under the entry:
    - **No picture was found on this page.** The page does not name its picture. Right-click the webcam picture in the browser, choose **Copy image address**, and paste that address instead.
    - **This site blocks the request.** The site does not let the Bridge read the page. Paste the picture's own address the same way, but only where the site allows its pictures to be used.
4. New pictures come every 10 minutes; **Play** appears in the popup once there are two.

You can simply try a link: the Web Admin tells within seconds whether the Bridge finds a picture. These portals were checked with HomeTiles:

| Portal | Paste | What the tile gets |
| --- | --- | --- |
| Foto-Webcam | the webcam's page, `https://www.foto-webcam.eu/webcam/<name>/` | a new picture every 10 minutes, the last day at once |
| Panomax | the webcam's page, `https://<place>.panomax.com/` | the current preview of the panorama |
| snow-online | the webcam's page | the current picture; the archive holds only a few a day |
| Any other site | the page, or the picture's own address | collects from when it is added |

- **Tile shows:** the entry on the tile, or **Last chosen**: the one last chosen in the popup, until the display restarts.
- **Show:** the icon, or the **Picture**: the tile shows the current image in its own size, with the title in a pill. **Circle and title** can be **Automatic**, **Dark** or **Light**, with an adjustable transparency.
- **Tap opens:** the **Popup**, or the **Full screen** at once.
- **Button:** a scene, script or button entity for the entry, for example the front door's opener. The popup shows it between the time bar and **⋯**; a tap runs it. Its **Title** (**Auto** takes the target's name; empty shows a round button with the icon only) and **Icon** are set below it. Each entry has its own button; the full screen shows none.

<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v0910-popup-camera-button.png" alt="Camera popup with the live picture and a button with its own icon and title in the bottom right corner" width="800" height="800" loading="lazy">
<figcaption>Popup with a button</figcaption>
</figure>

**Radar source** (Web Admin → System): an emergency address for a frame list like RainViewer's; empty uses the default. Rain radar and webcams need HomeTiles Bridge v0.9.8.

<div class="ht-type-shots ht-type-pair" markdown>
<div class="ht-type-stack" markdown>
<figure class="ht-screenshot">
<img style="width:312px" src="../images/v0910-tile-camera.png" alt="Camera tile showing its picture, with the circle and title on a pill" width="404" height="320" loading="lazy">
<figcaption>Tile with its picture</figcaption>
</figure>
</div>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/8in-camera-popup.png" alt="Camera popup showing the live image of another display's built-in camera" width="792" height="792" loading="lazy">
<figcaption>Popup with a live image</figcaption>
</figure>
</div>

ESP32-P4 displays play the video at up to 30 frames per second, in the popup and full screen; ESP32-S3 displays at about 10. Allow local TCP access to the Home Assistant host on ports `8124`–`8131`. See [Camera connection](bridge.md#experimental-camera-transport) for requirements and performance notes. A doorbell automation can open a camera full screen with the display's [View entity](bridge.md#control-the-displayed-view).

### Calendar

Shows up to four `calendar` entities, each in its own color (blue, teal, purple, orange, in the order of the calendar fields). Requires a Bridge with calendar support; select the calendars under **Calendars** in the [Bridge options](bridge.md#entity-configuration).

What the tile shows depends on its size and **View**:

- **Half height:** the next event: "Next · 10:00" above its title ("Now" while it runs). Two cells wide, the top line counts down ("Next · in 1 h 30 min") and the start time follows the title.
- **Half height, View Today:** "Today" above the number of events left today ("3 events", "No events").
- **1×1:** a countdown: the next event's title at the top, its day large in the middle ("Today", "Tomorrow", "Monday") and how far away it is below ("in 1 h 30 min", "in 2 days").
- **Two cells wide, one row:** **Up next**: the event running now or the next one, with its time and a countdown.
- **Two rows or more:** the agenda: the coming days with their events; all-day events first.
- **Week:** a dot per calendar with events and today's column tinted. One row high, the strip shows the seven days from today; taller, the week from its first day.
- **Month:** the month grid with today and a dot per calendar. Only on displays larger than 480×480 and on tiles of at least 2×2; elsewhere the tile shows the agenda.

**Week starts on:** **Automatic** follows **Web Admin → Localization → First day of the week**, whose own **Automatic** follows the display language (Sunday in English, Monday otherwise); or choose Monday, Sunday, or Saturday for this tile. The tile and its popup use it.

**Popup:** with two or more calendars, their names and colors on top; then the month with a dot per calendar; tap a day to see its events below. **List** shows the coming four weeks instead. The arrows move by month (or week in the list) as far as the Bridge sent events, and **Today** jumps back.

The display shows the events in Home Assistant's time zone. Events edited in Home Assistant appear within 15 minutes; an event that starts or ends updates the tile at once.

### Vacuum

Controls a `vacuum` entity. Requires HomeTiles Bridge v0.9.7 or newer; select the vacuums under **Vacuums** in the [Bridge options](bridge.md#entity-configuration).

- **Half height:** the name and the state with the battery.
- **One row:** the name and the state ("Docked · 84 %") beside the icon, the buttons below: **Clean** (**Pause** while cleaning) on one column, **Clean** and **Dock** on two, **Clean**, **Stop** and **Dock** from three columns. From 1.5 rows the state stands in the middle.
- **Two columns and two rows or more:** the map on the left, the state, battery and cleaned area beside it, the buttons below.

Only the buttons the vacuum supports are active.

**Map:** **Automatic** takes the image or camera entity of the vacuum's device; or choose one. **Refresh (s)** sets how often a camera map is fetched (3 to 60 seconds); an image entity sends a new map when it changes.

**Popup:** the map (**Map left** or **Map centre**), cleaned area, cleaning time and battery, **Clean**, **Stop** and **Dock**, and a menu (⋯) with the suction power, the rooms to clean and **Locate**. Rooms are the Home Assistant areas mapped to the vacuum; they need Home Assistant 2026.3 or newer and the area mapping in the vacuum's entity settings.

### Timer

Starts timers on the display and shows the ones that run there, on every display. Displays with a microphone also take them by voice ("set a timer for 10 minutes named pasta"). It needs HomeTiles Bridge, on ESP32-S3 displays v0.9.11.

- **Without a length:** the tile opens the Status card: its **Status** tab while a timer runs, otherwise its **Timer** tab to start one from a length or a preset.
- **With a length** (**Length:** in hours, minutes and seconds): the **Start** bar starts a timer named like the tile; while the timer runs, the bar shows the time left. A tap elsewhere on the tile opens the Timer tab.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v0910-tile-timer-egg.png" alt="Timer tile Egg with a length of 5:00 and Start" width="194" height="152" loading="lazy">
<figcaption>Egg, 5 minutes</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v0910-tile-timer-pizza.png" alt="Timer tile Pizza with a length of 15:00 and Start" width="194" height="152" loading="lazy">
<figcaption>Pizza, 15 minutes</figcaption>
</figure>
</div>

<figure class="ht-screenshot">
<img src="../images/v0910-status-timers.png" alt="Timer tiles for an egg and a pizza with their time left, and the same timers on the Status card" width="1280" height="800" loading="lazy">
<figcaption>Timer tiles at the bottom, their timers on the Status card</figcaption>
</figure>

The icon is timer amber unless the tile has its own color. Running timers show in the [head bar](device-ui.md#notifications-and-timers) with pause, +1 min and cancel; a timer's icon follows its name (a pot for pasta, a cup for tea, a washing machine for laundry). When a timer ends, it rings on the speakers of the [Audio](web-admin.md#audio) page with the **Timer** sound and **Timer volume** set there, and the display shows an alert card with **Stop**.

## Local Tiles

These types work without Home Assistant.

### Clock

Shows the time and date. Choose the style (**Digital**, **Analog** or **Wall clock**), the weekday, the date format, the alignment and rolling digits; the formats follow the display's localization unless you set them per tile. Tap a clock to open the [screensaver](screensaver.md).

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot">
<img style="width:312px" src="../images/v09-tile-clock.png" alt="Digital clock with the weekday and date" width="404" height="152" loading="lazy">
<figcaption>Digital</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:312px" src="../images/v09-tile-clock-analog.png" alt="Transparent analog clock with the time and date beside it" width="404" height="152" loading="lazy">
<figcaption>Analog, transparent</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-clock-wall.png" alt="Wall clock with a slate dial and gold batons" width="194" height="152" loading="lazy">
<figcaption>Wall clock</figcaption>
</figure>
</div>

### Text

A label with a selectable font size, aligned left, centered or right and top, middle or bottom. It can be half a cell high and **Transparent**, for example as a heading above a group of tiles, as on the [Lights page](device-ui.md#head-bar-and-pages).

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot">
<img style="width:312px" src="../images/v09-tile-text.png" alt="Text tile Welcome home" width="404" height="152" loading="lazy">
<figcaption>Text</figcaption>
</figure>
</div>

### Folder

Opens a sub-page with its own grid. In the head bar layouts its head has an **X** to go back; the classic layout adds a back tile. A folder on Home can also become a [page](web-admin.md#pages). See [Folders](web-admin.md#folders) for setup and optional PIN protection.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-folder.png" alt="Folder tile Scenes filled in purple" width="194" height="152" loading="lazy">
<figcaption>Folder</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-folder-garden.png" alt="Folder tile Garden filled in green" width="194" height="152" loading="lazy">
<figcaption>Folder</figcaption>
</figure>
<figure class="ht-screenshot">
<img style="width:150px" src="../images/v09-tile-folder-pin.png" alt="Protected folder tile Security" width="194" height="152" loading="lazy">
<figcaption>Protected folder</figcaption>
</figure>
</div>

A folder tile can follow an entity inside it: with [rules](web-admin.md#colors-and-rules) and **Entity color**, a Climate folder turns orange while heating and blue while cooling.

A protected folder asks for its PIN before it opens. The PIN pad takes the folder tile's color and shows the folder's name with the state **Locked**; below **Enter PIN**, one dot appears per typed digit. The PIN has 4 to 8 digits.

<div class="ht-type-shots" markdown>
<figure class="ht-screenshot ht-popup">
<img style="width:420px" src="../images/v09-popup-pin.png" alt="PIN pad of a protected folder" width="800" height="800" loading="lazy">
<figcaption>PIN entry</figcaption>
</figure>
</div>

### Animation

Plays a `.panim` pixel animation from `/animations` on microSD. Configure frame rate, fit, and zoom.

### Empty

Leaves an empty cell for spacing.
