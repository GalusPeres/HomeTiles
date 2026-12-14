# S3 RGB bounce-buffer resync (Arduino ESP32 3.3.7)

## Problem

Arduino-ESP32 3.3.7 ships ESP-IDF 5.5.2 with the non-default
`CONFIG_LCD_RGB_RESTART_IN_VSYNC=y` in the precompiled `esp32s3-libs`. In
bounce-buffer mode that path restarts the GDMA channel on every VSYNC, while
only the `=n` branch resets `bb_eof_count`. A DMA EOF interrupt is lost
whenever the flash cache is disabled for longer than one bounce-buffer period,
for example during `esp_wifi_start()` PHY calibration on the core that owns
the LCD interrupt, NVS writes or LittleFS writes. The software bounce-buffer
index then stays out of phase for the rest of the session. On the 800x480
Waveshare ESP32-S3-Touch-LCD-7 the picture wraps vertically by whole bounce
buffers: eight 20-line buffers (the upper third) were seen at the bottom after
a cold boot.

A single lost EOF also leaves `bounce_pos_px` one bounce buffer behind. The
stock restart path only resets it when it is more than two bounce buffers
behind, so even after the index is reset the picture creeps by one bounce
buffer per flash write (the Web Admin symptom: the image shifted a little
more after every save).

The every-VSYNC restart is also not what the Waveshare vendor example uses,
and ESP-IDF's default for this option is `n`. An earlier bring-up on this
board blamed the GT911 unresponsiveness on the always-on restart; the failure
was later traced to the touch rotation mismatch instead (the profile's
software rotation and touch mapping), not the VSYNC interrupt itself.

## Fix

Rebuild `components/esp_lcd/rgb/esp_lcd_panel_rgb.c` from the stock ESP-IDF
source with `CONFIG_LCD_RGB_RESTART_IN_VSYNC=0`, the ESP-IDF and vendor
default. The VSYNC ISR then uses the driver's built-in recovery:

- `lcd_rgb_panel_try_restart_transmission()` checks `flags.need_restart` and
  `panel->bb_eof_count < panel->expect_eof_count` on every VSYNC.
- A lost DMA EOF makes `bb_eof_count` smaller than expected, so the next VSYNC
  restarts the channel and resets the index.
- The checked-in object also resets `bounce_pos_px = 0` on every restart. The
  stock `> 2 * bb_size` guard left a one-buffer lag that made the picture
  creep by one bounce buffer per flash write.
- Without a lost EOF nothing is restarted, so the continuous restart load of
  the `=y` path is gone.

The Waveshare 7-inch profile keeps the VSYNC interrupt enabled and relies on
this recovery: a lost DMA EOF after Wi-Fi PHY initialization or a flash write
costs one driver restart at the next VSYNC instead of leaving the picture
wrapped, and the profile's `storageWriteBegin()`/`storageWriteEnd()` hooks
are no-ops because there is no host-side one-shot to request. Masking the
interrupt (the earlier state) never repaired a lost EOF.

The upstream resync patch for the `=y` path (ESP-IDF issue #19070, upstream
commit `c0fb05b37e19`, IDFGH-18263) remains in this directory as a reference:
`idfgh-18263-resync-bounce-buffer-index.patch`. It is not applied to the
checked-in object; the stock `=n` source already has the index reset.

The checked-in object has one extra change in
`lcd_rgb_panel_try_restart_transmission()`: a restart sets
`panel->bounce_pos_px = 0` unconditionally. The stock code only resets it when
it is more than two bounce buffers behind; after a single lost EOF the
remaining one-buffer lag made the picture creep by one bounce buffer per Web
Admin/NVS/LittleFS write. The recovery restart now restores both the index
and the frame position.

## Source and build

- ESP-IDF `release/v5.5` commit `87912cd291d68f4319f13695718af6754879a83f`,
  the commit named in `esp32s3-libs/3.3.7/versions.txt` (lib-builder
  `8cabf2c`).
- Files: the stock `components/esp_lcd/rgb/esp_lcd_panel_rgb.c` with the
  bounce-position reset described above, plus the private
  `components/esp_lcd/priv_include/esp_lcd_common.h` and
  `components/esp_lcd/rgb/rgb_lcd_rotation_sw.h` from the same commit.
- A copy of `qio_opi/include/sdkconfig.h` with
  `CONFIG_LCD_RGB_RESTART_IN_VSYNC` set to `0` is placed in an include
  directory that is searched before the precompiled-lib includes.
- Toolchain `esp-x32` 2511 (`xtensa-esp32s3-elf-gcc` 14.2.0) with the
  `esp32s3-libs/3.3.7/flags/c_flags`, `flags/defines` and `flags/includes`
  response files and `-Os`:

```sh
xtensa-esp32s3-elf-gcc -I<modified sdkconfig dir> -MMD -c \
  @".../flags/c_flags" -Werror=return-type -Os \
  @".../flags/defines" -iprefix ".../esp32s3-libs/3.3.7/include/" \
  @".../flags/includes" -I".../esp32s3-libs/3.3.7/qio_opi/include" \
  -I<private headers> esp_lcd_panel_rgb.c -o esp_lcd_panel_rgb.c.obj
```

- The file uses only target, LCD and PM Kconfig macros that are identical in
  every S3 variant, so one object serves the shared `libesp_lcd.a`.
- The resulting `rgb_lcd_default_isr_handler` is 0x1c6 bytes and contains the
  `bb_eof_count < expect_eof_count` recovery path; the stock `=y` object is
  0x18e bytes and the patched `=y` object 0x1ae bytes.

SHA-256:

| Variant | Object | SHA-256 |
| --- | --- | --- |
| esp32s3-libs | esp_lcd_panel_rgb.c.obj | `ec7e56770a8040b4788c19b8366f3ba53f32e75c854dd5cc3ef583c9f9313dcb` |

## Application and verification

`tools/apply-s3-lcd-resync-local.sh` (Linux/macOS) and
`tools/apply-s3-lcd-resync-local.ps1` (Windows, called by
`tools/build-firmware-local.ps1`) inject the object into the installed
`esp32s3-libs/3.3.7/lib/libesp_lcd.a`, keep a stock backup and compare the
archive member byte for byte. `tools/build-firmware-local.sh` calls the same
apply script for S3 profiles. `.github/workflows/firmware.yml` runs the
injection for every S3 build before compiling.

The firmware must be compiled by FQBN, not with `arduino-cli compile
--profile`: the profile command reinstalls the platform and would replace the
patched archive (the same reason as for the ESP-Hosted and P4 patches).

## Hardware status

The object is injected into every S3 build. Profiles that mask the LCD VSYNC
interrupt themselves (Waveshare S3 4/4B) keep their explicit restart schedule.
Waveshare ESP32-S3-Touch-LCD-7 keeps the interrupt enabled: the `=n` ISR
restarts on demand after a lost EOF and resets index and frame position.
The vertical wrap, the GT911 touch and the software rotation must be
observed together on that board over repeated cold boots, Wi-Fi start/stop
and flash writes.
