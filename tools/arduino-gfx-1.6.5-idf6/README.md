# GFX Library for Arduino 1.6.5 on ESP-IDF 6

HomeTiles pins GFX Library for Arduino 1.6.5 (eight profiles include
`Arduino_GFX_Library.h`). Four of its bus files do not compile with
arduino-esp32 4.0.0 (ESP-IDF 6.1), and arduino-cli compiles every file of a
library a sketch includes:

| File | ESP-IDF 6 change |
| --- | --- |
| `Arduino_ESP32DSIPanel.cpp` | `pixel_format` became `in_color_format`/`out_color_format`, `flags.use_dma2d` is gone |
| `Arduino_ESP32RGBPanel.cpp` | `bits_per_pixel` and `*_trans_align` became `in_color_format` and `dma_burst_size`, pins are `gpio_num_t` |
| `Arduino_ESP32LCD8.cpp` | pins are `gpio_num_t` |
| `Arduino_ESP32SPI.cpp`, `.h` | `PERIPH_SPI2_MODULE`/`PERIPH_GPSPI2_MODULE` are gone; the bus clock is enabled through `hal/spi_ll.h` |

`src/databus/` holds these five files as 1.6.5 published them plus exactly the
ESP-IDF 6 changes of upstream's `main` branch
(<https://github.com/moononournation/Arduino_GFX>: `ac666154`, `a78b3757`,
`6e1f3dbd`, `01bf0a7c`); every change sits behind a version check, so the
arduino-esp32 3.x path is the stock code. `license.txt` is the library's
license.

HomeTiles creates its RGB and MIPI-DSI panels itself and hands the library a
null panel, so none of the four classes runs on a HomeTiles device: the files
only have to compile.

Why not a newer release: v1.7.0 has the RGB, LCD8 and SPI changes, but its
MIPI-DSI panel leaves the colour format unset on ESP-IDF 6 (fixed after the
release, `01bf0a7c`), and it changes the display classes the panels were
validated with. Drop this folder when HomeTiles moves to a release that
compiles on ESP-IDF 6.

## How it is applied

`tools/arduino-gfx-idf6.mjs` replaces a file only when it is the stock 1.6.5
file (SHA-256 in the script) and leaves a file that already holds the fix
untouched.

- Local build (`tools/build-firmware-local.ps1`): copies the sketchbook's
  1.6.5 into `Documents\Arduino\gfx-1.6.5-idf6\GFX_Library_for_Arduino` once,
  applies the files there and passes that folder with `--library`, like LVGL
  9.6 and the Tab5 libraries. The sketchbook copy stays stock.
- Firmware workflow: applies the files in place after the pinned
  `lib install`.

## Verified

2026-12-14: all 99 library sources compile with the expanded arduino-esp32
4.0.0 recipes of ESP32-P4 (before v3 and v3), M5Stack Tab5 and ESP32-S3; the
stock 1.6.5 fails in three files on each of them.
