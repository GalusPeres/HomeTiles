# AVATTO HA-XS01

HomeTiles target for the AVATTO HA-XS01 4-inch 86-box wall panel
(ESP32-P4, 720x720, community profile).

- ESP32-P4 revision v3.1 or newer; the reviewed unit is v3.2 (the installer
  profile accepts silicon revisions 301..399). 32 MB flash, partition scheme
  `app13M_data7M_32MB`.
- 4.0" 720x720 FL7703-720 panel (ST7703-compatible, AVATTO init table) on
  2-lane MIPI-DSI at 600 Mbps/lane, 38 MHz pixel clock, RGB565. Horizontal
  timing 60/120/106, vertical timing 4/20/20, reset GPIO27. MIPI PHY LDO3
  at 2.5 V, panel LDO4 at 3.3 V.
- CHSC5448 capacitive touch controller at I2C 0x2E on the shared bus
  (SDA GPIO7, SCL GPIO8, 400 kHz), reset GPIO23 active low, polled at 50 Hz;
  the controller has no interrupt line.
- Backlight: LEDC PWM on GPIO26 at 100 Hz (10-bit) with enable GPIO33
  (active high). The panel's backlight driver is active low, so the PWM
  output is inverted; the full 1..255 range stays visible.
- Audio: ES8311 speaker codec at I2C 0x18 and ES7210 microphone ADC at
  I2C 0x40 on the shared bus; I2S MCLK GPIO13, BCLK GPIO12, LRCLK GPIO10,
  codec DOUT GPIO9, ADC DIN GPIO11; power amplifier enable GPIO53 active
  high (`speaker_board.h`).
- Local I/O: two onboard relays on GPIO32 and GPIO46 (active high), offered
  as on-board switch outputs in the hardware I/O settings
  (`hardware_io_profile.h`).
- No microSD slot, camera, battery, Ethernet or USB host network. All
  storage is LittleFS.

## Sources

- AVATTO's X01 GPIO table and board pinout (display, touch, backlight,
  audio, relays and power rails).
- The community ESPHome YAML for the HA-XS01
  (`bbs.hassbian.com/thread-33742-1-1.html`, `ha-xs01-control-panel-cn.yaml`):
  FL7703-720 init command table, LDO channels and the CHSC5448 register
  protocol.
- The stock firmware boot log (`update_interval: 0.020s` for the touch
  controller, the CHSC signature probe) and measurements on the reviewed
  v3.2 unit.

## Vendor code

- `vendor/displays_config.h`: FL7703-720 timing and init command table from
  the community ESPHome YAML and the X01 GPIO table.
- `vendor/chsc5448.*`: polled CHSC5448 touch driver. The register protocol
  follows Zephyr's `drivers/input/input_chsc5x.c` (Apache-2.0,
  `vendor/LICENSE-APACHE-2.0.txt`); the driver is adapted to the HomeTiles
  device interface and adds retry, hold and debounce handling for the
  intermittent NACKs and torn frames seen on this board.
- `vendor/i2c.*`: I2C master bus helper for the shared SDA7/SCL8 bus.

## Validation

Exercised on the contributor's v3.2 unit: display bring-up (FL7703-720),
touch (CHSC5448), backlight, Wi-Fi, Web Admin, OTA flashing and the page
slide self-test. Audio and local relays follow the X01 pinout and still need
hardware confirmation. Maintainer validation is pending.
