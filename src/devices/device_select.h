#pragma once

// Central device selection for the shared project.
// Arduino IDE builds usually do not provide per-target build flags.
// For a quick manual switch, uncomment exactly one target below:
//
#if !defined(HOMETILES_CI_TARGET)
#define DEVICE_WAVESHARE_4B
// #define DEVICE_AVATTO_HA_XS01
// #define DEVICE_WAVESHARE_TOUCH_LCD_4_3
// #define DEVICE_WAVESHARE_TOUCH_LCD_5
// #define DEVICE_WAVESHARE_TOUCH_LCD_7
// #define DEVICE_WAVESHARE_TOUCH_LCD_7B
// #define DEVICE_WAVESHARE_TOUCH_LCD_8
// #define DEVICE_WAVESHARE_TOUCH_LCD_10_1
// #define DEVICE_WAVESHARE_S3_TOUCH_LCD_5B
// #define DEVICE_WAVESHARE_S3_TOUCH_LCD_7
// #define DEVICE_WAVESHARE_S3_TOUCH_LCD_7B
// #define DEVICE_WAVESHARE_S3_TOUCH_LCD_4
// #define DEVICE_WAVESHARE_S3_TOUCH_LCD_4B
// #define DEVICE_LAYOUT_TEST_1024X600
// #define DEVICE_LAYOUT_TEST_480X480
// #define DEVICE_M5STACKS_TAB5
// #define DEVICE_GUITION_JC8012P4A1
// #define DEVICE_GUITION_JC8012P4A1_V2
// #define DEVICE_GUITION_JC1060P470C
// #define DEVICE_GUITION_JC1060P470C_V2
// #define DEVICE_GUITION_JC1060P470C_V3
// #define DEVICE_GUITION_JC4880P443_PORTRAIT
// #define DEVICE_GUITION_ESP32_4848S040
// #define DEVICE_GOLDEN_SECURITY_GS_T3E_V2
// #define DEVICE_GOLDEN_SECURITY_GS_T3E_V24
// #define DEVICE_ELECROW_CROWPANEL_10_1
// #define DEVICE_ELECROW_CROWPANEL_10_1_V10
// #define DEVICE_BTT_PANDA_TOUCH
// #define DEVICE_PANLEE_ZX3D95CE01S
// #define DEVICE_GUITION_JC1060F570C
#endif
//
// If nothing is selected, the project defaults to Waveshare 4B.

#if defined(DEVICE_TAB5) && !defined(DEVICE_M5STACKS_TAB5)
#define DEVICE_M5STACKS_TAB5
#endif

#if defined(DEVICE_WAVESHARE_WIFI6_TOUCH_LCD_8) && !defined(DEVICE_WAVESHARE_TOUCH_LCD_8)
#define DEVICE_WAVESHARE_TOUCH_LCD_8
#endif

#if (defined(DEVICE_WAVESHARE_4B) + \
     defined(DEVICE_AVATTO_HA_XS01) + \
     defined(DEVICE_WAVESHARE_TOUCH_LCD_4_3) + \
     defined(DEVICE_WAVESHARE_TOUCH_LCD_5) + \
     defined(DEVICE_WAVESHARE_TOUCH_LCD_7) + \
     defined(DEVICE_WAVESHARE_TOUCH_LCD_7B) + \
     defined(DEVICE_WAVESHARE_TOUCH_LCD_8) + \
     defined(DEVICE_WAVESHARE_TOUCH_LCD_10_1) + \
     defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_5B) + \
     defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7) + \
     defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7B) + \
     defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_4) + \
     defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_4B) + \
     defined(DEVICE_LAYOUT_TEST_1024X600) + \
     defined(DEVICE_LAYOUT_TEST_480X480) + \
     defined(DEVICE_M5STACKS_TAB5) + \
     defined(DEVICE_GUITION_JC8012P4A1) + \
     defined(DEVICE_GUITION_JC8012P4A1_V2) + \
     defined(DEVICE_GUITION_JC1060P470C) + \
     defined(DEVICE_GUITION_JC1060P470C_V2) + \
     defined(DEVICE_GUITION_JC1060P470C_V3) + \
     defined(DEVICE_GUITION_JC4880P443_PORTRAIT) + \
     defined(DEVICE_GUITION_ESP32_4848S040) + \
     defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V2) + \
     defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V24) + \
     defined(DEVICE_ELECROW_CROWPANEL_10_1) + \
     defined(DEVICE_ELECROW_CROWPANEL_10_1_V10) + \
     defined(DEVICE_BTT_PANDA_TOUCH) + \
     defined(DEVICE_PANLEE_ZX3D95CE01S) + \
     defined(DEVICE_GUITION_JC1060F570C)) > 1
