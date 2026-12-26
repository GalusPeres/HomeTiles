#pragma once

// The browser build's speaker (platform/overlay/src/audio/speaker_select.h):
// a codec-less I2S amplifier and a PDM microphone, wired like the Elecrow
// CrowPanel's, on the web page's I2S channels (platform/web/i2s_web.cpp). No
// pins and no chips on a bus: volume and mute go into the samples.

#include <driver/gpio.h>
#include <driver/i2c_master.h>

#include "src/audio/codecs/audio_chips.h"

namespace speaker_board {

constexpr gpio_num_t kI2sMclk = GPIO_NUM_NC;
constexpr gpio_num_t kI2sBclk = GPIO_NUM_NC;
constexpr gpio_num_t kI2sLrck = GPIO_NUM_NC;
constexpr gpio_num_t kI2sDout = GPIO_NUM_NC;
constexpr gpio_num_t kI2sDin = GPIO_NUM_NC;
constexpr gpio_num_t kPdmClk = GPIO_NUM_NC;
constexpr gpio_num_t kPdmDin = GPIO_NUM_NC;
constexpr gpio_num_t kAmpEnable = GPIO_NUM_NC;
constexpr bool kAmpActiveHigh = true;
// The page's full scale.
constexpr float kVolumeLimit = 1.0f;
constexpr audio_chips::Output kOutput = audio_chips::Output::I2sAmp;
constexpr uint8_t kCodecAddress = 0;
constexpr audio_chips::Input kInput = audio_chips::Input::Pdm;
constexpr uint8_t kMicAddress = 0;

// No bus (nullptr) and no amplifier to switch (platform/web/speaker_board_web.cpp).
i2c_master_bus_handle_t bus();
void setAmp(bool on);

}  // namespace speaker_board
