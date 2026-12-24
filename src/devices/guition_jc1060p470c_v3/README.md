# Guition JC1060P470C V3

This experimental target is for the 7-inch 1024x600 Guition JC1060P470C V3
with ESP32-P4 production silicon (v3.1-v3.99). It uses the V2 panel wiring,
timing and JD9165 initialization sequence with the post-v3 firmware build.

Two things differ from the V2 since v0.9.12b50 because of issue #201 (pale
picture after standby, an older picture showing through; not confirmed yet):
the pixel clock is 48 MHz, which the chip divides evenly from 240 MHz, instead
of the vendor's 52 MHz (`vendor/displays_config.h`), and standby only turns the
backlight off.

The profile, panel driver, vendor panel/touch code and camera board support
live in this directory, independent from the V2 implementation.
Do not flash the V1 or V2 image to this board: the V3 build selects the
ESP32-P4 v3.1-v3.99 silicon range and its own firmware identity.

Display, touch and local OV02C10 camera operation are confirmed on V3 hardware
by the contributor. The V3 camera driver has its own OV02C10 board
configuration and panel PHY-supply handling. SD access uses the JC1060P470C
SDMMC slot 0 wiring contract (GPIO39-44, LDO VO4 and active-low GPIO45 power
switch); a contributor confirms SD-card operation on V3 hardware. Expansion
GPIOs and audio (ES8311, NS4150) are the V2's, taken over for parity with the
same board; they are not yet tested on a V3 unit.

Hardware references:

- [Upstream V3 device definition](https://github.com/jtenniswood/espcontrol/tree/main/devices/guition-esp32-p4-jc1060p470-v3)
