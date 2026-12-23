#pragma once

#include <FS.h>
// CONFIG_ESP_REV_MIN_FULL names the V3 build; host tests have no sdkconfig.
#if __has_include(<sdkconfig.h>)
#include <sdkconfig.h>
#endif

#include "src/devices/device_types.h"
#include "src/devices/guition_jc8012p4a1_v2/hardware_io_profile.h"
#include "src/ui/navigation/card_grow.h"
#include "src/ui/navigation/page_way.h"

namespace DeviceGuitionJC8012P4A1V2 {

#if CONFIG_ESP_REV_MIN_FULL >= 300
// The V3 board: the V2 hardware with ESP32-P4 v3 silicon.
inline constexpr const char* kDisplayName = "Guition JC8012P4A1 V3";
#else
inline constexpr const char* kDisplayName = "Guition JC8012P4A1 V2";
#endif

inline constexpr Device::Profile kProfile{
    "guition_jc8012p4a1_v2",
    kDisplayName,
    1280,
    800,
    7,
    5,
    16,
    4,
    168,
    145,
    5,
    121,
    Device::RotationStepMode::FlipOnly,
    0,
    2,
    // Last flag: built-in OV02C10 camera (see local_camera_hw.h).
    Device::Capabilities{false, false, false, false, false, false, true},
    kHardwareIoProfile,
};

bool init();
void update();
bool ppaCooldownActive();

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
void displaySetUpright(bool upright);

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
// The page follows the finger (page_slide.h, p4_dsi_page_slide.h).
bool displaySlideReady(PageWay way);
bool displaySlideBegin(PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge);
void displaySlideFollow(int32_t distance);
void displaySlideOpen();
void displaySlideSettle(bool forward, int32_t speed);
bool displaySlideSettled();
void displaySlideEnd(bool forward);
bool displaySlideActive();
void displaySlideReport(uint32_t& pictures, uint32_t& longest_us, uint32_t& late);
// A card that opens or closes (card_effect.h); it runs and ends as a slide.
bool displayCardReady();
bool displayCardBegin(const card_grow::Rect& card, const card_grow::Rect& outer, card_grow::From from, bool opening,
                      card_grow::Rect& redraw);
void displayCardWait();
bool displayCardRun(uint32_t lasts_us);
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

}  // namespace DeviceGuitionJC8012P4A1V2
