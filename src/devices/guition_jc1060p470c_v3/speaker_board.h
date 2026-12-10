#pragma once

// Speaker and microphone wiring of the Guition JC1060P470C V3: the V2 board
// (src/devices/guition_jc1060p470c_v2/speaker_board.h) on ESP32-P4 v3
// silicon, the same JC-ESP32P4-M3 module and codec circuit, from the same
// sources: Guition's schematic JC1060P470C_I_W_Y-V1.0 and the demo BSP of
// that package (BSP_I2S_DSIN GPIO48, BSP_POWER_AMP_IO GPIO11). One ES8311 at I2C
// 0x18 on the touch bus (I2C0, SDA 7, SCL 8) does both playback and capture;
// its ASDOUT reaches GPIO48, PA_CTRL (GPIO11) enables the NS4150 amplifier
// (CTRL active high). Taken over from the V2 for parity; not yet heard on a
// V3 unit.

#include <driver/gpio.h>
#include <driver/i2c_master.h>

#include "src/audio/codecs/audio_chips.h"

namespace speaker_board {

constexpr gpio_num_t kI2sMclk = GPIO_NUM_13;
constexpr gpio_num_t kI2sBclk = GPIO_NUM_12;
constexpr gpio_num_t kI2sLrck = GPIO_NUM_10;
// Codec DSDIN: data from the P4 to the codec.
constexpr gpio_num_t kI2sDout = GPIO_NUM_9;
// ES8311 ASDOUT: data from the microphone ADC to the P4.
constexpr gpio_num_t kI2sDin = GPIO_NUM_48;
constexpr audio_chips::Output kOutput = audio_chips::Output::Es8311;
constexpr uint8_t kCodecAddress = 0x18;
constexpr audio_chips::Input kInput = audio_chips::Input::Es8311;
// ES7210 7-bit address; 0 without an ES7210.
constexpr uint8_t kMicAddress = 0x00;
constexpr gpio_num_t kAmpEnable = GPIO_NUM_11;
constexpr bool kAmpActiveHigh = true;
// Loudest clean level as a fraction of the shared volume scale, as on the V2.
constexpr float kVolumeLimit = 0.6f;

// The touch-owned I2C bus; nullptr before Device init opened it.
i2c_master_bus_handle_t bus();

}  // namespace speaker_board
