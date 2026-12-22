# Waveshare ESP32-S3-Touch-LCD-7B

Device profile for the **Waveshare ESP32-S3-Touch-LCD-7B** (7.0-inch 1024×600 RGB IPS capacitive touch display based on ESP32-S3).

> **Important hardware distinction:** Despite the similar name, this board is **not** related to the ESP32-P4 `waveshare_touch_lcd_7b` (`pre_v3` / `rev3`), nor does it use the CH422G IO expander of the 800×480 `waveshare_s3_touch_lcd_7`.

## Verified Hardware Facts

* **Board silkscreen:** `Waveshare 1024x600 Pixels ESP32-S3-Touch-LCD-7B` (no explicit PCB revision marking)
* **SoC & Silicon:** ESP32-S3 (QFN56), silicon revision `v0.2`, dual-core 240 MHz
* **Flash & PSRAM:** 16 MB Quad Flash (JEDEC `0x46 0x4018`), 8 MB Embedded Octal PSRAM (`AP_3v3`)
* **USB interface:** Native USB-Serial/JTAG (`USBMode=hwcdc`, `CDCOnBoot=cdc`)
* **Display panel:** 7.0-inch 1024×600 RGB-565 parallel IPS (ST7262 driver)
  * Control pins: `DE=GPIO5`, `VSYNC=GPIO3`, `HSYNC=GPIO46`, `PCLK=GPIO7`
  * Data pins (`R3..R7`, `G2..G7`, `B3..B7`): `GPIO1, 2, 42, 41, 40`, `GPIO39, 0, 45, 48, 47, 21`, `GPIO14, 38, 18, 17, 10`
  * Panel clock & porches: `21 MHz` PCLK (`pclk_active_neg = true`), 20-line bounce buffer (`20480` px), `HPW=10, HBP=80, HFP=80`, `VPW=2, VBP=16, VFP=16` (avoids GDMA PSRAM bounce-buffer underruns seen at ≥26 MHz while preventing low-refresh flicker)
  * LVGL memory pool: `2 MB` (`LV_MEM_SIZE = 2 * 1024 * 1024U` via `DEVICE_ESP32_S3_RGB_480` memory class; leaves ~1.6 MB free PSRAM at runtime after framebuffers and tile caches)
* **IO Expander & Backlight:** **CH32V003** helper MCU at I2C address `0x24` (`SDA=GPIO8`, `SCL=GPIO9`, 400 kHz)
  * `EXIO1` (`1 << 1`): `TP_RST` (GT911 touch reset)
  * `EXIO2` (`1 << 2`): Backlight power enable (`wave_io_backlight_enable`, kept HIGH while initialized)
  * `EXIO3` (`1 << 3`): `LCD_RST`
  * `EXIO4` (`1 << 4`): `SD_CS`
  * `EXIO5` (`1 << 5`): `USB_SEL` — **must remain LOW (`0`)** so USB-Serial/JTAG stays routed instead of CAN
  * `EXIO6` (`1 << 6`): `LCD_VDD_EN` (panel power enable)
  * Backlight dimming: active-low PWM via CH32V003 register `0x05` (`0xFF` = off; active brightness clamped to `8..247` → `255 - clamped` so the CH32V003 timer does not blank at `0x00`)
* **Touch controller:** GT911 on shared I2C0 (`SDA=GPIO8`, `SCL=GPIO9`), `INT=GPIO4`, detected at primary address `0x5D` (`id=911`)

## Verification Status

### Compilation & Catalog Integration
* Exact Arduino profile `waveshare_s3_touch_lcd_7b` pinned in `sketch.yaml` (`esp32:esp32 4.0.0`, 16 MB flash, custom partition table, Octal PSRAM).
* Catalog entry, generated browser/CI artifacts (`node tools/generate-device-profiles.mjs`), integration tests, and both OTA (`HomeTiles.ino.bin`) and 16 MB factory (`HomeTiles.ino.merged.bin` / packaged `*_factory.bin`) identities verified.

### On-Hardware Verification (`ESP32-S3 revision v0.2`)
* [x] Display boot, 1024×600 (`4x4` grid, `243x137` cells) image alignment, and stable scanout at `21 MHz` PCLK across NVS/LittleFS flash writes
* [x] CH32V003 (`0x24`) backlight enable (`EXIO2`) and active-low PWM dimming (`8..247`) across setup wizard steps
* [x] GT911 touch controller detection (`0x5D`, `id=911`) and 1024×600 touch input
* [ ] Optional secondary checks: upright rotation, microSD (`EXIO4`), and Web Admin OTA update
