# HomeTiles without a panel

The same firmware code as on the panels, as a program for Windows, for the
browser (the live demo of the website) and for Linux (drawn directly on the
screen without a desktop: a virtual machine or a Raspberry Pi).

HomeTiles itself is the folder above and is not changed here. This folder only
holds what stands between it and the PC:

| Folder | Content |
| --- | --- |
| `platform/include`, `platform/src` | ESP-IDF, FreeRTOS and Arduino calls on Linux, screen, touch and VNC |
| `platform/overlay` | the Linux panel in front of HomeTiles' own device selection |
| `platform/replaced.txt` | the HomeTiles files this port replaces; every other file follows by itself |
| `platform/windows`, `platform/desktop` | the Windows program: its window, and Windows behind the POSIX names the rest uses |
| `platform/web`, `web` | the browser build: its page and a demo home in place of Home Assistant |
| `demo` | the demo's dashboards, one per screen size (`tools/demo-data.mjs`) |
| `third_party` | parts of arduino-esp32 4.0.0 (LGPL 2.1) and http_parser (MIT) |
| `image` | the bootable disk: Alpine Linux, its drivers and HomeTiles |
| `docker`, `tools`, `tests` | build environment, scripts and checks |

GitHub builds the live demo and the Windows program with every release
(`.github/workflows/firmware.yml`, jobs `pc` and `pc-package`); a manual run
with `pc` as the board builds only these two. A line that a build changes in a
copy of a HomeTiles file (`CMakeLists.txt`) stops the build when it is gone;
`tools/tests/build/test-pc-builds.mjs` tells earlier.

## Build and run

Docker is the only requirement; every command works from Git Bash, in this
folder. The first one fetches LVGL, ArduinoJson and the libraries' archives.
`HOMETILES_TEST_BUILD=ON` names a build after the test build
(`firmware_version.h`) instead of the last release.

```bash
bash tools/fetch-deps.sh
docker build -t hometiles-linux-build -f docker/Dockerfile.build docker
docker build -t hometiles-linux-image -f docker/Dockerfile.image docker
bash tools/in-docker.sh bash tools/build.sh 1280 800
bash tools/run.sh 1280 800
```

The panel then shows at `http://localhost:6080/vnc_lite.html?host=localhost&port=5900&scale=true`,
its Web Admin at `http://localhost:8088`. Both are open to this computer only.

## Browser

```bash
bash tools/in-docker-web.sh env HOMETILES_TEST_BUILD=ON bash tools/build-web.sh 1280 800   # one size
node ../website/demo.mjs pack ../build/demo/hometiles-demo.tar.gz                           # all seven, in one file
node ../website/demo.mjs add ../site ../build/demo/hometiles-demo.tar.gz                    # onto a built website
```

The demo's dashboards are made by `tools/demo-dashboards.mjs`, imported by a
panel that runs in `web/seed.html` (`tools/serve-web.mjs`) and kept with
`node tools/demo-data.mjs save`.

## Windows

A panel on the PC, for everyone without one: the same HomeTiles in a window,
with its Web Admin on the PC's address, paired with Home Assistant like a
board. The mouse (or a touch screen) is the finger.

```bash
bash tools/in-docker-windows.sh bash tools/build-windows.sh 1280 800   # one size; the first run builds SDL3, mbedTLS, libjpeg-turbo
bash tools/in-docker-windows.sh bash tools/package-windows.sh          # all seven sizes: build/windows/HomeTiles-Windows-<version>.zip
bash tests/windows_time_test.sh                                       # time zones against zoneinfo, on this PC
```

`HomeTiles.exe` asks for the screen size and starts
`formats/hometiles-<size>.exe`; each size keeps its own settings in
`%LOCALAPPDATA%\HomeTiles\<size>` (`HOMETILES_DATA` names another folder), with
`hometiles.log` and the microSD card `sd` in it. `HOMETILES_CONSOLE=1` shows
the log in a console. One program per size runs at a time; a second start
brings its window up. With the upright layout the window stands upright.

