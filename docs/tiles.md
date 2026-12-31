# Tiles

A dashboard is made of tiles. Each one shows or controls one thing: a sensor, a light, the music, a camera. You add them in the [Web Admin](web-admin.md#add-a-tile), and a tap on the panel switches something or opens a popup with the details.

<a id="create-a-tile"></a>

## Which tile for what { #types }

<p class="ht-chips__title">Show values</p>

::: index
sensor | gauge | #66BB6A | Sensor | Temperature, power, any number or text
binary-sensor | door-open | #FFCA28 | Binary Sensor | Open or closed, motion or clear
energy | lightning-bolt | #FFA726 | Energy | Today's kWh, and by week, month and year
power-flow | transmission-tower | #AB7DF6 | Power Flow | Solar, grid, battery and home at a glance
weather | weather-partly-cloudy | #FFCA28 | Weather | Now and the next days
calendar | calendar | #5B9BF0 | Calendar | Events as a list, a week or a month
:::

<p class="ht-chips__title">Control</p>

::: index
switch | lightbulb | #FFB26B | Switch | Lights with a dimmer, sockets, automations
cover | blinds | #9C6BD0 | Cover | Blinds, curtains, garage doors
climate | thermostat | #FF7043 | Climate | Heating and cooling
fan | fan | #26C6DA | Fan | On, off and speed
button | gesture-tap | #EC6FA9 | Button | Run a scene, script or button
vacuum | robot-vacuum | #26A69A | Vacuum | Clean, stop, dock, and the map
number | numeric | #C5CAD2 | Number | Set a value, for example hot water
select | form-dropdown | #C5CAD2 | Select | Pick one of several options
datetime | clock-edit-outline | #C5CAD2 | Date/Time | Set a time or a date
:::

<p class="ht-chips__title">Music, cameras, security</p>

::: index
media | speaker | #7E9BD8 | Media | Cover, title and playback controls
camera | cctv | #29B6F6 | Camera / Picture | Live video, rain radar, webcams
lock | lock | #4CAF50 | Lock | Lock, unlock, open the door
alarm-panel | shield-home | #EF5350 | Alarm Panel | Arm and disarm
:::

<p class="ht-chips__title">On the panel itself</p>

::: index
timer | timer-outline | #FFA000 | Timer | Start a timer with one tap
clock | clock-outline | #C5CAD2 | Clock | Digital, analog or a wall clock
text | format-text | #C5CAD2 | Text | A heading above a group of tiles
folder | folder | #66BB6A | Folder | Opens a page of its own
animation | animation-play | #C5CAD2 | Animation | A pixel animation from the microSD card
empty | border-none-variant | #C5CAD2 | Empty | Keeps a cell free
:::

[Try them in the live demo](index.md){ .ht-try }

## What all tiles share { #shared }

**Size.** Tiles grow in half steps. Most of them can also be half a cell high; they then show the title and the value beside the icon, without a bar.

::: tiles
tile-size-half | Half height | A light tile of half height at 50 percent
tile-size-one | 1 × 1 | A light tile of one cell with its dimmer
tile-size-two | 2 × 1 | The same light tile two cells wide
:::

**Title.** It stands beside the icon. Press **Enter** in the title field for a second line. A title that is too long ends in `…`.

**Color.** The color always comes from the icon: the entity's own (a light shows its real color), or the one you pick. **Fill** colors the whole tile with it. [Rules](web-admin.md#colors-and-rules) change color and icon by a value or a state.

**Popup.** A tap or a long press opens it, you choose which under **Open popup**. How popups work is described under [On the panel](device-ui.md#popups).

<a id="home-assistant-tiles"></a>

## Tiles that show values { #show-values }

### Sensor { #sensor }

Shows any `sensor` entity, a number or a text.

::: tiles
tile-sensor | Value | CO2 tile with its value in the middle
tile-sensor-graph | Graph of the last 24 hours | Solar power with the graph of the day
tile-sensor-stripes | Bar, stripes | Humidity as a bar of stripes
tile-sensor-ring | Ring | Soil moisture as a ring
tile-sensor-arc | Ring, open, value inside | Battery as an open ring of stripes with the value inside
tile-sensor-level | Bar, filled | Battery of the car as a filled bar
:::

- **Layout:** **Value**, **Graph**, **Bar** or **Ring**. Bar and Ring take a **Min** and **Max**, a **Shape** (filled, a line or stripes), and the value in the head or inside.
- **Unit**, **Decimals** and **Value size** set how the number looks. Empty decimals show the value as Home Assistant sends it.

**Popup:** the history as a graph over **30D**, **7D**, **24H**, **6H** or **1H**. Move your finger along it to read an earlier value; the marker stays where you let go. A text sensor shows its states as a timeline with a list. Choose **Open popup: Never** where a history helps nobody.

::: popups
popup-sensor | 24 hours, with a value read at 10:26 | Popup with the solar power of 24 hours and a marker
popup-sensor-week | 7 days | The same sensor over seven days
:::

A sensor wired to the panel itself works here too, see [Local hardware I/O](hardware-io.md#sensors).

### Binary Sensor { #binary-sensor }

Shows a `binary_sensor` in the right words for what it is: Open or Closed, Detected or Clear. The icon changes with the state.

::: pair
tile-binary | Half height | Door tile, open
tile-binary-motion | Motion | Hall motion tile, detected
tile-binary-one | 1 × 1 | Door tile of one cell, open
popup-binary | Popup, 24 hours | Timeline and list of a motion sensor
:::

**Popup:** the last 24 hours or 7 days as a timeline, with every change listed below.
::: end

### Energy { #energy }

Shows the statistics of Home Assistant's **Energy Dashboard**: electricity, gas, water or cost. Switch the category on once in the [Bridge options](bridge.md#energy-dashboard).

::: tiles
tile-energy | Value | Solar yield of today
tile-energy-graph | Graph: today by the hour | Solar yield of today as hourly bars
tile-energy-consumption | Consumption | Consumption of today as hourly bars
:::

**Popup:** bars for **Today** (by the hour), **Week** and **Month** (by the day) and **Year** (by the month). Tap a bar to read it. The week starts on the day set under **Settings > Localization** in the Web Admin.

::: popups
popup-energy-day | Today | Solar yield by the hour
popup-energy-year | Year | Solar yield by the month
:::

### Power Flow { #power-flow }

Shows where the power goes right now, between solar panels, grid, battery and home. Dots run along the lines in the direction of the power, faster when there is more of it. A tap on a node opens the history of its sensor.

::: tiles
tile-power-flow | The sun supplies the home and charges the battery | Power flow tile with solar, grid, battery and home
:::

- Choose a power sensor for each node. A node without a sensor stays hidden. A **Battery charge** sensor adds the percentage.
- Grid and battery can take **one sensor** for both directions. It must be **positive** when you draw power from the grid and when the battery discharges. If yours counts the other way, switch on **Invert sign**.
- If you have a sensor of its own for each direction, switch on **Two sensors** and choose both: **Grid import** and **Grid export**, **Discharge power** and **Charge power**.
- **Add consumer** shows up to five devices behind the home, for example a heat pump or a wallbox. They are a part of the home's power, and what they don't measure stays in the home's value. The tile then needs to be at least 3 cells wide and grows by itself if there is room beside it. With 4 cells it also shows the names.
- **Show title and icon** adds a head, **Show card** the card behind the nodes.

::: tiles
tile-power-flow-consumers | With three consumers | Power flow tile with a heat pump, a washer and a fridge behind the home
:::

### Weather { #weather }

Shows a `weather` entity: the weather now, and as many of the next days or hours as fit the width. The forecast needs 1.5 cells of height.

::: tiles
tile-weather | Days | Weather tile with four days
tile-weather-hours | Hours | Weather tile with the next four hours, their temperature and chance of rain
:::

- **Forecast:** **Days** with the highest and lowest temperature, or **Hours** with the temperature and the chance of rain. The hours are the ones your weather service has, for some every three or six; a service without any shows the days.
- **Colored weather icons:** off keeps white outlines.
- **Temperature sensor** and **Humidity sensor:** show your own outdoor sensors instead of the weather service's current values, as in `21.5 °C · 64 %`. The forecast stays.

**Popup:** temperature, rain amount and rain probability for the next days, or by the hour under **Today**. The arrows move on.

::: popups
popup-weather | The next days | Weather popup with seven days
popup-weather-hours | By the hour | Weather popup with the hours of a day
:::

### Calendar { #calendar }

Shows up to four `calendar` entities, each in its own color.

::: tiles
tile-calendar | Agenda, 2 × 2 | Calendar tile with the next events
tile-calendar-month | Month, 2 × 2 | Calendar tile with the month
tile-calendar-week | Week, 2.5 × 1.5 | Calendar tile with seven days, today marked, and dots for the events
tile-calendar-next | Up next, 2 × 1 | The next event with a countdown
tile-calendar-half | Today, half height | Half-height calendar tile
tile-calendar-one | Countdown, 1 × 1 | Countdown to the next event
:::

- **View:** **Agenda** adapts to the size of the tile, as in the pictures. **Week** shows seven days with a dot per calendar; give it 1.5 cells of height. **Month** needs at least 2 × 2 cells and a panel larger than 480 × 480. **Today** counts today's events on a half-height tile.
- **Week starts on:** Automatic follows **Settings > Localization**, or choose a day for this tile.

**Popup:** the month; tap a day to see its events. **List** shows the coming four weeks.

::: popups
popup-calendar | Month | Calendar popup with the month and the events of a day
popup-calendar-list | List | Calendar popup with the coming events
:::

Times are in Home Assistant's time zone. A changed event arrives within 15 minutes.

## Tiles that control { #control }

### Switch { #switch }

Switches lamps, sockets and everything else that can be on or off. A light fills the tile with its own color.

::: tiles
tile-switch-dimmer | Dimmer | Light tile with a dimmer bar in warm white
tile-switch-color | Dimmer, colored light | Light tile in purple
tile-switch-on | Switch, on | Coffee machine, on
tile-switch-off | Switch, off | TV, off
tile-switch-vertical | Vertical, 1 × 2 | Light tile two cells high with its bar at the bottom
:::

- **Layout:** **Automatic** shows a dimmer for lights that can dim and a switch for the rest. **Dimmer**, **Switch** or **Icon Button** (no bar, the whole tile is the button) set it by hand.
- **Orientation:** **Horizontal** lays the bar across the tile, **Vertical** stands it up.
- Drag the bar to dim. On a half-height tile a tap switches, and the other gesture opens the popup.

**Popup:** brightness, color and color temperature, as far as the light supports them. Everything else gets a large on/off switch.

::: popups
popup-light-brightness | Brightness | Popup with the brightness slider
popup-light-color | Color | Popup with the color wheel
popup-light-temperature | Color temperature | Popup with the color temperature slider
popup-switch | A socket | Popup with an on/off switch
:::

| Entity | What the tile does |
| --- | --- |
| `light`, `switch`, `input_boolean` | Turns it on and off |
| `automation` | Enables or disables the automation. It does not run its actions. |
| `fan`, `humidifier`, `remote`, `siren` | Turns it on and off with its own defaults. For speeds use the [Fan](#fan) tile. |
| [Outputs and relays](hardware-io.md) of the panel | Switches them, also without Home Assistant |

### Cover { #cover }

Moves a `cover`: blinds, curtains, a garage door. The bar shows the position; drag it to move the cover there. The arrow in the icon pulses while it moves.

::: pair
tile-cover | Blinds | Blinds tile at 36 percent
tile-cover-curtain | Curtains | Curtains tile at 80 percent
tile-cover-half | Half height | Half-height tile of the garage door
popup-cover | Popup | Popup with the position slider
:::

**Popup:** the position and, where the cover has it, the tilt, or buttons for open, stop and close.
::: end

### Climate { #climate }

Controls a `climate` entity: a thermostat, a radiator valve or an air conditioner. The color shows what it does: orange while heating, blue while cooling.

::: tiles
tile-climate-heat | Heating | Climate tile while heating
tile-climate-cool | Cooling | Climate tile while cooling
tile-climate-large | 2 × 2 with mini-tiles | Large climate tile with temperature, mode and target
:::

- A small tile shows the target between **−** and **+**.
- Larger tiles hold **mini-tiles** for temperature, humidity, target and mode. [Arrange them](web-admin.md#climate-mini-tiles) as you like, or leave them on **Automatic**.

**Popup:** the target on a dial, with mode, preset, fan and swing where the device has them.

::: popups
popup-climate | Heating | Climate popup with the dial
popup-climate-mode | Choosing the mode | Climate popup with the mode list open
:::

### Fan { #fan }

Controls a `fan`. The bar sets the speed: in steps for fans with a few speeds, stepless for others, as a switch for fans without speeds. **Orientation: Vertical** stands it up.

::: pair
tile-fan | On, speed 2 | Fan tile with three speed segments, two of them lit
popup-fan | Popup | Fan popup with three speeds
:::

**Popup:** the speed on a large slider and, where the fan has them, preset, oscillation and direction.
::: end

### Button { #button }

Runs something with one tap: a scene, a script or a button. There is no popup.

::: tiles
tile-button-movie | 1 × 1 | Button tile Movie night
tile-button-dinner | 1 × 1 | Button tile Dinner
tile-button-relax | Half height | Half-height button tile Relax
:::

| Entity | What a tap does |
| --- | --- |
| `scene` | Activates the scene |
| `script` | Starts the script without extra fields. Give it defaults if it needs any. |
| `button`, `input_button` | Presses it once |

### Vacuum { #vacuum }

Controls a `vacuum`. From 2 × 2 cells the tile shows the map.

::: tiles
tile-vacuum | 2 × 2 with the map | Vacuum tile with map, state and buttons
tile-vacuum-row | 2 × 1 | Vacuum tile in one row
:::

- **Map:** **Automatic** takes the picture of the vacuum's own device, or choose an `image` or `camera` entity. **Refresh** sets how often a camera map is fetched.
- **Popup:** the map on the left or in the centre.
- Only the buttons the vacuum supports are active.

**Popup:** the map, the cleaned area, time and battery. **⋯** holds the suction power, the rooms or a single spot, and **Locate**. Rooms need Home Assistant 2026.3 or newer and the area mapping in the vacuum's settings there.

::: popups
popup-vacuum | Cleaning | Vacuum popup with the map
popup-vacuum-menu | The menu | Vacuum popup with the suction power
:::

### Number { #number }

Sets a `number` or `input_number`. The control follows Home Assistant: a slider, **−** and **+** for temperatures, or a roller. The new value is sent when you let go.

::: pair
tile-number | 1 × 1 | Number tile with the hot water temperature
tile-number-half | Half height | Half-height number tile
popup-number | Popup | Number popup with stepper, graph and list
:::

**Popup:** the control with the history below it.
::: end

### Select { #select }

Picks one option of a `select` or `input_select`. The tile shows the chosen one.

::: pair
tile-select | 1 × 1 | Select tile with the cleaning mode
popup-select | Popup, the list open | Select popup with the open list of options
:::

**Popup:** the list of all options, and below it when which one was chosen.
::: end

### Date/Time { #datetime }

Sets a `time`, `date`, `datetime` or `input_datetime`, for example a wake-up time.

::: pair
tile-datetime | 1 × 1 | Wake-up time tile
popup-datetime | Popup | Date/Time popup with rollers for hours, minutes and seconds
:::

**Popup:** swipe the hours and minutes up and down; dates have step buttons. Below stand the earlier values.
::: end

## Music, cameras, security { #more }

### Media { #media }

Shows a `media_player` with cover, title and controls. It needs at least 2 × 1.5 cells. With **From cover**, tile and icon take the colors of the cover.

::: tiles
tile-media | Playing | Media tile with cover, title and controls
tile-media-volume | Volume on the tile | Media tile with its volume bar open
tile-media-more | More buttons | Media tile with stop, shuffle and repeat
:::

- **Also on the tile:** **Volume** adds the speaker on the left, **More buttons** the **⋯** on the right with on/off, stop, shuffle and repeat. Both need two cells of height.
- **Popup:** **Cover left** or **Cover centered**.

**Popup:** cover, position, controls and volume. Only what the player offers appears. The first two thirds of the volume bar cover 0 to 30 %, where most listening happens. The **⋯** opens on/off and stop, and up to three lists:

- **Speakers:** play on several speakers together.
- **Source:** the player's sources and sound modes.
- **Library:** browse Home Assistant's media and start a title, album or playlist.

::: popups
popup-media | Playing | Media popup with cover and controls
popup-media-menu | Speakers | Media popup with the list of speakers
popup-media-source | Source | Media popup with the list of sources
popup-media-library | Library | Media popup with the library
:::

<a id="camera-experimental"></a>

### Camera / Picture { #camera }

Shows a live camera, a picture, the rain radar or a webcam. One tile holds up to eight entries of one source; the popup's **⋯** switches between them.

::: tiles
tile-camera | A camera | Camera tile with the garden
tile-camera-radar | Rain radar | Camera tile with the rain radar
:::

Choose the **Source**:

- **Home Assistant:** `camera` and `image` entities, also the [built-in camera](home-assistant.md#built-in-camera) of another panel.
- **Rain radar:** your home, a zone, a town or coordinates. There is nothing else to set up.
- **Webcam:** the address of a webcam, see [below](#add-a-webcam).

**Button** adds a scene, script or button to an entry, for example the door opener. It stands at the bottom right of the popup.

Under **Tile**, choose what the tile itself shows:

- **Show:** the **Picture**, **Live** video, or only the icon. **Refresh** sets how many seconds pass between two pictures, 3 to 60.
- **Tile shows:** a fixed entry, or the one last chosen in the popup.
- **Scaling** fits the picture into the tile, **Circle and title** makes them dark or light and lets the picture through.

Under **Popup and full screen**, choose what a tap opens:

- **Tap opens:** the **Popup**, or the **Full screen** at once.
- **Show:** **Live** video, or a **Picture** every few seconds with its own **Refresh**, for example for a webcam. This saves your Home Assistant computer a lot of work and needs the Bridge v0.9.14.

::: popups
popup-camera | A door camera with a button | Camera popup with a button Open door
popup-radar | Rain radar of the last two hours | Rain radar popup with the time bar
:::

**Live** is there for cameras of Home Assistant and plays while the tile is on the screen, with up to 15 pictures per second. On an ESP32-S3 a large tile gets fewer. Every live tile gives your Home Assistant computer some work.

In the popup and in full screen, ESP32-P4 panels play up to 30 frames per second. ESP32-S3 panels reach about 15 in the popup and about 25 in full screen, those with more than 480 x 480 pixels fewer. A doorbell can open a camera by itself, see [Open a view from an automation](home-assistant.md#open-a-view). No picture? See [Troubleshooting](faq.md#no-camera-video).

#### Add a webcam { #add-a-webcam }

1. Open the page of that one webcam in your browser and copy its address.
2. In the tile, choose **Source: Webcam**, then **Add webcam**, and paste it. The Web Admin tells you within seconds whether it finds a picture.
3. If it does not, right-click the picture in your browser, choose **Copy image address**, and paste that instead.

A new picture comes every 10 minutes, and the popup plays the last 24 hours.

| Portal | Paste | You get |
| --- | --- | --- |
| Foto-Webcam | `https://www.foto-webcam.eu/webcam/<name>/` | A picture every 10 minutes, the last day at once |
| Panomax | `https://<place>.panomax.com/` | The current preview of the panorama |
| snow-online | The webcam's page | The current picture |
| Any other site | The page or the picture's address | Collects from the moment you add it |

!!! note
    The pictures belong to the webcam's operator. Show only what the site allows.

### Lock { #lock }

Controls a `lock`: green while locked, red while unlocked, orange while it moves. The bar locks and unlocks.

::: tiles
tile-lock | Locked | Lock tile, locked, green
tile-lock-open | Unlocked | Lock tile, unlocked, red
:::

**Popup:** a large switch and, for locks that can open the door, **Open door**, which asks once more. If the lock has a code, you enter it first.

::: popups
popup-lock | Locked | Lock popup with the switch and Open door
popup-lock-code | Code entry | Code entry of a lock
:::

### Alarm Panel { #alarm-panel }

Controls an `alarm_control_panel`: green while armed, red when triggered. The bar holds **Disarm** and the modes that fit.

::: pair
tile-alarm | Armed | Alarm panel tile, armed away
tile-alarm-triggered | Triggered | Alarm panel tile, triggered
popup-alarm | Popup | Alarm popup with the modes
:::

**Popup:** every mode of the alarm panel, and **Disarm**.
::: end

<a id="lock-and-alarm-security"></a>

#### What locks and alarm panels need { #lock-security data-toc-label="Security of both" }

- The panel must be [paired](bridge.md#pair-a-panel) and have a [Web Admin password](web-admin.md#web-admin-password). Otherwise the tile says what is missing.
- Unlocking, opening and disarming always ask for the entity's code, and Home Assistant checks it. For a device without a code, allow it under **Allow opening without a code** in the [Bridge options](bridge.md#entities).
- After five wrong codes the entry is blocked for a while. Only codes of digits work.
- Both tiles are not available on the screensaver.

## Tiles of the panel itself { #local-tiles data-toc-label="On the panel itself" }

### Timer { #timer }

Starts a timer with one tap. Give it a **Length** and a title; while it runs, the bar shows the time left. Without a length the tile opens the panel's timer page.

::: tiles
tile-timer | Running | Timer tile Egg with the time left
tile-timer-ready | Ready | Timer tile Tea with Start
:::

Running timers also stand in the [head bar](device-ui.md#timers-and-messages). When one ends, it rings on the speakers chosen under [Audio](web-admin.md#audio).

### Clock { #clock }

Shows the time and the date. A tap opens the [screensaver](screensaver.md).

::: tiles
tile-clock | Digital | Digital clock
tile-clock-analog | Analog | Analog clock with time and date
tile-clock-wall | Wall clock | Wall clock
:::

- **Style:** **Digital**, **Analog** or **Wall clock**, with several colors for dial and hands.
- Time and date each have their size, format and alignment, and can be switched off. **Weekday** adds the day, **Roll digits** lets the digits roll over.
- Without **Tile borders** it stands on the page without a card.

### Text { #text }

A short text of up to 31 characters, for example as a heading above a group of tiles. Choose its size and its place in the tile; without **Tile borders** it stands on the page without a card.

::: tiles
tile-text | A heading above two lights | Text tile Living room above two light tiles
:::

### Folder { #folder }

Opens a page of its own with more tiles. A folder on Home can become one of the [pages](web-admin.md#pages) you swipe to, and it can ask for a [PIN](web-admin.md#folders).

::: pair
tile-folder | Folder | Folder tile Scenes
tile-folder-garden | Folder | Folder tile Garden
popup-pin | A folder with a PIN asks first | PIN entry of a protected folder
:::

With [rules](web-admin.md#colors-and-rules) a folder shows what happens inside: a Climate folder that turns orange while the heating runs.
::: end

### Animation { #animation }

Plays a `.panim` pixel animation from the `/animations` folder of the microSD card, with its own frame rate, fit and zoom.

### Empty { #empty }

Keeps a cell free.
