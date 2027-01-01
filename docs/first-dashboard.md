# Your first dashboard

Your panel is flashed and paired with Home Assistant? Then this page takes you from the empty screen to a dashboard of your own. If not, start with [Get started](index.md).

Here you build it tile by tile. Or you say what you want, and [an AI like Claude, ChatGPT or Gemini builds the pages](ai.md) for you.

## How it fits together { #how-it-fits-together }

::: flow
tablet-dashboard | #2DD4BF | Panel | Shows your dashboard. HomeTiles is its firmware.
home-assistant | #29B6F6 | HomeTiles Bridge | An integration in Home Assistant. It passes on states and taps.
laptop | #C5CAD2 | Web Admin | A page on the panel, open in your browser. You build the dashboard here.
:::

Four words come up everywhere:

- **Tile:** one field on the screen. It shows or controls one thing.
- **Popup:** opens over the page when you tap a tile, with everything that did not fit on it.
- **Page:** a screen full of tiles. You swipe from one to the next.
- **Folder:** a page behind a tile, for what you need less often.

## 1. Open the Web Admin { #open-the-web-admin }

The last step of the panel's setup shows its address. You also find it on the panel under **Settings > Network**, or as a link on the panel's device page in Home Assistant. Open it in your computer's browser:

::: admin
admin-empty | A new panel. On the left its screen, on the right the settings of the cell you click | Web Admin with an empty Home page, one cell is selected
:::

## 2. Let it find all your entities { #set-a-password }

Set a password for the Web Admin. It keeps others out, and from then on you can use every entity of Home Assistant without releasing them one by one.

1. On the panel, open **Settings > System** and tap **Allow** next to **Web Admin password**.
2. Within two minutes, enter a password with at least 8 characters in the Web Admin under **Settings > System**.

## 3. Add a light { #add-a-light }

::: side
admin-picker-light | Type a few letters of the name or the room | The entity picker with the search word kitchen and the lights it found
:::

1. Click a free cell in the preview.
2. Choose the type **Switch**.
3. Click **Choose an entity** and pick your light.

That is all. The tile takes the light's name, icon and color, and appears on the panel. Its state follows after a few seconds.

Try it on the panel: drag the bar to dim the light, tap the head of the tile for more.
::: end

::: admin
admin-first | Done. Every change is saved at once | Web Admin with the first tile, a light in the kitchen
:::

The other types work the same way. [Tiles](tiles.md) shows them all with pictures.

## 4. Make it yours { #arrange }

- **Move** a tile by dragging it. **Resize** it at its corner, in half steps.
- Try **Layout** in the tile's settings: a sensor can be a number, a graph, a bar or a ring.
- **Fill** colors the whole tile, so the important ones stand out.

::: tiles
tile-size-half | Half height | A light tile of half height
tile-size-one | 1 × 1 | A light tile of one cell
tile-size-two | 2 × 1 | A light tile two cells wide
:::

## 5. Add a page { #add-a-page }

Home is full? Make a second page:

1. Click a free field below the preview, then the **+** in it.
2. Give the page a title and an icon.
3. Open its tab at the top and fill it like Home.

On the panel you swipe to it.

::: admin
admin-page-new | A new page Lights: its field at the bottom left, its tab at the top | Web Admin with a new page Lights in the first page field
:::

## Ideas for your pages { #ideas }

Many start with one page per topic. A click shows a picture large.

::: screens
screen-home | Home: what you need every day | Home page with lights, music, weather and the power flow
screen-lights | Lights: by room, with Text tiles as headings and the scenes below | Lights page with headings for each room
screen-climate | Climate: heating, humidity and blinds of every room | Climate page with four rooms and two graphs
screen-house | House: door, alarm, washer, bins, vacuum and the door camera | House page with lock, alarm panel, appliances, vacuum and camera
screen-energy | Energy: power flow, graphs, today's bars and the appliances | Energy page with power flow, graphs and bars
screen-saver | The screensaver: a photo, the clock and a few tiles | Screensaver with a mountain at sunset
:::

## Good to know next { #next }

- [Screensaver](screensaver.md): a clock and pictures while nobody uses the panel.
- [Colors and rules](web-admin.md#colors-and-rules): tiles that change color by a value.
- [In Home Assistant](home-assistant.md): automations that open a camera or send a message to the panel.
- [Export](web-admin.md#import-export) your dashboard, so you have a backup.
