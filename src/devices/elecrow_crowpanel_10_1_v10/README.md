# Elecrow CrowPanel Advanced 10.1 V1.0 profile

This profile is for board version V1.0 of the 1024x600 Elecrow CrowPanel
Advanced 10.1-inch ESP32-P4 HMI AI Display (issue #197). The version is printed
on the circuit board: "ESP32 P4-Advance HMI Display 10.1 V1.0". Boards from
V1.1 on use the `elecrow_crowpanel_10_1` profile.

The driver is a copy of the `elecrow_crowpanel_10_1` driver apart from its
names; `tools/tests/devices/test-elecrow-crowpanel-v10-profile.mjs` keeps the
two equal. The V1.0 differs only in the connection to its ESP32-C6 Wi-Fi
co-processor:

| | V1.0 | V1.1 and newer |
| --- | --- | --- |
| SDIO D0-D3 | 14/15/16/17 | 17/16/15/14 |
| SDIO bus | 1 data line, 40 MHz | 4 data lines, 40 MHz |

CLK 18, CMD 19 and the reset on GPIO32 are the same on both.

Sources, all from Elecrow's repository
`CrowPanel-Advanced-10.1inch-ESP32-P4-HMI-AI-Display-1024x600-IPS-Touch-Screen`:

- `Eagle_SCH&PCB/1.0` against `1.2`: on the ESP32-P4 only the four SDIO data
  lines and the socket of the wireless module (GPIO 9/10, 27/28, 53/54)
  differ. Display, touch, backlight, microSD, audio, microphone, camera and
  the UART1 header use the same pins.
- `example/V1.0/idf-code` (lesson 16 and 17, `sdkconfig`): slot 1, 1-bit bus,
  40 MHz, CMD 19, CLK 18, D0 14, D1 15 (the interrupt line of a 1-bit bus),
  reset GPIO32 active high.
- `readme.md`: V1.1 "adds support for 4-wire SDIO communication".
- `example/V1.0/Arduino_Code`: `board_config.h` (display timing, touch and
  backlight pins) is the same file as for V1.1.

Elecrow's ESPHome example for the V1.0 leaves ESPHome's 4-bit default in
place, so four lines may work as well. This profile takes the one line of
Elecrow's IDF projects.

The V1.0 has a pull-up on the interrupt line of the GT911 touch controller
that later versions leave out, so the chip may answer at the address 0x14
instead of 0x5D. The driver looks for both before every attempt.

The panel timing, audio, camera and local I/O notes in
`src/devices/elecrow_crowpanel_10_1/README.md` apply here too. The EK79007
driver in `vendor/ek79007` comes from Espressif's `esp_lcd_ek79007` component
and is distributed under the Apache License 2.0 in
`vendor/LICENSE-APACHE-2.0.txt`.

Everything on this board still needs hardware validation.
