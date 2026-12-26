#pragma once

#include <FS.h>

#include "src/devices/device_select.h"
#include "src/devices/device_types.h"

namespace DeviceLinuxPanel {

inline constexpr uint16_t kWidth = HOMETILES_LINUX_WIDTH;
inline constexpr uint16_t kHeight = HOMETILES_LINUX_HEIGHT;

struct Grid {
  uint8_t cols;
  uint8_t rows;
  uint16_t gap;
};

// Columns and rows of the boards with the same screen; other sizes take as
// many cells of the board classes' size as fit.
constexpr Grid grid_for(uint16_t w, uint16_t h) {
  if (w == 1280 && h == 800) return {7, 5, 16};
  if (w == 1280 && h == 720) return {7, 4, 16};
  if (w == 1024 && h == 600) return {6, 4, 16};
  if (w == 720 && h == 720) return {4, 4, 16};
  if (w == 800 && h == 480) return {5, 4, 10};
  if (w == 480 && h == 480) return {4, 4, 10};
  if (w == 480 && h == 800) return {4, 6, 10};
  const bool small = w <= 480 || h <= 480;
  const uint16_t gap = small ? 10 : 16;
  const uint16_t cell_w = small ? 111 : 166;
  const uint16_t cell_h = small ? 111 : 150;
  const int cols = (w - gap) / (cell_w + gap);
  const int rows = (h - gap) / (cell_h + gap);
  return {static_cast<uint8_t>(cols < 2 ? 2 : cols > 10 ? 10 : cols),
          static_cast<uint8_t>(rows < 2 ? 2 : rows > 8 ? 8 : rows), gap};
}

inline constexpr Grid kGrid = grid_for(kWidth, kHeight);

inline constexpr Device::Profile kProfile{
    "linux_panel",
#ifdef __EMSCRIPTEN__
    "Demo",
#elif defined(_WIN32)
    "Windows",
#else
    "Linux",
#endif
    kWidth,
    kHeight,
    kGrid.cols,
    kGrid.rows,
    kGrid.gap,
    4,
    static_cast<uint16_t>((kWidth - (kGrid.cols + 1) * kGrid.gap) / kGrid.cols),
    static_cast<uint16_t>((kHeight - (kGrid.rows + 1) * kGrid.gap) / kGrid.rows),
    5,
    1,
    Device::RotationStepMode::FlipOnly,
    0,
    2,
    // Native Ethernet: the operating system owns the network (wired or Wi-Fi)
    // and HomeTiles only uses it.
    Device::Capabilities{false, false, false, false, false, true, false},
};

bool init();
void update();
void displayPushPixels(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data);
void displayPushPixelsDMA(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data);
bool displayTryFullFramePreview(int32_t x, int32_t y, int32_t w, int32_t h, int32_t source_stride,
                                const uint16_t* data, size_t data_size, bool byte_swap);
void displayWaitDMA();
void displayFillScreen(uint16_t color);
void displaySetRotation(uint8_t rotation);
void displaySetUpright(bool upright);
void setBrightness(uint8_t value);
uint8_t getBrightness();
bool getTouch(int16_t& x, int16_t& y);
void displaySleep();
void displayWake();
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

}  // namespace DeviceLinuxPanel