How Windows is made to look like the rest (`platform/windows`): sockets are
file numbers over Winsock (`sockets_posix.cpp`, `sockets_win.cpp`), so
`close()`, `read()`, `select()` and `poll()` work as on Linux; time zones are
the POSIX rules HomeTiles sets, read by the port itself (`tz_win.cpp`), since
Windows' own library takes only their first part; `rename()` replaces like on
Linux; folders list with `d_type` and without `.`/`..`; files are binary.

## Virtual machine

```bash
docker run --rm -v "$(pwd -W):/work" hometiles-linux-image bash image/build-image.sh vm 1280x800
docker run --rm -v "$(pwd -W):/work" hometiles-linux-image python3 image/boot-test.py \
  build/image/hometiles-linux-vm.qcow2 build/image/test qxl
```

The first command writes `build/image/hometiles-linux-vm.qcow2`, a
UEFI disk that starts HomeTiles by itself; the second boots it in an emulated
PC, taps the screen and saves pictures. Settings live in
`/var/lib/hometiles` on that disk.

The same builder makes an SD card for the 64-bit Raspberry Pis (`rpi` instead
of `vm`, from programs built with `tools/build.sh <width> <height> arm64`), and `rpi0`
one for the first 32-bit ones (Zero, Zero W, 1; `armhf` instead of `arm64`).
Named after the kind, every size of the boards goes on the card:
`1280x800 1280x720 1024x600 800x480 720x720 480x800 480x480`. The largest that
fits the screen runs, in its middle when the screen is larger; `size=` in
`hometiles.txt` picks one by hand. Its first
partition opens on any computer: `wifi.txt`, `report.txt` (written after every
start) and the folder `update`: a program copied there under its size, for
example `1280x800`, replaces the one on the card at the next start.

HomeTiles' microSD card (screensaver pictures, pixel animations, the Web
Admin's file manager) is the folder `sd` in the data folder. On a Raspberry Pi
the first start makes a FAT partition `HOMETILES` from the rest of the card
(`image/rootfs/etc/init.d/hometiles-sd`) and uses that instead: a PC shows it
beside the boot partition, so pictures can be copied onto it there.
`report.txt` tells whether it is mounted.

There is no remote login. The second console (Ctrl+Alt+F2) takes `root` without
a password, for whoever can reach the machine's own screen.

## What the hardware does

- The display hardware of every Raspberry Pi reads the RGB565 picture as it is,
  places it on the screen and dims it (`platform/src/output_drm.cpp`). Other
  graphics cards that cannot get a converted copy. `tests/direct_screen_test.sh`
  reads the result back from the kernel's virtual screen.
- Camera frames and pictures are decoded by the processor. The way through the
  video block of the Pi Zero to 4 is there (`platform/src/jpeg_hardware.cpp`,
  `tests/video_block_test.sh`) but off: on a Zero W it gave no answer and held
  up the interface for 12 seconds.
- Tiles, text and corners are drawn by the processor, like on the panels.
  LVGL's OpenGL path draws them with the processor too before it uploads them,
  and HomeTiles' own corner drawing is off as soon as it is enabled.

## Settings

| Variable | Meaning |
| --- | --- |
| `HOMETILES_DATA` | folder for settings and files, default `./data` |
| `HOMETILES_SD` | folder that is the microSD card, default `sd` in the data folder |
| `HOMETILES_DISPLAY` | `drm` (screen), `vnc`, or unset: the screen when there is one |
| `HOMETILES_DRM_PLAIN` | `1`: convert and copy the picture instead of leaving it to the display hardware |
| `HOMETILES_JPEG_HARDWARE` | `1`: try the Raspberry Pi's video block for pictures, see below |
| `HOMETILES_DRM_CARD` | graphics card, default the first one with a connected screen |
| `HOMETILES_VNC_PORT`, `HOMETILES_VNC_LISTEN` | default `5900` on `127.0.0.1`; VNC has no password |

## Not there yet

- Announcing the panel on the network (mDNS); it is paired by its address.
- Sound, microphone, local camera, GPIO.
- The upright layout on a landscape screen.
- Choosing the Wi-Fi on the screen; a Raspberry Pi takes it from `wifi.txt` on the card.
- Installing a new version by itself: the Windows program opens the download page.
