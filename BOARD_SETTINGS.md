# Board Settings

This file documents the working Arduino IDE board settings for the device profiles used in this project.

Note:
- The remaining values should be set exactly as listed below.
- This repo now contains a shared sketch-root `partitions.csv`.
- Arduino ESP32 uses that file automatically for both boards during build.
- The shared layout keeps both OTA app slots below `16MB`.
- The normal ESP32-P4 profiles use the vendors' P4NRW32/pre-v3 modules and
  HomeTiles explicitly guards them to chip revisions 1–199. They are not
  generic all-revision P4 builds. Separate, experimental v3.1-or-newer
  profiles exist for the Waveshare 5-inch, 7B and 10.1 and the Guition
  JC8012P4A1 V3, documented below.

## M5Stacks Tab5

Used for:
- `src/devices/m5stacks_tab5`

Important:
- Leave `Partition Scheme` on the normal Tab5 default.
- The actual partition layout still comes from the shared repo `partitions.csv`.

Arduino IDE:
- Board: `M5Tab5`
- USB CDC On Boot: `Enabled`
- CPU Frequency: `360MHz`
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Frequency: `80MHz`
- Flash Mode: `QIO`
- Flash Size: `16MB (128Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `Default (2 x 6.5 MB app, 3.6 MB SPIFFS)`
- PSRAM: `Enabled`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `Hardware CDC and JTAG`

## Waveshare B4 / ESP32-P4-86-Panel-ETH-2RO

Used for:
- `src/devices/waveshare_4b`
- build profile `waveshare_b4` for ESP32-P4 before v3.0 (revisions 1–199)
- build profile `waveshare_b4_rev3` for ESP32-P4 v3.1 or newer (301–399)

Important:
- Newer units ship with ESP32-P4 v3.2 (#174): use `waveshare_b4_rev3` with
  `Chip Variant: v3.00 or newer`; the board's own DSI bring-up
  (`dsi_display.cpp`) then selects the default MIPI DSI PHY clock that v3
  silicon accepts. Check the revision with `esptool chip-id` first. The v3
  build is experimental and not yet hardware-tested.
- Both builds read the panel ID at start and drive either the ST7703 or the
  JD9365DA panel of newer units (#172, #173).
- The ESP32-P4-86-Panel-ETH-2RO uses this same firmware profile. Its native
  Ethernet connection is supported; its two onboard relays are not exposed by
  HomeTiles yet.
- Leave `Partition Scheme` on the normal 32MB B4 setting.
- The actual partition layout still comes from the shared repo `partitions.csv`.
- This avoids switching partition files between boards.

Arduino IDE:
- Board: `ESP32P4 Dev Module`
- USB CDC On Boot: `Disabled`
- CPU Frequency: `360MHz`
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Frequency: `80MHz`
- Flash Mode: `QIO`
- Flash Size: `32MB (256Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `32M Flash (13MB APP/6.75MB SPIFFS)`
- PSRAM: `Enabled`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `USB-OTG (TinyUSB)`
- Chip Variant: `Before v3.00` for `waveshare_b4`, or `v3.00 or newer` for
  `waveshare_b4_rev3`.

## Waveshare Touch LCD 4.3

Used for:
- `src/devices/waveshare_touch_lcd_4_3`
- build profile `waveshare_4_3` for ESP32-P4 before v3.0 (1–199)
- build profile `waveshare_4_3_rev3` for ESP32-P4 v3.1 or newer (301–399)

Important:
- This profile is only for the exact `ESP32-P4-WIFI6-Touch-LCD-4.3` product.
- The native panel is a `480x800` ST7701 MIPI-DSI display. HomeTiles renders
  it as an `800x480` landscape dashboard.
- The tested board reports ESP32-P4 revision v1.3 and uses the pre-v3
  revisions 1–199 firmware contract. Boards with ESP32-P4 v3.1 or newer
  (#135, v3.2) use `waveshare_4_3_rev3` with `Chip Variant: v3.00 or newer`;
  the same code then selects the default MIPI DSI PHY clock that v3 silicon
  accepts. Check the revision with `esptool chip-id` first. The v3 build is
  experimental and not yet hardware-tested.
- Touch uses GT911 on SDA GPIO7 and SCL GPIO8 without interrupt or reset pins.
- The active-low backlight is GPIO26 and the active-low panel reset is GPIO27.
- The microSD interface uses SDMMC slot 0 on GPIO39-44 and P4 LDO channel 4.
- Display, touch, Wi-Fi, Web Admin, tile persistence, MQTT, Home Assistant
  discovery and a live Weather tile have been confirmed on physical hardware.
  Complete microSD and OTA validation remains pending.
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.

Arduino IDE:
- Board: `ESP32P4 Dev Module`
- USB CDC On Boot: `Disabled`
- Chip Variant: `Before v3.00`
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Frequency: `80MHz`
- Flash Mode: `QIO`
- Flash Size: `32MB (256Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `32M Flash (13MB APP/6.75MB SPIFFS)`
- PSRAM: `Enabled`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `USB-OTG (TinyUSB)`

## Waveshare Touch LCD 5

Used for:
- `src/devices/waveshare_touch_lcd_5` (a board description for the shared
  driver in `src/devices/waveshare_touch_lcd_5/dsi_driver`)
- build profile `waveshare_5` for ESP32-P4 before v3.0 (revisions 1–199)
- build profile `waveshare_5_rev3` for ESP32-P4 v3.1 or newer (301–399)

Important:
- This profile is only for the exact `ESP32-P4-WIFI6-Touch-LCD-5`
  ([issue #76](https://github.com/GalusPeres/HomeTiles/issues/76)). It is
  built from Waveshare's BSP and documentation; no board has been tested yet.
- ESP32-P4 with `32MB` flash and `32MB` PSRAM. Waveshare ships units with
  rev1.x and rev3.x silicon: check the revision with `esptool chip-id` and
  pick the matching image. Revision v3.0 is unsupported by the pinned
  toolchain.
- The native panel is a `720x1280` HX8394 MIPI-DSI display (2 lanes at
  700 Mbps, 58 MHz DPI clock). HomeTiles renders it as a `1280x720`
  landscape dashboard like the Tab5 and the 7-inch, with the upright layout.
- The LCD reset is GPIO27 (active high); the backlight is GPIO26 with 5kHz,
  10-bit LEDC PWM.
- Touch uses GT911 on SDA GPIO7 and SCL GPIO8 without interrupt or reset pins.
- The microSD interface uses SDMMC slot 0 on GPIO39-44 and P4 LDO channel 4,
  mounted at 20MHz like the 8-inch.
- Voice: ES8311 (0x18) and ES7210 (0x40) with the amplifier enable on GPIO53.
- Camera: an optional OV5647 module on the MIPI-CSI connector (SCCB on SDA 7
  / SCL 8), off until enabled in the Web Admin.
- Hardware facts, sources and the open checks are in the
  [device README](src/devices/waveshare_touch_lcd_5/README.md).
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.

Arduino IDE:
- Board: `ESP32P4 Dev Module`
- USB CDC On Boot: `Disabled`
- Chip Variant: `Before v3.00` for `waveshare_5`, or `v3.00 or newer` for
  `waveshare_5_rev3`.
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Frequency: `80MHz`
- Flash Mode: `QIO`
- Flash Size: `32MB (256Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `32M Flash (13MB APP/6.75MB SPIFFS)`
- PSRAM: `Enabled`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `USB-OTG (TinyUSB)`

## Waveshare Touch LCD 7 / 8 / 10.1

Used for:
- `src/devices/waveshare_touch_lcd_7`
- `src/devices/waveshare_touch_lcd_8`
- `src/devices/waveshare_touch_lcd_10_1`
- build profiles `waveshare_7`, `waveshare_7_rev3`, `waveshare_8`,
  `waveshare_8_rev3`, `waveshare_10_1`, and `waveshare_10_1_rev3`

Important:
- The 8-inch profile is hardware-confirmed. The 7-inch and 10.1-inch profiles
  still need complete real-device validation in
  [issue #7](https://github.com/GalusPeres/HomeTiles/issues/7).
- The 7-inch model renders at `1280x720` and uses the Tab5 dashboard layout.
- The 8-inch and 10.1-inch models render at `1280x800` and share the same
  dashboard layout.
- Select the build profile matching the physical panel. The 7-inch panel uses
  ILI9881C; the 8-inch and 10.1-inch panels use JD9365 with model-specific
  initialization and timing.
- Leave `Partition Scheme` on the normal 32MB ESP32-P4 setting.
- The actual partition layout still comes from the shared repo `partitions.csv`.
- The `Chip Variant` must be set to `Before v3.00` for this hardware, except
  for boards with ESP32-P4 v3.1 or newer: use `waveshare_7_rev3`,
  `waveshare_8_rev3` (#140, v3.2) or `waveshare_10_1_rev3` with
  `v3.00 or newer`; the same code then selects the default MIPI DSI PHY clock
  that v3 silicon accepts. Check the revision with `esptool chip-id` first.
  The v3 builds are experimental; the 10.1 one is contributor-tested on v3.2,
  the 7-inch and 8-inch ones are not yet hardware-tested.

Arduino IDE:
- Board: `ESP32P4 Dev Module`
- USB CDC On Boot: `Disabled`
- Chip Variant: `Before v3.00`
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Frequency: `80MHz`
- Flash Mode: `QIO`
- Flash Size: `32MB (256Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `32M Flash (13MB APP/6.75MB SPIFFS)`
- PSRAM: `Enabled`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `USB-OTG (TinyUSB)`

## Waveshare Touch LCD 7B / 7B-C

Used for:
- `src/devices/waveshare_touch_lcd_7b`
- build profile `waveshare_7b` for P4NRW32/pre-v3 revisions 1–199
- build profile `waveshare_7b_rev3` for ESP32-P4 v3.1 or newer (301–399)

Important:
- This is the `1024x600` EK79007 7B/7B-C profile. It is not interchangeable
  with the older `1280x720` Waveshare Touch LCD 7-inch profile.
- The 7B-C uses the same display, touch, backlight, and SDMMC contract. Its
  optional camera is not exposed by HomeTiles.
- ESP32-P4 with `32MB` flash and `32MB` PSRAM.
- Touch uses SDA 7 and SCL 8. The panel reset is GPIO 33.
- The microSD interface uses SDMMC slot 0 on GPIO39-44 and P4 LDO channel 4.
- The browser installer shows two explicit device entries: **ESP32-P4 before
  v3.0 (revisions 1–199)** and **ESP32-P4 v3.1 or newer**. The selected entry
  determines the release asset. Revision detection rejects a mismatch before
  flashing; it does not change the selection automatically.
- The v3 entry is experimental and has not been validated on 7B hardware. It
  replaces the former exact-v3.1 image, which v3.2 boards could not use
  ([issue #41](https://github.com/GalusPeres/HomeTiles/issues/41)). A panel
  running that former image rejects the new one over OTA and needs one browser
  installer Update.
- HomeTiles browser, Web Admin, and OTA paths enforce the revision metadata.
  For an Arduino IDE build, use `esptool chip-id` first.
- Complete validation on both paths is still pending in
  [issue #7](https://github.com/GalusPeres/HomeTiles/issues/7).
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.

Arduino IDE:
- Board: `ESP32P4 Dev Module`
- USB CDC On Boot: `Disabled`
- Chip Variant: `Before v3.00` for `waveshare_7b`, or `v3.00 or newer` for
  `waveshare_7b_rev3`.
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Frequency: `80MHz`
- Flash Mode: `QIO`
- Flash Size: `32MB (256Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `32M Flash (13MB APP/6.75MB SPIFFS)`
- PSRAM: `Enabled`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `USB-OTG (TinyUSB)`

## Guition JC8012P4A1

Used for:
- `src/devices/guition_jc8012p4a1`

Important:
- The module has `16MB` flash and `32MB` PSRAM.
- The native panel is `800x1280`; HomeTiles renders `1280x800` and rotates it.
- Backlight is active-high on GPIO 23 using 20kHz, 10-bit LEDC PWM.
- Touch uses SDA 7, SCL 8 and reset 22. The target tries 400kHz first and the
  official Guition 100kHz setting as a compatibility fallback.
- The microSD slot uses native 4-bit SDMMC slot 0 (`CLK 43`, `CMD 44`,
  `D0-D3 39-42`) and P4 LDO channel 4.
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.
- Do not use `16M Flash (3MB APP/9.9MB FATFS)`: the application is larger
  than its 3MB app slot.
- The `Chip Variant` must be set to `Before v3.00` for the tested hardware.

Arduino IDE:
- Board: `ESP32P4 Dev Module`
- USB CDC On Boot: `Disabled`
- Chip Variant: `Before v3.00`
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Frequency: `80MHz`
- Flash Mode: `QIO`
- Flash Size: `16MB (128Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `Custom`
- PSRAM: `Enabled`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `USB-OTG (TinyUSB)`

## Guition JC8012P4A1 V2

Used for:
- `src/devices/guition_jc8012p4a1_v2`
- build profile `guition_jc8012p4a1_v2`

Important:
- Use this profile only when the rear material-number sticker contains `V2`,
  for example `SKU:10153002-V2`.
- V2 uses its own JD9365 init table, 80MHz DPI clock and vertical timing
  `4/10/30`. The original target remains at 60MHz and `4/8/20`.
- V1 and V2 factory/OTA images are deliberately incompatible and have separate
  embedded device keys.
- Board, flash, PSRAM, partition, upload, touch and SDMMC settings are the
  same as the Guition JC8012P4A1 V1 section above.
- USB: the V2 USB-C port is the ESP32-P4 USB-Serial-JTAG, so HomeTiles logs
  (`Serial`) must go there: USB CDC On Boot `Enabled`, USB Mode
  `Hardware CDC and JTAG`, like the Tab5 and JC4880P443. With the V1 settings
  the browser log viewer shows only ESP-IDF system errors.
- Physical release and OTA validation is tracked in
  [issue #18](https://github.com/GalusPeres/HomeTiles/issues/18).
- The JC8012P4A1 V3 is this board with ESP32-P4 v3.2 silicon. It uses the V2
  code and device key with build profile `guition_jc8012p4a1_v3` (Chip
  Variant `v3.00 or newer`, revisions 301–399); the V2 image does not start
  on v3 silicon. That build selects the MIPI DSI PHY clock that v3 accepts
  instead of PLL_F20M. Experimental, hardware validation is pending in
  [issue #44](https://github.com/GalusPeres/HomeTiles/issues/44).

## Guition JC1060P470C_I_W_Y

Used for:
- `src/devices/guition_jc1060p470c`
- build profile `guition_jc1060p470c`

Important:
- This target is only for the exact `JC1060P470C_I_W_Y` variant. The `_I_W`
  variant uses different touch coordinates and is not covered.
- The profile is published, but complete validation on the exact hardware is
  still pending; report results in [issue #8](https://github.com/GalusPeres/HomeTiles/issues/8).
- ESP32-P4 with `16MB` flash and `32MB` PSRAM.
- Native `1024x600` JD9165 MIPI-DSI panel with GT911 touch.
- SDMMC slot 0 uses GPIO39-44 and LDO VO4. GPIO45 controls the active-low
  card-power switch and is reserved from configurable hardware I/O.
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.

Arduino IDE:
- Board: `ESP32P4 Dev Module`
- USB CDC On Boot: `Disabled`
- Chip Variant: `Before v3.00`
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Frequency: `80MHz`
- Flash Mode: `QIO`
- Flash Size: `16MB (128Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `Custom`
- PSRAM: `Enabled`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `USB-OTG (TinyUSB)`

## Guition JC1060P470C V2 / New Panel

Used for:
- `src/devices/guition_jc1060p470c_v2`
- build profile `guition_jc1060p470c_v2`

Important:
- Use this profile only for the marked `JC1060P470C` V2 / New Panel revision.
  The original `_I_W_Y` panel requires the separate
  `guition_jc1060p470c` profile.
- Display, touch, brightness, storage, networking, and OTA behavior still need
  confirmation on the exact V2 hardware in
  [issue #27](https://github.com/GalusPeres/HomeTiles/issues/27).
- ESP32-P4 with `16MB` flash and `32MB` PSRAM.
- Native `1024x600` JD9165 MIPI-DSI panel with two lanes at 750Mbps and GT911
  touch on SDA 7 / SCL 8.
- LCD reset is GPIO 5; backlight is active-high on GPIO 23 using 20kHz,
  10-bit PWM.
- SDMMC slot 0 uses GPIO39-44 and LDO VO4. GPIO45 controls the active-low card
  power switch and is reserved from configurable hardware I/O.
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.

Arduino IDE:
- Board: `ESP32P4 Dev Module`
- USB CDC On Boot: `Disabled`
- Chip Variant: `Before v3.00`
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Frequency: `80MHz`
- Flash Mode: `QIO`
- Flash Size: `16MB (128Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `Custom`
- PSRAM: `Enabled`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `USB-OTG (TinyUSB)`

## Guition JC1060P470C V3

Used for:
- `src/devices/guition_jc1060p470c_v3`
- build profile `guition_jc1060p470c_v3`

Important:
- Use this profile for the JC1060P470C V3 with ESP32-P4 production silicon,
  revisions v3.1-v3.99 (301-399). The pre-v3 V1/V2 images do not support this
  silicon range.
- The upstream V3 device definition confirms the 7-inch 1024x600 panel, GT911
  touch, LCD reset GPIO 0, backlight GPIO 23, and touch I2C SDA 7 / SCL 8.
  HomeTiles has its own V3 driver and vendor panel/touch copies, using the
  established JD9165 timings and initialization. A contributor confirms
  display and touch operation on V3 hardware.
- V3 SD wiring is not described in the upstream definition. HomeTiles enables
  SDMMC slot 0 using the JC1060P470C mapping (CLK 43, CMD 44, D0-D3 39-42,
  LDO VO4, active-low power switch GPIO45); a contributor confirms microSD
  operation on V3 hardware. Expansion GPIOs and audio are the V2's, taken
  over for parity and not yet tested on a V3 unit. The V3
  local-camera board driver has its own OV02C10 CSI/SCCB and shared PHY-supply
  configuration; a contributor confirms camera operation.
- ESP32-P4 with `16MB` flash. The profile uses the repository's `partitions.csv`
  and two 6.5MB OTA slots.
- A contributor confirms that the image boots and that display, touch, and
  camera work on the target.
- Hardware reference:
  [Upstream V3 device definition](https://github.com/jtenniswood/espcontrol/tree/main/devices/guition-esp32-p4-jc1060p470-v3)

## Guition JC4880P443

Used for:
- `src/devices/guition_jc4880p443_portrait`
- build profile `guition_jc4880p443_portrait` for ESP32-P4 before v3.0 (revisions 1–199)
- build profile `guition_jc4880p443_portrait_rev3` for ESP32-P4 v3.1 or newer (301–399)

Important:
- This target is only for the exact `JC4880P443C_I_W` variant
  (JC-ESP32P4-M3 module: ESP32-P4 host + ESP32-C6 Wi-Fi co-processor). It is
  not interchangeable with the Waveshare Touch LCD 4.3 profile even though
  both use a 480x800 ST7701 panel.
- This profile is hardware-tested on the exact `JC4880P443C_I_W` board
  (display, touch, rotation, camera, sleep/wake, Wi-Fi, MQTT, tiles,
  microSD and Web OTA).
- ESP32-P4 with `16MB` flash and `32MB` PSRAM.
- Native `480x800` ST7701S MIPI-DSI panel (2 lanes at 500 Mbps, 34 MHz DPI
  clock, vsync timing 2/8/166), rendered as a `480x800` portrait dashboard
  (`4x6` grid).
- LCD reset is GPIO 5 (active-low); backlight is active-high on GPIO 23
  using LEDC PWM. MIPI-DSI PHY power uses P4 LDO channel 3 at 2500 mV.
- Touch is GT911 on SDA 7 / SCL 8 without interrupt or reset pins. Both
  GT911 addresses are probed at 400 kHz first with a 100 kHz fallback.
- SDMMC slot 0 uses GPIO39-44 with TF_VCC from on-chip LDO channel 4.
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.
- Newer units ship with ESP32-P4 v3.2 (#168): use
  `guition_jc4880p443_portrait_rev3` with `Chip Variant: v3.00 or newer`; the
  board then selects the default MIPI DSI PHY clock that v3 silicon accepts.
  Check the revision with `esptool chip-id` first. The v3 build is
  experimental and not yet hardware-tested.

Arduino IDE:
- Board: `ESP32P4 Dev Module`
- USB CDC On Boot: `Enabled`
- Chip Variant: `Before v3.00` for `guition_jc4880p443_portrait`, or
  `v3.00 or newer` for `guition_jc4880p443_portrait_rev3`
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Frequency: `80MHz`
- Flash Mode: `QIO`
- Flash Size: `16MB (128Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `Custom`
- PSRAM: `Enabled`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `Hardware CDC and JTAG`

The sketch console (`Serial`) runs on the USB-Serial/JTAG flashing port. The
second USB-C connector does not enumerate a data device, so all diagnostics
must be read from the flashing port.

## Elecrow CrowPanel Advanced 10.1

Used for:
- `src/devices/elecrow_crowpanel_10_1` (its own driver, derived from the
  Waveshare 7B driver)
- build profile `elecrow_crowpanel_10_1`
- build profile `elecrow_crowpanel_10_1_rev3` for ESP32-P4 v3.1 or newer
  (301–399), `Chip Variant` `v3.00 or newer`; experimental, not hardware-tested
- `src/devices/elecrow_crowpanel_10_1_v10` and build profile
  `elecrow_crowpanel_10_1_v10` for board version V1.0 (printed on the circuit
  board); experimental, not hardware-tested

Important:
- Community profile for the Elecrow CrowPanel Advanced 10.1-inch ESP32-P4 HMI
  display (model DHE04310D, board V1.2), contributed in
  [PR #143](https://github.com/GalusPeres/HomeTiles/pull/143); display, touch
  and Wi-Fi reported working by the contributor, the rest needs validation.
- `16MB` flash and `32MB` PSRAM; the tested panel has an ESP32-P4 below v3.0.
- `1024x600` EK79007 MIPI-DSI panel, `6x4` grid like the Waveshare 7B, upright
  layout supported. MIPI-DSI PHY power uses P4 LDO channel 3 at 2500 mV.
- Backlight PWM on GPIO 31 (30 kHz, active high); LCD reset GPIO 41.
- Touch is GT911 on I2C0 SDA 45 / SCL 46, reset 40, interrupt 42.
- microSD is 1-bit SDMMC: CLK 43, CMD 44, D0 39.
- ESP32-C6 over ESP-Hosted SDIO (board V1.1 and newer): CLK 18, CMD 19, D0-D3
  17/16/15/14, reset GPIO32 (the tested panel's factory log; Elecrow lists
  GPIO54 for V1.2). The board sets these pins in its own init. Board V1.0
  ([issue #197](https://github.com/GalusPeres/HomeTiles/issues/197)): D0-D3
  14/15/16/17 and one data line at 40 MHz, as in Elecrow's V1.0 projects.
- Speaker: codec-less I2S amplifier on LRCLK 21, BCLK 22, DATA 23, enable
  GPIO30 active low; volume in software. Microphone: PDM on CLK 24, DATA 26
  (Elecrow BSP of IDF lesson 11).
- Camera ("With 2MP Camera" variant): SC2336 on the CSI connector, 2 lanes,
  SCCB on I2C1 SCL 13 / SDA 12 (Elecrow BSP of IDF lesson 13).
- Local I/O: the UART1 header pins GPIO 47 and 48.
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.

Arduino IDE:
- Board: `ESP32P4 Dev Module`
- USB CDC On Boot: `Disabled`
- Chip Variant: `Before v3.00`
- Core Debug Level: `None`
- Flash Frequency: `80MHz`
- Flash Mode: `QIO`
- Flash Size: `16MB (128Mb)`
- Partition Scheme: `Custom`
- PSRAM: `Enabled`
- Upload Speed: `921600`

Flash and read the log through the UART0 USB-C port (CH341); the screen needs
the second USB-C port for power as well.

## GUITION ESP32-4848S040

Used for:
- `src/devices/guition_esp32_4848s040`
- build profile `guition_esp32_4848s040`

Important:
- This profile is hardware-tested; repeatable failures can be reported in
  [issue #9](https://github.com/GalusPeres/HomeTiles/issues/9).
- Camera tiles are intentionally unavailable on this ESP32-S3 target.
- This is the ESP32-S3 `ESP32-4848S040C_I` family with `16MB` flash and
  `8MB` octal PSRAM.
- The panel is a `480x480` ST7701 RGB display. The initial test profile uses a
  conservative 10MHz pixel clock and a ten-line bounce buffer.
- Capacitive touch is GT911 on SDA 19 / SCL 45.
- Backlight PWM is active-high on GPIO 38.
- The microSD card uses SPI mode (`SCK 48`, `MOSI 47`, `MISO 41`, `CS 42`).
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.

Arduino IDE:
- Board: `ESP32S3 Dev Module`
- USB CDC On Boot: `Enabled`
- CPU Frequency: `240MHz (WiFi)`
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Mode: `QIO 80MHz`
- Flash Size: `16MB (128Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `Custom`
- PSRAM: `OPI PSRAM`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `Hardware CDC and JTAG`

## BIGTREETECH Panda Touch

Used for:
- `src/devices/btt_panda_touch`

Important:
- The board is a 5 inch 800 x 480 printer panel: ESP32-S3 with 16 MB flash
  and 8 MB octal PSRAM, an RGB565 panel in DE mode and a GT900 touch
  controller on I2C0. Grid and popup card follow the other 800 x 480 panel
  (Waveshare Touch LCD 4.3).
- The USB-C port goes to a CH340K bridge, so the serial log is on UART0
  (TX 43 / RX 44). The native USB of the ESP32-S3 is wired to the USB-A host
  port and stays unused by the firmware.
- The panel needs no initialization sequence: only the reset on GPIO 46, the
  data enable on GPIO 38 and the pixel clock on GPIO 5. The pixel clock is
  14 MHz with an active-low polarity (23 MHz jitters under load, 20 MHz loses
  the sync, 12 MHz falls below the panel's frame rate; BIGTREETECH's own
  firmware runs 14.8 MHz).
- The RGB bus carries B3..B7, G2..G7 and R3..R7 on sixteen lines
  (17, 18, 48, 47, 39, 11, 12, 13, 14, 15, 16, 6, 7, 8, 9, 10).
- The backlight is a plain LEDC PWM line on GPIO 21 at BIGTREETECH's 30 kHz.
- GPIO 4 and GPIO 3 on the I2C expansion header P2 are offered as hardware
  I/O (switches, 1-Wire temperature).
- The touch controller is a GT900 (it reports "GOODIX_GT900_105") at I2C
  address 0x5D: SDA 2, SCL 1, interrupt 40, reset 41. Its status register is
  0x814E (bit 7 marks a new frame, the low nibble the point count, the frame
  is acknowledged with a zero write) and the point block starts at 0x8150 with
  X and Y, already in screen coordinates.
- The stock Arduino SDK has no PSRAM XIP and a 32-byte cache line, so the
  panel's DMA must not read the PSRAM framebuffer directly. The panel driver
  serves the DMA from a bounce buffer in DRAM; the board driver keeps two
  framebuffers in PSRAM (the UI is drawn into the one the panel does not
  scan) and writes them back row by row with a cache sync.
- There is no microSD slot; the runtime files live in LittleFS.
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.

Arduino IDE:
- Board: `ESP32S3 Dev Module`
- USB CDC On Boot: `Disabled`
- CPU Frequency: `240MHz (WiFi)`
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Mode: `QIO 80MHz`
- Flash Size: `16MB (128Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `Custom` (the repository's `partitions.csv`)
- PSRAM: `OPI PSRAM`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `Hardware CDC and JTAG`

## Guition JC1060F570C (ESP32-S31)

Used for:
- `src/devices/guition_jc1060f570c`
- build profile `guition_jc1060f570c`

Important:
- Experimental community profile for the Guition JC1060F570C_I_W_Y: an
  ESP32-S31-WROOM-1 module with `16MB` flash and `16MB` octal PSRAM, a 7 inch
  1024 x 600 16-bit RGB panel, GT911 touch and a 4-bit microSD slot. It is not
  related to the ESP32-P4 based JC1060P470C. Validation:
  [issue #166](https://github.com/GalusPeres/HomeTiles/issues/166).
- Needs arduino-esp32 `4.0.0` or newer; older cores have no ESP32-S31.
- The 4.0.0 board definition has no flash size menu and assumes `4MB`. The
  HomeTiles build passes `build.flash_size=16MB`; in the Arduino IDE the image
  only fits the repository's `partitions.csv` with that property.
- Wi-Fi is native; none of the ESP-Hosted steps of the P4 profiles apply.
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.

Arduino IDE:
- Board: `ESP32S31 Dev Module`
- USB CDC On Boot: `Enabled`
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `Custom` (the repository's `partitions.csv`)
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `Hardware CDC and JTAG`

## Golden Security GS-T3E v2

Used for:
- `src/devices/golden_security_gs_t3e_v2` (board description; it runs the
  `src/devices/guition_esp32_4848s040` driver)
- build profile `golden_security_gs_t3e_v2`

Important:
- Community profile for PCB v2.3; hardware validation is pending in
  [issue #93](https://github.com/GalusPeres/HomeTiles/issues/93). The
  discontinued v1.23 board uses different wiring.
- ESP32-S3-WROOM-1 N16R8 with `16MB` flash and `8MB` octal PSRAM.
- The panel is a `480x480` ST7701S RGB display: 3-wire SPI init on CS 4,
  SCK 15, MOSI 48 (SCK/MOSI are also RGB B0/B1), RGB bus DE 40, VSYNC 39,
  HSYNC 38, PCLK 41, R(8,18,17,16,0), G(13,12,11,10,9,3), B(15,48,47,21,14),
  Arduino_GFX type1 init table, 12MHz.
- Capacitive touch is GT911 on SDA 7 / SCL 6.
- Backlight PWM is active-high on GPIO 42 (150Hz, rate unconfirmed).
- No microSD interface is documented. Runtime files use LittleFS.
- The serial log is on UART0 (TX 43 / RX 44), as in the Guition profile.
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.
- Sources and open points: [device README](src/devices/golden_security_gs_t3e_v2/README.md).

Arduino IDE (the `sketch.yaml` profile):
- Board: `ESP32S3 Dev Module`
- USB CDC On Boot: `Disabled`
- CPU Frequency: `240MHz (WiFi)`
- Core Debug Level: `None`
- Flash Mode: `QIO 80MHz`
- Flash Size: `16MB (128Mb)`
- Partition Scheme: `Custom`
- PSRAM: `OPI PSRAM`
- Upload Speed: `921600`
- USB Mode: `Hardware CDC and JTAG`

## Golden Security GS-T3E v2.4

Used for:
- `src/devices/golden_security_gs_t3e_v24` (its own driver, a copy of the
  GS-T3E v2 driver)
- build profile `golden_security_gs_t3e_v24`

Important:
- Community profile for PCB v2.4 (ZIGBEE_4CP_WNB_V2.4, 2024.09.09), contributed
  in [PR #137](https://github.com/GalusPeres/HomeTiles/pull/137); hardware
  validation by board owners is pending.
- Display, touch, backlight and serial log are wired as on PCB v2.3 (above).
- Relays (EU 3-gang): GPIO 45, GPIO 46 and GPIO 2 (ESPHome's v2.4 device page).
- No USB socket: flash through the UART header J1 (TX 43 / RX 44) with IO0 held
  low; later updates run over the air.
- Sources and open points: [device README](src/devices/golden_security_gs_t3e_v24/README.md).

Arduino IDE (the `sketch.yaml` profile): the same settings as the GS-T3E v2.


## Panlee ZX3D95CE01S (V12)

Used for:
- `src/devices/panlee_zx3d95ce01s` (own driver, derived from the GS-T3E v2 one)
- build profile `panlee_zx3d95ce01s`

Important:
- Confirmed on one revision V12 unit (display, touch, Wi-Fi, Home Assistant link). The UR and AR variants use different wiring.
- WT32-S3-WROVER-N16R8 with `16MB` flash and `8MB` octal PSRAM.
- The panel is a `480x480` GC9503V RGB display: 3-wire SPI init on CS 38,
  SCK 45, MOSI 48 (SCK/MOSI are also RGB B0/B1), RGB bus DE 40, VSYNC 41,
  HSYNC 42, PCLK 39, R(18,8,3,46,10), G(14,13,12,11,16,17), B(45,48,47,0,21),
  Arduino_GFX GC9503V type1 init table, 12MHz.
- Capacitive touch is FT6336 (0x38) on SDA 15 / SCL 6.
- Backlight PWM is active-high on GPIO 5 (150Hz, rate unconfirmed).
- No microSD interface is documented. Runtime files use LittleFS.
- The serial log is on the native USB port (USB CDC On Boot enabled).
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.
- Sources and open points: [device README](src/devices/panlee_zx3d95ce01s/README.md).

Arduino IDE (the `sketch.yaml` profile):
- Board: `ESP32S3 Dev Module`
- USB CDC On Boot: `Enabled`
- CPU Frequency: `240MHz (WiFi)`
- Core Debug Level: `None`
- Flash Mode: `QIO 80MHz`
- Flash Size: `16MB (128Mb)`
- Partition Scheme: `Custom`
- PSRAM: `OPI PSRAM`
- Upload Speed: `921600`
- USB Mode: `Hardware CDC and JTAG`

## Waveshare ESP32-S3-Touch-LCD-4 Rev 4.0

Used for:
- `src/devices/waveshare_s3_touch_lcd_4`
- build profile `waveshare_s3_touch_lcd_4`

Important:
- This profile is only for the Waveshare ESP32-S3-Touch-LCD-4 Rev 4.0 with
  the CH32V003 helper MCU. Revisions 1.0–3.0 use different hardware and are
  not supported by this profile. The S3 LCD-4B uses a separate image.
- Display, backlight dimming, touch, Wi-Fi, Web Admin, MQTT, HomeTiles Bridge,
  and Web OTA were reported working by the contributor in
  [PR #35](https://github.com/GalusPeres/HomeTiles/pull/35).
- Factory and OTA release images are scheduled for the next release; this
  profile is not included in `v0.6.9`.
- ESP32-S3 with `16MB` flash and `8MB` octal PSRAM.
- The panel is a `480x480` ST7701 RGB display using direct 3-wire SPI on GPIO 42
  (CS), GPIO 2 (SCK), GPIO 1 (SDA), and 16-bit RGB bus on DE 40, VSYNC 39,
  HSYNC 38, PCLK 41, R(46,3,8,18,17), G(14,13,12,11,10,9), B(5,45,48,47,21).
- Capacitive touch is GT911 on SDA 15 / SCL 7.
- Display power/reset and backlight PWM use the onboard CH32V003 helper MCU
  at I2C address `0x24` on the same SDA 15 / SCL 7 bus.
- The board has a microSD slot, but this HomeTiles profile does not implement
  SD access. Runtime files use LittleFS. Camera tiles are also unavailable.
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.
- Exact hardware references and support scope are documented in the
  [device README](src/devices/waveshare_s3_touch_lcd_4/README.md).

Arduino IDE:
- Board: `ESP32S3 Dev Module`
- USB CDC On Boot: `Enabled`
- CPU Frequency: `240MHz (WiFi)`
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Mode: `QIO 80MHz`
- Flash Size: `16MB (128Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `Custom`
- PSRAM: `OPI PSRAM`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `Hardware CDC and JTAG`

## Waveshare ESP32-S3-Touch-LCD-4B

Used for:
- `src/devices/waveshare_s3_touch_lcd_4b`
- build profile `waveshare_s3_touch_lcd_4b`

Important:
- This profile is only for the exact Waveshare ESP32-S3-Touch-LCD-4B. It is
  not the ESP32-P4 Waveshare Touch LCD 4B / 86 Panel profile.
- Complete physical-device validation is pending in
  [issue #26](https://github.com/GalusPeres/HomeTiles/issues/26).
- ESP32-S3 with `16MB` flash and `8MB` octal PSRAM.
- The panel is a `480x480` ST7701 RGB display using the official 16MHz pixel
  clock and Waveshare initialization table.
- Capacitive touch is GT911 on SDA 47 / SCL 48.
- Backlight PWM is active-low on GPIO 4 using 5kHz, 10-bit PWM.
- This exact board has no microSD interface. Runtime files use LittleFS, and
  Camera tiles are unavailable on this ESP32-S3 profile.
- Use the repository's `partitions.csv`; HomeTiles needs two 6.5MB OTA slots.

Arduino IDE:
- Board: `ESP32S3 Dev Module`
- USB CDC On Boot: `Enabled`
- CPU Frequency: `240MHz (WiFi)`
- Core Debug Level: `None`
- USB DFU On Boot: `Disabled`
- Erase All Flash Before Sketch Upload: `Disabled`
- Flash Mode: `QIO 80MHz`
- Flash Size: `16MB (128Mb)`
- JTAG Adapter: `Disabled`
- USB Firmware MSC On Boot: `Disabled`
- Partition Scheme: `Custom`
- PSRAM: `OPI PSRAM`
- Upload Mode: `UART0 / Hardware CDC`
- Upload Speed: `921600`
- USB Mode: `Hardware CDC and JTAG`
