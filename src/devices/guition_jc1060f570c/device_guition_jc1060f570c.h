#pragma once

#include <FS.h>

#include "src/devices/device_types.h"
#include "src/devices/guition_jc1060f570c/hardware_io_profile.h"

// Guition JC1060F570C_I_W_Y: ESP32-S31 (16 MB flash, octal PSRAM), native
// 1024x600 16-bit parallel RGB panel, GT911 touch, SDMMC microSD.
// Hardware facts come from the vendor board-manager configuration shipped
// with the JC1060F570 factory demo (ESP-IDF 6.1) and its Arduino demos.
namespace DeviceGuitionJC1060F570C {

// Grid and layout values match the existing 1024x600 HomeTiles profiles.
inline constexpr Device::Profile kProfile{
    "guition_jc1060f570c",
    "Guition JC1060F570C",
    1024,
    600,
    6,
    4,
    16,
    4,
    156,
    136,
    5,
    1,
    Device::RotationStepMode::FlipOnly,
    0,
    2,
    Device::Capabilities{false, false, false, false, false, false},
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
void displayWakeDark();
void displayPowerSaveOn();
void displayPowerSaveOff();
void displayWaitDisplay();
void prepareForRestart();

bool initSDCard();
bool storageReady();
fs::FS& storageFS();

bool sdReady();
fs::FS& sdFS();
bool suspendSDCardForNetworkTransition();
bool resumeSDCardAfterNetworkTransition();

bool initLittleFS();
void migrateStorageFromSD();

}  // namespace DeviceGuitionJC1060F570C
