# HomeTiles on your Windows PC

No panel yet? The same HomeTiles runs in a window on your PC, connected to your own Home Assistant. Build your dashboard now and take it to a panel later. This version is a preview, not everything is tested yet.

[Download for Windows](https://github.com/GalusPeres/HomeTiles/releases/latest/download/HomeTiles-Windows.zip){ .ht-try }

You need Windows 10 or 11 (64 bit) and the [HomeTiles Bridge](bridge.md) in Home Assistant.

## Start it { #start }

1. Unpack the ZIP file into a folder of your choice. Nothing gets installed.
2. Start **HomeTiles.exe** and choose the screen size, best the one of the panel you want.
3. If Windows shows **Windows protected your PC**, select **More info > Run anyway**. The program is not signed.
4. If Windows asks for network access, allow it for private networks. Home Assistant and the Web Admin need it.

## Connect it { #connect }

The program behaves like a panel: follow the setup on its screen and add it in Home Assistant with the address it shows. The Web Admin is at the same address, on this PC also at [localhost](http://localhost).

The mouse is your finger. Click to tap, drag to swipe.

## Take it to a panel { #move }

Make an [export](web-admin.md#import-export) in the Web Admin and import it on the panel. A panel with the same screen size shows the dashboard exactly as you built it.

## Good to know { #good-to-know }

- **New version:** download the ZIP file again and replace the old folder. Your settings and dashboards stay, they are in `%LOCALAPPDATA%\HomeTiles`.
- **One size at a time:** every size is a panel of its own with its own settings.
- **Web Admin does not open:** another program may already use port 80 on this PC.
- **Not included:** sound, voice, the built-in camera and local hardware I/O.
