# Web Admin

The Web Admin is a page on the panel itself. Open it in your computer's browser and build the dashboard there; nothing has to be installed.

The panel shows its address in the last step of the setup and under **Settings > Network**, for example `http://192.168.1.50`. Home Assistant links it on the panel's device page.

::: admin
admin-home | The preview on the left is your panel. A click on a tile opens its settings on the right. | Web Admin with the preview of the Home page and the settings of a light tile
:::

Everything you change is saved at once and appears on the panel.

<a id="creating-a-tile"></a>

## Add a tile { #add-a-tile }

1. Click a free cell in the preview.
2. Choose the **type**. [Tiles](tiles.md) shows all of them with pictures.
3. Choose the **entity**. Name and icon come along.

::: side
admin-picker | Searching for an entity | The entity picker with the search word temp and five results
:::

The entity picker searches by name, room or device:

- **Recent:** what you picked last in this browser.
- **Favorites:** the entities this panel already uses.
- **All:** everything that fits this type of tile.

A panel with a [Web Admin password](#web-admin-password) finds every entity in Home Assistant. Without one, the picker offers only what you released in the [Bridge options](bridge.md#entities).
::: end

<a id="type-specific-settings"></a>

## Tile settings { #tile-settings }

::: side
admin-tile-sensor | The settings of a Sensor tile | Settings of a sensor tile: entity, title, icon, color, layout, popup and rules
:::

Every tile has the same parts, from top to bottom:

- **Entity:** what it shows or controls.
- **Title and icon:** **Auto** takes both from Home Assistant. Press **Enter** in the title for a second line. A click on the icon opens the catalog with more than 7000 icons; **No icon** there leaves only title and value.
- **Color:** **Automatic** uses the entity's own color, **Custom** yours. **Fill** colors the whole tile.
- **Advanced:** what this type can do, for example **Layout**, **Unit**, **Value size**, and whether a short or a long press opens the popup.
- **Rules:** change color and icon by themselves, see [Colors and rules](#colors-and-rules).
::: end

<a id="moving-resizing-copying"></a>

## Move, resize, copy { #move-resize-copy }

- **Move:** drag the tile to another cell.
- **Resize:** drag its corner. Tiles grow in half steps, and most can be half a cell high.
- **Copy** and **Paste:** also into another folder. Paste needs a free cell.
- **Delete:** clears the cell.

## Folders { #folders }

A tile of the type **Folder** opens a page of its own. The folder gets a tab at the top of the Web Admin; fill it like Home. On the panel, the button under the folder's name leads back.

- **PIN:** switch on **Protect this folder with a PIN**, enter 4 to 8 digits and select **Apply PIN**. The panel then asks before it opens the folder.
- **Delete Folder / Tab** removes the folder with all its tiles.

<a id="back-tile"></a>

## Pages { #pages }

Pages are folders you reach by swiping, without a tile on Home. Under the preview are five fields for them.

::: admin
admin-pages | Four pages and a free field | Page fields with Lights, Climate, House and Energy, and the Settings field
:::

- Drag a folder tile from Home into a field: it becomes a page, and its tile leaves Home.
- Or click a free field, then the **+** in it: a new page starts there. Its tab at the top opens it.
- Drag it back out to make it a tile again.

A page cannot have a PIN.

## Head bar { #head-bar }

::: side
admin-head | The Head bar tab | Head bar tab with the title of Home and five switches
:::

The **Head bar** tab sets what stands at the top of the panel:

- **Home title** and icon: the name of the first page, for example your street or the room.
- **Clock**, **Messages**, **Timers** and the **Microphone dot**.
- **Page overview:** without it, a tap on the name does nothing, and you only swipe.
::: end

## Colors and rules { #colors-and-rules }

A tile takes its color from its icon. With rules, color and icon follow a value or a state. Switch **Rules** to **On** and choose what the tile follows:

- **Own entity** or **Other entity:** a button can follow a light, a folder the heating.
- **Entity color:** the color the entity has itself, for example heating and cooling.
- **Own rules:** you choose the colors, by value or by state.

While no rule matches, or Home Assistant is offline, the tile keeps its normal color. Every step of a rule can also bring its own icon.

<a id="icon-color-by-value"></a>

### By value { #by-value }

::: side
admin-rules-value | A battery from red to green | Rules by value with a color bar from red to green
:::

For Sensor, Energy and Number tiles.

1. Choose **Smooth** to blend the colors, or **Steps** to change them at each marker.
2. Start from a set: **Cold → Warm**, **Traffic light**, **Battery**, **Humidity** or **Single color**.
3. Set **Min** and **Max**.
4. Drag a marker to move it, click it to choose its color, double-click the bar to add one. Up to six are possible.

With **Fill**, the whole tile takes the current color.
::: end

<a id="icon-color-by-state"></a>

### By state { #by-state }

::: side
admin-rules-state | Only the bin that goes out today stands out | Rules by state: Today in orange, with Fill
:::

For tiles that show a text or a state. Up to six states, each with a color; the first match wins.

- **contains** also matches a part of the text.
- **Fill** colors the whole tile, but only while this row matches.

In the picture, a waste sensor says when the bin goes out. The row for "Today" fills the tile in orange:

::: tiles
tile-rule-today | "Today" matches | Waste tile Paper, filled orange
tile-rule-tomorrow | No match | Waste tile Recycling, plain
:::
::: end

<a id="editing-climate-mini-tiles"></a>

## Climate mini-tiles { #climate-mini-tiles }

A large [Climate](tiles.md#climate) tile holds smaller ones for temperature, humidity, target and mode. Click a mini-tile in the preview to choose what it shows, or drag it to another place. **Automatic** picks what the entity offers. For devices that keep a range, **Heating target** and **Cooling target** are its two limits.

When you make the tile smaller, mini-tiles without room are hidden until it grows again.

## Global settings { #global-settings }

::: side
admin-global | The Global tab | Global tab with tile borders, layout, theme and edge swipes
:::

The **Global** tab applies to the whole panel:

- **Tile borders:** a thin line around the tiles.
- **Layout:** landscape, portrait or classic, see [Layouts](#layouts).
- **Theme:** **Dark**, **Light** or **Automatic** (light by day, dark at night), also for the Web Admin.
- **Edge swipes:** what a swipe from each edge does: **Settings**, **Home**, **Back**, the **Screensaver** or nothing. On a new panel the bottom edge goes **Back**, one level up at a time; on Home the same swipe opens the screensaver. Panels set up before v0.9.14 have **Home** there, which leads to the first page at once. The top edge counts only in the classic layout; the head bar has [its own swipes](device-ui.md#gestures) there.
::: end

## Layouts { #layouts }

A panel keeps three layouts, each with its own places for the same tiles: **Head bar landscape**, **Head bar portrait** for panels mounted upright, and **Classic**, the grid of older versions. A click on **Layout** in the **Global** tab opens this window:

::: admin
admin-layout | Each layout is arranged on its own | Window Change layout with the screen, the pages and the storage
:::

- Drag tiles between the screen and the **Storage** below it. A tile in the storage is not shown in this layout, but keeps its settings.
- **Copy from …** starts with the places of another layout.
- A red tile has no place yet. While a folder or Settings is red, you cannot switch: every folder must stay reachable.
- **Save** stores the places. **Switch** restarts the panel in the chosen layout; you can switch back at any time.
- The **X** on a tile deletes it from every layout.

## Settings { #settings }

<a id="device-settings"></a>

::: admin
admin-set-network | Settings has the same pages as the panel, and a few more | Settings of the Web Admin with the list of pages on the left
:::

| Page | What you find there |
| --- | --- |
| **Network** | WiFi or Ethernet, and a fixed IP address. Both count after a restart. |
| **Localization** | Language, time zone, time and date format, first day of the week |
| **System** | [Firmware update](updating.md), [icon file](#icons), connection to Home Assistant, pairing, [password](#web-admin-password) |
| **Notifications** | [Messages and your own rules](#notifications) |
| **Audio** | [Speakers, sounds and volume](#audio) |
| **I/O** | [Switches, buttons, sensors and LED strips](hardware-io.md) wired to the panel |
| **Built-in camera** | [The panel's own camera](#built-in-camera), where it has one |
| **File Manager** | [Export and import](#import-export), and the microSD card |
| **Screenshot & Diagnostics** | [Screenshots and crash logs](#diagnostics) |

### Notifications { #notifications }

Decides what the panel shows as a [message](device-ui.md#timers-and-messages).

- **Messages to this panel:** what your automations [send to it](home-assistant.md#send-a-message).
- **Notifications from Home Assistant:** everything under the bell in Home Assistant's sidebar. Removing one on the panel removes it there too.
- **Own rules:** up to eight messages the panel makes itself, without an automation.

::: admin
admin-rule | A message when the garage door stands open for 5 minutes | An own rule with entity, condition, waiting time, message, sound and view
:::

The message stays while the condition holds and then disappears by itself. **Open** can show a view of the panel, for example a camera. **Test** shows the message right away.

Below the rules you choose the **Sound** and a quiet time, whether the icon shakes while a message is unseen, whether it wakes the screen, and how long a new message stands in the middle of the screen.

### Audio { #audio }

Sets where the panel's sounds play and how loud. Panels without a speaker have this page too; their timers and messages then sound on a media player.

::: admin
admin-set-audio | Speakers, sounds and how far music is lowered | Audio page with the panel speaker, the list of speakers, sounds and lower music
:::

- **Speakers:** this panel and up to four media players, each with its own volume. The four switches choose what plays there: notifications and timers, the wake word sound, the spoken answer, and whether music gets quieter meanwhile.
- **Sounds:** for the wake word and a finished timer. Your own files go into `<config>/hometiles/sounds` in Home Assistant.
- **Timer volume** counts from each speaker's own volume, 100 to 200 %.
- **Panel speaker, Highest volume:** how loud the panel's own speaker plays at its loudest setting.

### Web Admin password { #web-admin-password }

Without a password, everyone in your network can open the Web Admin. Set one: it protects every page, and a paired panel then finds **all** your entities. [Locks and alarm panels](tiles.md#lock-security) work only with it.

1. On the panel, open **Settings > System** and tap **Allow** next to **Web Admin password**.
2. Within two minutes, enter the new password twice in the Web Admin under **Settings > System**, and select **Set password**. It needs at least 8 characters.

You stay signed in for 30 days. Wrong passwords lock the sign-in for up to five minutes. Forgot it? Remove it on the panel, under **Settings > System**.

The password is never sent as plain text, and the panel stores only a key made from it.

<a id="settings-tile-and-access"></a>

**Allow setup from Home Assistant** below it lets [Claude or your automations](home-assistant.md#assistant) change pages and tiles. It is off from the start.

### PIN for Settings { #settings-access }

Children should not change the settings? Click the **Settings** tile or field and switch on **PIN protection**. The panel then asks for 4 to 8 digits before it opens Settings.

**Hide tile** takes the tile off Home. You still reach Settings with the gear on the [status card](device-ui.md#status-card).

The factory PIN **466384537** (HOMETILES on a phone keypad) always opens Settings and protected folders. A PIN is a child lock, not a login. To protect the Web Admin, use a [password](#web-admin-password).

### Icon file { #icons }

448 common icons are part of the firmware; all 7447 Material Design Icons are in a file on the panel. If it is missing, the panel downloads it once from the GitHub release of its version and restarts. Without it, rare icons show a placeholder.

**Settings > System** shows whether the file is there. If the panel cannot reach GitHub, download the file with the link shown there, choose it under **Icon file**, and select **Update**. The screen stays dark meanwhile.

### Built-in camera { #built-in-camera }

For panels with a camera. **Allow Home Assistant to use the built-in camera** is off at first. Once on, Home Assistant gets a [camera entity](home-assistant.md#built-in-camera), and the panel takes pictures only while somebody looks.

- **Mode:** resolution, frame rate and quality of the live picture.
- **Recording indicator:** whether the panel [shows](device-ui.md#camera-indicator) that the camera is in use.
- **Image:** brightness, contrast, saturation, white balance and gain.
- **Advanced:** rotate or mirror the picture, or swap red and blue if the colors are wrong.

### Backup: export and import { #import-export }

**Export** saves folders, tiles, layouts, pages and the screensaver in one file. **Import** brings them back, also on another panel with another screen size: tiles that find no room wait in the [storage](#layouts), and the import says how many.

PINs, passwords and the I/O pins are not in the file. Pictures stay on the microSD card.

!!! warning
    Import replaces your folders, tiles and the screensaver with those of the file.

<a id="file-manager"></a>

With a microSD card (FAT32 or exFAT) in the panel, the file manager below uploads, downloads, renames and deletes files.

### Screenshot and diagnostics { #diagnostics }

<a id="screenshot-diagnostics"></a>

- **Create & Download Screenshot:** a picture of what the panel shows right now.
- **Download crash log:** why the panel restarted the last times.
- **Core dump:** a memory snapshot of a crash, if there is one.
- **Open SD diagnostics:** a short write and read test of the card.

How to report a crash is described under [Troubleshooting](faq.md#report-a-crash).

<a id="firmware-update"></a><a id="local-hardware-io"></a><a id="screensaver-editor"></a>
