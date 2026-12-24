# Guition JC1060F570C profile

This profile is for the Guition JC1060F570C_I_W_Y: an ESP32-S31-WROOM-1
module (rev v0.0, dual-core RISC-V, native Wi-Fi 6 / BT 5.4 / 802.15.4,
16 MB flash, 16 MB octal PSRAM) with a 7-inch 1024 x 600 16-bit parallel RGB
panel, GT911 touch and a 4-bit microSD slot.

It is not a JC1060P470C variant: the P470C boards use an ESP32-P4 with a
MIPI-DSI panel and ESP-Hosted Wi-Fi, so no code is shared with
`guition_jc1060p470c*`. Only the 1024 x 600 layout values are the same.

## Toolchain

The ESP32-S31 is only supported from arduino-esp32 `4.0.0` (ESP-IDF 6.1,
mbedTLS 4). HomeTiles builds every profile with that core, so this one is a
normal release profile: the firmware workflow and
`tools/build-firmware-local.ps1 -Profile guition_jc1060f570c` build it like
the others. The S31 has native Wi-Fi, so none of the ESP-Hosted, P4 cache-safe
or TensorFlow Lite Micro steps of the P4 profiles apply.

arduino-esp32 4.0.0 offers no flash size menu for the ESP32-S31 and assumes
4 MB; both build paths pass `build.flash_size=16MB` for this profile so the
HomeTiles partition table fits.

## Hardware facts

All pins and timings come from the vendor's board-manager configuration
(`gen_board_device_config.c` / `gen_board_periph_config.c`) in the
JC1060F570 ESP-IDF 6.1 factory demo and its Arduino LVGL demos.

- Panel: generic RGB, 16-bit RGB565, 34 MHz PCLK, HSYNC 44 (pw 24 / bp 160 /
  fp 136), VSYNC 45 (pw 1 / bp 23 / fp 11), DE 43, PCLK 40 sampled on the
  falling edge, data 36, 37, 38, 39, 46, 7, 35, 48, 49, 50, 51, 4, 5, 0, 1, 6.
  No init sequence and no reset pin.
- Backlight: GPIO 52, LEDC 20 kHz, 10-bit, active-high.
- Touch: GT911 on SDA 2 / SCL 3 (board I2C bus), no reset or interrupt pin;
  0x5D first, 0x14 fallback, 400 kHz with a 100 kHz fallback.
- microSD: SDMMC slot 0, 4-bit, CLK 24, CMD 25, D0-D3 20-23, no on-chip LDO.
- Audio (not exposed): I2S BCLK 54, WS 47, DOUT 56, DIN 16, amplifier
  enable GPIO 42, codec on the same I2C bus.

## Driver

`device_guition_jc1060f570c.cpp` drives the panel directly through
`esp_lcd_new_rgb_panel` with one PSRAM framebuffer; LVGL's partial bands are
copied in with `esp_lcd_panel_draw_bitmap`. Rotation is 0 or 180 degrees
(`FlipOnly`, like the other 1024 x 600 profiles); 180 degrees turns each
band straight into the framebuffer. The CPU stays at the SDK default 240 MHz
(the chip reports a 300 MHz rating) until a higher step is validated with
the RGB scanout. LVGL gets a 4 MB pool with 1.5 MB of it for its image cache
(at most 774 KB were in use on an owner's panel), which leaves about 8.5 MB of
PSRAM free after boot for page caches, camera streams and pictures.

Pages that follow the finger (`rgb_page_slide.h`, off until switched on in
Settings > Display) take a second picture of 1.2 MB and 38 KB of internal RAM.
The panel's DMA (AXI GDMA) gets lists of its own that put every row together
from both pictures; the driver keeps its one framebuffer, which gets the new
page once the panel reads nothing of it any more. The slide's clock is the
VSYNC interrupt: ESP-IDF 6.1 reports the end of a transfer on this chip only
after something was drawn.

Camera streams are decoded by the JPEG hardware. LVGL draws the popup's
frames; the full screen is decoded straight into the framebuffer from a
picture's start on, 592 of the 600 rows (whole blocks of 16).

`tools/tests/devices/test-s31-picture.mjs` runs this driver code against a
model of the panel's DMA and looks at every picture.

## Validation

Tested on one JC1060F570C_I_W_Y (ESP32-S31 v0.0):

- Confirmed: boot to the setup screen, 16 MB PSRAM, LittleFS, panel colours
  and orientation, GT911 touch mapping.
- Confirmed by a second owner with v0.9.12b47 (discussion #193): Wi-Fi, the
  Bridge link, pages and a media tile with its cover while music plays. With
  v0.9.12b48: camera streams, their full screen and pages that follow the
  finger (13 pictures in 291 ms, none late).
- Pending: pictures on camera tiles and in the screensaver, microSD with a card
  inserted, OTA, sleep/wake, 180-degree rotation, long-run stability.
