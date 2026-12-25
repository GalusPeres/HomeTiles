# Screensaver

A clock, a few tiles and your pictures, while nobody uses the panel. You build it in the Web Admin on the tab **Screensaver**.

::: screen
screen-saver | A photo, the clock and a few tiles | Screensaver with a mountain at sunset, the time, sensor tiles and two lights
:::

<a id="open-it-manually-or-automatically"></a>

## Start and end it { #start }

- **By itself:** set a time under **Settings > Display** on the panel. **Never** switches it off.
- **By hand:** swipe up from the bottom edge on Home, or tap a **Clock** tile.
- **From Home Assistant:** with the **Screensaver** switch or the **View** select of the [panel's device](home-assistant.md#entities).

A tap on a free place or a swipe down ends it. It has a brightness of its own, also under **Settings > Display**.

<a id="configure-the-slideshow"></a>

<a id="add-tiles"></a><a id="position-the-clock"></a>

## Set it up { #editor }

::: admin
admin-saver | The editor works like the one for the dashboard | Screensaver tab of the Web Admin with the picture, the clock and the tiles
:::

- **Background:** click it to choose the pictures. You can use [your own photos](#photos) or [a picture from Home Assistant](#picture-from-home-assistant). Without either it is black.
- **Clock:** drag it anywhere. Click it for format, size, alignment and shadow.
- **Tiles:** place them in the two rows at the bottom, upright in three. Sensor, Binary Sensor, Energy, Switch, Button, Number, Select, Date/Time and Media work here, with their popups.
- **Global:** dark or light, and how much the tiles let the picture through.

Every change is saved at once. Clock and tiles move by a few pixels now and then, so nothing burns in.

<a id="prepare-the-microsd-card"></a>

## Your own photos { #photos }

1. Format a microSD card as FAT32 or exFAT and put it into the panel.
2. Create a folder `images` on it, and copy your JPEGs there. You can also upload them in the [file manager](web-admin.md#file-manager) of the Web Admin.
3. In the Web Admin, open **Screensaver**, click the background and switch on **Use images**.

For each picture you can set whether it shows, its order, **Zoom** and which part you see (**Focus X**, **Focus Y**). **Duration** counts for all, **Shuffle** mixes them.

<a id="image-requirements"></a><a id="reliable-export-recipe"></a>

**A picture stays black?** Export it again like this:

- a normal ("baseline") JPEG, not a progressive one
- RGB colors, not CMYK
- the size of your [panel](panels.md), at most 1920 pixels on the longer side
- quality 80 to 90, less than 8 MB

The Waveshare S3 LCD-4 Rev 4.0 and S3 LCD-4B cannot read pictures from a card. Use a picture from Home Assistant there.

## A picture from Home Assistant { #picture-from-home-assistant }

The background can also be an `image` or `camera` entity: a webcam of the mountains, a map, a picture frame app. It needs no card, but a [paired](bridge.md#pair-a-panel) panel.

1. Without a Web Admin password, release the entity in the [Bridge options](bridge.md#entities) under **Images (screensaver)**.
2. In the Web Admin, open **Screensaver** and click the background.
3. Set **Type** to **Picture from Home Assistant** and choose the entity.

Two more fields belong to it:

- **Scaling:** **Fill** covers the whole screen, **Fit** shows the whole picture, **Original** keeps its size.
- **Refresh:** how often a camera sends a new picture, every 3 to 60 seconds. An `image` entity sends one whenever it changes.

<a id="backup-and-restore"></a>

The [export](web-admin.md#import-export) contains the screensaver, but not the pictures on the card.