#error "Select only one device target."
#endif

#if !defined(DEVICE_WAVESHARE_4B) && \
    !defined(DEVICE_AVATTO_HA_XS01) && \
    !defined(DEVICE_WAVESHARE_TOUCH_LCD_4_3) && \
    !defined(DEVICE_WAVESHARE_TOUCH_LCD_5) && \
    !defined(DEVICE_WAVESHARE_TOUCH_LCD_7) && \
    !defined(DEVICE_WAVESHARE_TOUCH_LCD_7B) && \
    !defined(DEVICE_WAVESHARE_TOUCH_LCD_8) && \
    !defined(DEVICE_WAVESHARE_TOUCH_LCD_10_1) && \
    !defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_5B) && \
    !defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7) && \
    !defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7B) && \
    !defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_4) && \
    !defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_4B) && \
    !defined(DEVICE_LAYOUT_TEST_1024X600) && \
    !defined(DEVICE_LAYOUT_TEST_480X480) && \
    !defined(DEVICE_M5STACKS_TAB5) && \
    !defined(DEVICE_GUITION_JC8012P4A1) && \
    !defined(DEVICE_GUITION_JC8012P4A1_V2) && \
    !defined(DEVICE_GUITION_JC1060P470C) && \
    !defined(DEVICE_GUITION_JC1060P470C_V2) && \
    !defined(DEVICE_GUITION_JC1060P470C_V3) && \
    !defined(DEVICE_GUITION_JC4880P443_PORTRAIT) && \
    !defined(DEVICE_GUITION_ESP32_4848S040) && \
    !defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V2) && \
    !defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V24) && \
    !defined(DEVICE_ELECROW_CROWPANEL_10_1) && \
    !defined(DEVICE_ELECROW_CROWPANEL_10_1_V10) && \
    !defined(DEVICE_BTT_PANDA_TOUCH) && \
    !defined(DEVICE_PANLEE_ZX3D95CE01S) && \
    !defined(DEVICE_GUITION_JC1060F570C) && \
    defined(HOMETILES_CI_TARGET)
#error "HOMETILES_CI_TARGET requires one DEVICE_* build flag."
#endif

#if !defined(DEVICE_WAVESHARE_4B) && \
    !defined(DEVICE_AVATTO_HA_XS01) && \
    !defined(DEVICE_WAVESHARE_TOUCH_LCD_4_3) && \
    !defined(DEVICE_WAVESHARE_TOUCH_LCD_5) && \
    !defined(DEVICE_WAVESHARE_TOUCH_LCD_7) && \
    !defined(DEVICE_WAVESHARE_TOUCH_LCD_7B) && \
    !defined(DEVICE_WAVESHARE_TOUCH_LCD_8) && \
    !defined(DEVICE_WAVESHARE_TOUCH_LCD_10_1) && \
    !defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_5B) && \
    !defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7) && \
    !defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7B) && \
    !defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_4) && \
    !defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_4B) && \
    !defined(DEVICE_LAYOUT_TEST_1024X600) && \
    !defined(DEVICE_LAYOUT_TEST_480X480) && \
    !defined(DEVICE_M5STACKS_TAB5) && \
    !defined(DEVICE_GUITION_JC8012P4A1) && \
    !defined(DEVICE_GUITION_JC8012P4A1_V2) && \
    !defined(DEVICE_GUITION_JC1060P470C) && \
    !defined(DEVICE_GUITION_JC1060P470C_V2) && \
    !defined(DEVICE_GUITION_JC1060P470C_V3) && \
    !defined(DEVICE_GUITION_JC4880P443_PORTRAIT) && \
    !defined(DEVICE_GUITION_ESP32_4848S040) && \
    !defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V2) && \
    !defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V24) && \
    !defined(DEVICE_ELECROW_CROWPANEL_10_1) && \
    !defined(DEVICE_ELECROW_CROWPANEL_10_1_V10) && \
    !defined(DEVICE_BTT_PANDA_TOUCH) && \
    !defined(DEVICE_PANLEE_ZX3D95CE01S) && \
    !defined(DEVICE_GUITION_JC1060F570C) && \
    !defined(HOMETILES_CI_TARGET)
