#pragma once

// Speaker and microphone wiring of the AVATTO HA-XS01, from the official X01
// GPIO table (board pinout/BSP) and community ESPHome YAML: ES8311 codec at I2C 0x18 on the
// shared SDA7/SCL8 @400 kHz bus, ES7210 microphone ADC at I2C 0x40, shared
// I2S clocks MCLK GPIO13 / BCLK GPIO12 / LRCLK GPIO10, codec DSDIN GPIO9 and
// ADC SDOUT GPIO11, power amplifier enabled by GPIO53 (active high).

#include <driver/gpio.h>
#include <driver/i2c_master.h>

#include "src/audio/codecs/audio_chips.h"

namespace speaker_board {

constexpr gpio_num_t kI2sMclk = GPIO_NUM_13;
constexpr gpio_num_t kI2sBclk = GPIO_NUM_12;
constexpr gpio_num_t kI2sLrck = GPIO_NUM_10;
constexpr gpio_num_t kI2sDout = GPIO_NUM_9;
constexpr gpio_num_t kI2sDin = GPIO_NUM_11;
constexpr audio_chips::Output kOutput = audio_chips::Output::Es8311;
constexpr uint8_t kCodecAddress = 0x18;
constexpr audio_chips::Input kInput = audio_chips::Input::Es7210;
constexpr uint8_t kMicAddress = 0x40;
constexpr gpio_num_t kAmpEnable = GPIO_NUM_53;
constexpr bool kAmpActiveHigh = true;
constexpr float kVolumeLimit = 1.0f;

// The touch-owned I2C bus; nullptr before Device init opened it.
i2c_master_bus_handle_t bus();

}  // namespace speaker_board
