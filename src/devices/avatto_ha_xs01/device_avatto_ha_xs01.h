#pragma once

#include <FS.h>

#include "src/devices/device_select.h"
#include "src/devices/device_types.h"
#include "src/devices/avatto_ha_xs01/hardware_io_profile.h"

// Same typedef as ESP-IDF's i2c_types.h; host tests include this header
// without the IDF drivers.
typedef struct i2c_master_bus_t* i2c_master_bus_handle_t;

namespace DeviceAvattoHaXs01 {

// The backlight is a direct 100 Hz LEDC PWM on GPIO26 (enabled by GPIO33),
// so the full 1..255 input range is visible without the Waveshare 4B's
// 1..122 hardware floor.
inline constexpr uint8_t kVisibleBacklightRawMin = 1;

inline constexpr Device::Profile kProfile{
    "avatto_ha_xs01",
    "AVATTO HA-XS01",
    720,
    720,
    4,
    4,
    16,
    4,
    166,
    166,
    4,
    kVisibleBacklightRawMin,
    Device::RotationStepMode::QuarterTurns,
    0,
    2,
    // 220 V mains powered 86-box desktop controller: no battery, no IMU, no
    // native Ethernet, no USB host network, no camera.
    Device::Capabilities{false, false, false, false, false, false, false},
    kHardwareIoProfile,
};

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
void displayFillScreen(uint16_t color);
void displaySetRotation(uint8_t rotation);

void setBrightness(uint8_t value);
uint8_t getBrightness();

bool getTouch(int16_t& x, int16_t& y);

void displaySleep();
void displayWake();
void displayPowerSaveOn();
void displayPowerSaveOff();
void displayWaitDisplay();
// One whole frame drawn out of sight and shown at its last flush
// (DsiDisplay::beginHiddenFrame); the caller redraws the screen.
bool displayBeginAtomicFrame(const char* reason);
void prepareForRestart();

// The board I2C bus (touch, ES8311, ES7210) once init created it, else nullptr.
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

}  // namespace DeviceAvattoHaXs01