#define DEVICE_WAVESHARE_4B
#endif

// Both JC8012 revisions share the board-level UI and lifecycle behavior, but
// retain separate device drivers, display tables and OTA identities.
#if defined(DEVICE_GUITION_JC8012P4A1) || \
    defined(DEVICE_GUITION_JC8012P4A1_V2)
#define DEVICE_GUITION_JC8012P4A1_FAMILY
#endif

// These Waveshare P4 products share the same I2C/touch, backlight, SDMMC and
// ESP-Hosted pin contracts. Each exact panel keeps its own controller, timing,
// layout and device driver or board description.
#if defined(DEVICE_WAVESHARE_TOUCH_LCD_4_3) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_5) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_7) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_7B) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_8) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_10_1) || \
    defined(DEVICE_LAYOUT_TEST_1024X600) || \
    defined(DEVICE_LAYOUT_TEST_480X480)
#define DEVICE_WAVESHARE_TOUCH_LCD_X
#endif

// The Waveshare 5-inch's own MIPI-DSI driver
// (src/devices/waveshare_touch_lcd_5/dsi_driver): a portrait panel under a
// landscape profile, its panel controller, timing and pins in its board.h.
#if defined(DEVICE_WAVESHARE_TOUCH_LCD_5)
#define DEVICE_WAVESHARE_P4_DSI_BOARD
#endif

// The JC1060P470C V3 keeps its exact P4 silicon identity and driver while
// using the same proven panel wiring and timing as V2.
#if defined(DEVICE_GUITION_JC1060P470C) || \
    defined(DEVICE_GUITION_JC1060P470C_V2) || \
    defined(DEVICE_GUITION_JC1060P470C_V3)
#define DEVICE_GUITION_JC1060P470C_FAMILY
#endif

// Built-in camera on every ESP32-P4 board with a camera: the Guition
// JC8012P4A1 V2 and V1 cameras and the JC1060P470C V2 / V3 and JC4880P443 CSI
// connectors (OV02C10), the Waveshare 8-inch, 7-inch and 10.1-inch front
// cameras and the OV5647 CSI connectors of the Waveshare 7B, 4.3-inch, 5-inch
// and 4B, the M5Stack Tab5 camera (SC202CS/SC2356) and the Elecrow CrowPanel
// 10.1 CSI connector (SC2336). The V3's contributor confirmed its camera with
// the V3's own board driver. The camera stays off until the user enables it
// in the Web Admin; only then is the sensor probed.
// The original-panel JC1060P470C (board identity unproven) and the ESP32-S3
// boards keep the capture path out.
#if defined(DEVICE_GUITION_JC8012P4A1_V2) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_8) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_7) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_10_1) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_7B) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_4_3) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_5) || \
    defined(DEVICE_WAVESHARE_4B) || \
    defined(DEVICE_GUITION_JC8012P4A1) || \
    defined(DEVICE_GUITION_JC1060P470C_V2) || \
    defined(DEVICE_GUITION_JC1060P470C_V3) || \
    defined(DEVICE_GUITION_JC4880P443_PORTRAIT) || \
    defined(DEVICE_ELECROW_CROWPANEL_10_1) || \
    defined(DEVICE_ELECROW_CROWPANEL_10_1_V10) || \
    defined(DEVICE_M5STACKS_TAB5)
#define HOMETILES_LOCAL_CAMERA 1
#endif

