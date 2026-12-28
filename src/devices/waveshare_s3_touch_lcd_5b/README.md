# Waveshare ESP32-S3-Touch-LCD-5B

Device profile for the **Waveshare ESP32-S3-Touch-LCD-5B** (5-inch 1024x600
RGB capacitive touch display based on the ESP32-S3).

> **Hardware distinction:** this is not the 800x480 ESP32-S3-Touch-LCD-5 and
> not the 1024x600 ESP32-S3-Touch-LCD-7B, which uses a CH32V003 helper MCU.

## Hardware facts

* ESP32-S3 (QFN56, silicon v0.2), 16 MB flash, 8 MB octal PSRAM
* 1024x600 RGB-565 panel, pins and CH422G wiring as on the
  `waveshare_s3_touch_lcd_7`
* Timings of ESPHome's `WAVESHARE-5-1024X600` model: 16 MHz PCLK,
  `HPW=30, HBP=145, HFP=170`, `VPW=2, VBP=23, VFP=12`
* 15-line bounce buffers (about 60 KB of internal RAM)
* GT911 touch on I2C0 (`SDA=GPIO8`, `SCL=GPIO9`)
* Backlight: on/off through CH422G `EXIO2`, no dimming
* microSD is not supported

The driver is a copy of `waveshare_s3_touch_lcd_7` with the panel size, the
timings and the tile grid (6x4, as on the other 1024x600 boards) changed.

In `src/video/camera_stream.cpp` this board holds two popup frames instead of
three: with three, about 70 KB of PSRAM were left and the 256 KB JPEG input
buffer could not be allocated (`input-memory-failed`). Opened from a full
page, free PSRAM is also fragmented, so the JPEG input buffer is 128 KB here
instead of 256 KB.

## Verification status

### Compile verification (firmware v0.9.13, 2026-12-28)

Built on macOS with arduino-cli 1.6.1 and arduino-esp32 4.0.0, with the
patches and flags of `.github/workflows/firmware.yml`. Not built by CI yet.

* `HomeTiles.ino.bin`: 5337072 bytes, SHA256
  `fa84c01e8c7522becea845af18f861a5e3102dff4213886421e484aea744b889`

### On the board (USB flash of the app image, Bridge v0.9.13)

Checked:

* Boots; web admin reports this board; pages and tiles of the previous
  firmware are kept; Wi-Fi and the Bridge link connect
* Touch: tapping tiles and closing a popup (owner)
* Views switched from Home Assistant; display standby on and off (by entity
  state, not watched)
* Camera popup (552x310): 3.4 to 3.9 frames per second shown, also through a
  60 s doorbell automation; about 1.1 MB PSRAM free again after repeated
  opening and closing; no crash log entry

Not checked with this build:

* Full screen camera, upright layouts, page slides
* Update through the web admin, factory image / web installer
* microSD (not supported)
