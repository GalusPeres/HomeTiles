#pragma once

// The shared, description-driven device driver of the Waveshare ESP32-P4
// MIPI-DSI boards (DEVICE_WAVESHARE_P4_DSI_BOARD in device_select.h). The
// active board's description (waveshare_p4_dsi_board.h) is picked by
// waveshare_p4_dsi_board_select.h; a board's device header exposes this API
// as its own (src/devices/waveshare_touch_lcd_5/device_waveshare_touch_lcd_5.h).

#include <FS.h>
#include <stddef.h>
#include <stdint.h>

// Same typedef as ESP-IDF's i2c_types.h; host tests include this header
// without the IDF drivers.
typedef struct i2c_master_bus_t* i2c_master_bus_handle_t;

namespace waveshare_p4_dsi {

bool init();
void update();
void displayPushPixels(int32_t x, int32_t y, int32_t w, int32_t h,
                       const uint16_t* data);
void displayPushPixelsDMA(int32_t x, int32_t y, int32_t w, int32_t h,
                          const uint16_t* data);
bool displayTryFullFramePreview(int32_t x, int32_t y, int32_t w, int32_t h,
                                int32_t source_stride,
                                const uint16_t* data, size_t data_size,
                                bool byte_swap);
void displayEndFullFramePreview();
bool displayFullFrameInfo(uint16_t& width, uint16_t& height, uint16_t& turn_cw);
bool displayBeginFullFrames();
uint16_t* displayAcquireFullFrame(size_t& bytes);
bool displaySubmitFullFrame();
void displayEndFullFrames();
void displayWaitDMA();
void displayCommit();
void displayFillScreen(uint16_t color);
void displaySetRotation(uint8_t rotation);
void displaySetUpright(bool upright);
void pausePpaFor(uint32_t duration_ms);
bool ppaCooldownActive();
void setBrightness(uint8_t value);
uint8_t getBrightness();
bool getTouch(int16_t& x, int16_t& y);
void displaySleep();
void displayWake();
void displayWakeDark();
void displayPowerSaveOn();
void displayPowerSaveOff();
void displayWaitDisplay();
// One whole frame drawn out of sight and shown at its last flush
// (p4_dsi_camera_presenter beginHiddenUi); the caller redraws the screen.
bool displayBeginAtomicFrame(const char* reason);
void prepareForRestart();
// The board I2C bus (touch, audio codecs) once init() created it, else nullptr.
i2c_master_bus_handle_t sharedI2cBus();
bool initSDCard();
bool storageReady();
fs::FS& storageFS();
bool sdReady();
fs::FS& sdFS();
bool suspendSDCardForNetworkTransition();
bool resumeSDCardAfterNetworkTransition();
bool initLittleFS();
void migrateStorageFromSD();

}  // namespace waveshare_p4_dsi
