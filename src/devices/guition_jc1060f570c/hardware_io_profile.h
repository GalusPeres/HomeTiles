#pragma once

#include "src/devices/hardware_io_profile.h"

namespace DeviceGuitionJC1060F570C {

// No free header pins are exposed until the exact JC1060F570C expansion
// connector has been verified against the schematic. Every GPIO used by the
// RGB panel, touch, audio, SD card and backlight stays reserved.
inline constexpr Device::HardwareIoProfile kHardwareIoProfile{};

}  // namespace DeviceGuitionJC1060F570C
