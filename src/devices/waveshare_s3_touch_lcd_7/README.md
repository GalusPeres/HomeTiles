# Waveshare ESP32-S3-Touch-LCD-7

This profile is for the exact **ESP32-S3-Touch-LCD-7** board: an ESP32-S3
N16R8 (16 MB flash, 8 MB octal PSRAM), a 7-inch 800x480 RGB panel using
16 parallel RGB565 data lines (ST7262 timing controller), a GT911
capacitive touch controller and a CH422G I/O expander.

## Profile and build

- Profile and release key: `waveshare_s3_touch_lcd_7`
- Device define: `DEVICE_WAVESHARE_S3_TOUCH_LCD_7`
- ESP32-S3, 16 MB flash, 8 MB octal PSRAM, custom `partitions.csv`
- Build profile in `sketch.yaml`: `waveshare_s3_touch_lcd_7`
- The RGB panel and GT911 touch are driven directly through ESP-IDF/Arduino
  (`esp_lcd_new_rgb_panel`, `Wire`); no display-panel library is required.
- Internal LittleFS only; the microSD slot is not implemented

## Board wiring

- Shared I2C bus: SDA GPIO8, SCL GPIO9
- CH422G outputs (register-less, WR_SET `0x24`, WR_IO `0x38`):
  TP_RST EXIO1, LCD_BL EXIO2, LCD_RST EXIO3, SD_CS EXIO4, USB_SEL EXIO5
- GT911 at `0x5D` (`0x14` alternate), INT GPIO4. The reset line is
  CH422G EXIO1; the address is latched from INT during the reset pulse.
- RGB: PCLK GPIO7, DE GPIO5, HSYNC GPIO46, VSYNC GPIO3, data
  GPIO14, 38, 18, 17, 10, 39, 0, 45, 48, 47, 21, 1, 2, 42, 41, 40

## Display configuration

Pins and polarity come from Waveshare's board configuration and the working
ESP-IDF LVGL demo for this panel, the clock and the blanking do not:

- 14 MHz PCLK, HSYNC 4/8/8, VSYNC 4/16/16 (33.1 Hz), RGB565 through 16 data
  lines, as on the BTT Panda Touch. Waveshare's demo runs 16 MHz and VSYNC
  4/8/8 with a 64 KB data cache, 64-byte cache lines and the code in PSRAM,
  which the prebuilt Arduino libraries do not have: in v0.9.11b6 the bounce
  buffers were refilled too late while the camera or a page change kept the
  PSRAM busy, and frames showed up some lines too low.
  - Other projects run this board at 14 MHz (OWLOS Flight Radar, yamBMS) and
    report the same jumps at 16 MHz (Tessera Deck, esp32_flight_radar #22).
  - VSYNC 4/16/16 is ESPHome's model of this board; a Tessera user reported a
    stable picture with it on a Rev 1.1 board (their issue #22).
  - Do not go below 14 MHz: Tessera saw the same controller (ST7262, 4.3-inch
    board) lose its lock at a line rate of 15 kHz. This is 17.1 kHz.
- Test builds print how long the last refill of a frame took and how late the
  panel's interrupt came (`[Display/S3] Refill took ...`).
- The panel latches data on the rising PCLK edge, so the peripheral
  launches data on the falling edge (`pclk_active_neg`). The library
  default launches on the rising edge and leaves no setup time.
- 20-line bounce buffer (two of them, 64 KB of internal RAM). It is refilled
  from PSRAM in the GDMA EOF interrupt, so the larger buffer absorbs
  Wi-Fi/LVGL stalls.
- Display lifecycle of the proven ESP32-S3 RGB profiles (Guition
  ESP32-4848S040, Waveshare S3 4/4B; the class is taken from the 4B profile):
  two framebuffers in PSRAM, normal updates drawn into the visible one, a
  full-screen change drawn into the hidden one and switched at the frame
  boundary. A flash write is hidden behind a dark backlight; the picture is
  moved to framebuffer 0 first and the driver is restarted once afterwards.
- The VSYNC interrupt stays enabled, unlike on those profiles. With a bounce
  buffer the driver keeps its place in the frame in software, and one lost
  or late EOF interrupt leaves the picture offset and wrapped; the driver's
  restart in the VSYNC interrupt is the only code that puts it back. The
  reference profiles scan the framebuffer directly and have no such state.
- LittleFS is mounted and the first Wi-Fi PHY calibration is written before
  the RGB stream starts.
- The profile belongs to `DEVICE_ESP32_S3_RGB_480` and so shares the S3
  memory, storage, OTA and screensaver handling of the other S3 boards.
- The contributor's port on arduino-esp32 3.3.7 kept the VSYNC interrupt
  enabled with a rebuilt driver object and one framebuffer; masking the
  interrupt left the picture wrapped there, and it did so again in the test
  build b854 with this lifecycle.

## Hardware validation and limitations

Display output and GT911 detection (`0x5D`) were verified by the contributor
on 2026-11-07, and the picture on 2026-12-14, both on arduino-esp32 3.3.7
with one framebuffer and the rebuilt driver object. On arduino-esp32 4.0.0
the contributor ran v0.9.11b6 with the camera and page changes: the picture
no longer stays offset, but single frames sat too low while the panel was
busy. The slower clock and longer blanking answer that and are compiled only.
Cold boots, Wi-Fi start/stop, flash writes, rotation, free internal RAM and
PSRAM at 800x480 still need the board (the boot log shows the last two).

The backlight is a hard on/off through CH422G EXIO2: brightness 0, sleep and
a flash write switch it off, everything else on; there is no dimming.
Software rotation is implemented in the flush path (landscape 0/180, upright
via the 90/270 turns). The camera and the microSD slot are not implemented.
The profile stays `publish: false` in `tools/device-profiles.json` with
`candidate: true`: CI builds it as the test artifact
`candidate-waveshare_s3_touch_lcd_7`, and it has no installer entry or
release image until the board is validated.

## Primary hardware references

- [Waveshare product page](https://www.waveshare.com/esp32-s3-touch-lcd-7.htm)
- [Waveshare documentation](https://docs.waveshare.net/ESP32-S3-Touch-LCD-7)
- [Official board examples and board configuration](https://github.com/waveshareteam/ESP32-S3-Touch-LCD-7)
