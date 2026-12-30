# On the panel

What you see on the screen, and what a tap, a long press or a swipe does. You arrange all of it in the [Web Admin](web-admin.md).

::: marks
screen-home | | Home page of a 10-inch panel with numbers on its parts
3 | 5 | **Page:** its icon and name. A tap here opens the overview of all pages.
22 | 10.3 | **Page dots:** which page is open. Swipe sideways to turn the page.
97 | 5 | **Clock:** a tap opens the [status card](#status-card) with brightness, volume, timers and messages.
17 | 17.5 | **Half-height tile:** title and value beside the icon.
49 | 28 | **Tile with a bar:** drag it to dim. A tap on its head opens the popup.
97 | 18.5 | **Large tile:** shows more, the larger it is.
80.8 | 79.5 | **Folder:** opens a page of its own.
:::

## Gestures { #gestures }

| Do this | And this happens |
| --- | --- |
| Tap a tile | Opens its [popup](#popups) or switches it |
| Hold a tile | Does the other one, if the tile can do both |
| Swipe sideways | Turns the page. In a folder and in Settings, a swipe to the right goes back |
| Swipe up from the bottom edge | Goes one level up, like on a phone: a popup or Settings closes, a folder leads back to its page, a page to Home. On Home it opens the [screensaver](screensaver.md) |
| Swipe down from the head bar | Left half: the overview of all pages. Right half: the [status card](#status-card) |
| Swipe a popup to the right | Closes it |

<a id="edge-swipes"></a>

In the classic layout, which has no head bar, a swipe from the top edge opens Settings and one from the left edge goes back.

If you'd rather only tap, switch off **Swipe gestures** in the Web Admin under [Global](web-admin.md#global-settings).

Whether a tap or a long press opens the popup, you choose for every tile in the Web Admin under **Open popup**.

<a id="head-bar-and-pages"></a>

## Pages and folders { #pages }

Beside Home there can be up to five pages. Swipe between them, or tap the page's name for the overview and then the page you want.

::: screens
screen-overview | The overview of all pages | Overview with pictures of Home, Lights, Climate, House and Energy
screen-lights | A page: lights by room | Lights page with headings for each room
:::

<a id="folders"></a>

A folder tile opens a page too. The button under its name leads back. A folder with a PIN asks for it first.

Which folders are pages, you set in the Web Admin under [Pages](web-admin.md#pages); what the head bar shows, under [Head bar](web-admin.md#head-bar).

<a id="notifications-and-timers"></a>

## Timers and messages { #timers-and-messages }

Running timers and new messages stand in the middle of the head bar. With several, drag the pile to go through them. A new message also shows as a card in the middle of the screen until you tap it, or for 10 seconds.

::: screens
screen-message | A new message | Card in the middle of the screen: The laundry is done
screen-status | The status card with a message and a timer | Status card with brightness, volume, one message and one timer
:::

### Status card { #status-card }

A tap on the clock or on a message opens it:

- **Brightness** and, on panels with a speaker, **volume**.
- Every message and timer. A timer has pause, **+1 min** and **X**; **X** also removes a message.
- At the bottom: the moon turns the screen off, the two tabs switch to the timer page, the gear opens Settings.

On the timer page you start one from a length or a preset. Panels with a microphone also take "set a timer for 10 minutes". When a timer ends, it rings until you tap **Stop**.

What may appear as a message, and with which sound, you set in the Web Admin under [Notifications](web-admin.md#notifications).

## Popups { #popups }

A popup shows more than fits on a tile, and takes its color. [Tiles](tiles.md) shows the popup of every type.

- Close it with the **X**, a tap beside it or a swipe to the right. **Settings > Display** can also close it after a time.
- In a graph, move your finger to read an earlier value; tap a bar in an Energy popup.
- Home Assistant can open a popup by itself, for example the door camera when the bell rings: see [Open a view](home-assistant.md#open-a-view).

## Light, dark, upright, small { #looks }

<a id="light-theme"></a>

::: screens
screen-home | Dark | Home page in the dark theme
screen-home-light | Light | Home page in the light theme
:::

Choose **Dark**, **Light** or **Automatic** under **Settings > Display**. Automatic is light by day and dark at night.

<a id="layouts"></a>

::: row
screen-upright | Mounted upright | Home page on an upright 10-inch panel
screen-square | A 4-inch panel | Home page on a square 4-inch panel
:::

Panels with an ESP32-P4 can hang upright, and the 7-inch ones with an ESP32-S3. The setup asks for it, and the [layout window](web-admin.md#layouts) changes it later. Each layout keeps its own places for the tiles.

## Settings { #settings }

Tap the clock, then the gear at the bottom of the [status card](#status-card). A new panel also has a **Settings** tile on Home. If a [PIN](web-admin.md#settings-access) is set, the panel asks for it.

### Display { #display }

::: screen
screen-settings-display | On panels with a speaker the page is called Display & Sound | Settings page with brightness, sleep, rotation, theme, volume and microphone
:::

- **Sleep** turns the screen off after a time without a touch. The **screensaver** has its own time and brightness.
- **Rotation** turns the picture, in quarter turns or upside down, whatever the panel can do.
- **Advanced:** **Back to Home** returns to the first page after a time, **Close popup** closes an open one.
- **Night mode** makes the screen dimmer or turns it off between two times. A touch or a new message brightens it for a while; on a dimmed screen the first touch does only that.
- **Swipe animation** lets the page follow your finger. Folders and Settings are pushed off to the side when you swipe back. It is on from the start; a panel that already had the switch keeps it as it is.

**Never** switches a time off.

### Network { #wifi }

The connected network, the networks around, and Ethernet on panels that have it. **Hotspot** opens a network of the panel's own, so you can set up the WiFi from your phone.

### Localization { #localization }

::: screen
screen-settings-localization | Localization | Settings page with language, time zone, time format, date format and keyboard
:::

Languages: English, German, French, Polish, Czech, Slovak, Spanish, Italian and Russian. The time zone **Automatic** is the one of Home Assistant. The time comes from time servers on the internet, and from Home Assistant when the panel cannot reach them. The keyboard follows the language. The key beside **?123** shows its special letters, and holding a letter offers its accents.

### System { #system }

::: screen
screen-settings-system | System | Settings page with firmware version, connection, pairing and Web Admin password
:::

- **Update** looks for a [new version](updating.md).
- **Home Assistant** shows whether the panel is connected, and how.
- **Pairing** connects the panel with Home Assistant or ends it.
- **Web Admin password** lets you set the first one, or remove a forgotten one.
- **Setup** runs the first setup again, **Restart** restarts the panel.

<a id="built-in-camera-indicator"></a>

## Camera and microphone { #camera-indicator }

A dot beside the clock shows what is on:

- **Green:** Home Assistant uses the panel's [own camera](home-assistant.md#built-in-camera). To end the picture, open the [status card](#status-card) and tap the camera at its top.
- **Blue:** the microphone listens for its [wake word](home-assistant.md#voice-assistant).

The classic layout has no head bar. There, a red line and the words **Camera active** show the camera; a tap on them ends the picture.