// Native ESP-IDF MIPI-DSI profiles share the same two-framebuffer camera
// presenter. M5GFX Tab5 and Arduino_GFX B4 intentionally keep their library
// owned display backends.
#if defined(DEVICE_WAVESHARE_TOUCH_LCD_4_3) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_5) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_7) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_7B) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_8) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_10_1) || \
    defined(DEVICE_GUITION_JC8012P4A1) || \
    defined(DEVICE_GUITION_JC8012P4A1_V2) || \
    defined(DEVICE_GUITION_JC1060P470C) || \
    defined(DEVICE_GUITION_JC1060P470C_V2) || \
    defined(DEVICE_GUITION_JC1060P470C_V3) || \
    defined(DEVICE_GUITION_JC4880P443_PORTRAIT) || \
    defined(DEVICE_ELECROW_CROWPANEL_10_1) || \
    defined(DEVICE_ELECROW_CROWPANEL_10_1_V10)
#define DEVICE_P4_IDF_DSI
#endif

// Boards built like the Guition ESP32-4848S040 (ESP32-S3, 8 MB octal PSRAM,
// 480x480 ST7701 RGB panel, GT911) share its board-level behavior outside the
// driver: the update-check pixel-clock guard, loop-stall diagnostics, the
// brightness floor and the compact dropdown arrow. Each board has its own
// driver, pins, profile and firmware identity.
#if defined(DEVICE_GUITION_ESP32_4848S040) || \
    defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V2) || \
    defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V24) || \
    defined(DEVICE_PANLEE_ZX3D95CE01S)
#define DEVICE_GUITION_ESP32_4848S040_FAMILY
#endif

// The ESP32-S3 RGB boards share the proven S3 memory, framebuffer, storage
// and OTA lifecycle handling (the name dates from the 480x480 boards; the
// 800x480 Panda Touch and Waveshare S3 7-inch and the 1024x600 Waveshare S3
// 7B belong to it too). Panel wiring and init remain separate.
#if defined(DEVICE_GUITION_ESP32_4848S040) || \
    defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V2) || \
    defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V24) || \
    defined(DEVICE_PANLEE_ZX3D95CE01S) || \
    defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_4) || \
    defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_4B) || \
    defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_5B) || \
    defined(DEVICE_BTT_PANDA_TOUCH) || \
    defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7) || \
    defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7B)
#define DEVICE_ESP32_S3_RGB_480
#endif

// The 5-inch B and both 7-inch S3 boards of Waveshare: a fixed landscape scan the driver turns
// in software, the touch point included.
#if defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_5B) || \
    defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7) || \
    defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7B)
#define DEVICE_WAVESHARE_S3_TOUCH_LCD_7_FAMILY
#endif

#if defined(DEVICE_LAYOUT_TEST_1024X600) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_7B) || \
    defined(DEVICE_GUITION_JC1060P470C) || \
    defined(DEVICE_GUITION_JC1060P470C_V2) || \
    defined(DEVICE_GUITION_JC1060P470C_V3) || \
    defined(DEVICE_ELECROW_CROWPANEL_10_1) || \
    defined(DEVICE_ELECROW_CROWPANEL_10_1_V10) || \
    defined(DEVICE_GUITION_JC1060F570C) || \
    defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7B) || \
    defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_5B)
#define DEVICE_LAYOUT_1024X600
#endif

// This is the small-panel layout class, not a 480 px width class: the
// Waveshare 4.3" uses it with an 800x480 panel. The S3 7" board has the same
// 800x480 panel and needs the same 2/3 UI scale instead of the 720x720
// identity geometry, which rendered fonts and popups larger than the panel.
#if defined(DEVICE_LAYOUT_TEST_480X480) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_4_3) || \
    defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_7) || \
    defined(DEVICE_GUITION_JC4880P443_PORTRAIT) || \
    defined(DEVICE_GUITION_ESP32_4848S040) || \
    defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V2) || \
    defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V24) || \
    defined(DEVICE_PANLEE_ZX3D95CE01S) || \
    defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_4) || \
    defined(DEVICE_WAVESHARE_S3_TOUCH_LCD_4B) || \
    defined(DEVICE_BTT_PANDA_TOUCH)
#define DEVICE_LAYOUT_480X480
#endif

// The 8" and 10.1" panels share the 1280x800 HomeTiles layout.
#if defined(DEVICE_WAVESHARE_TOUCH_LCD_8) || \
    defined(DEVICE_WAVESHARE_TOUCH_LCD_10_1)
#define DEVICE_WAVESHARE_TOUCH_LCD_1280X800
#endif
