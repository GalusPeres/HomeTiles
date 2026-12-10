#pragma once

#include "src/devices/hardware_io_profile.h"

namespace DeviceGuitionJC1060P470CV3 {

// Pins of the internal 2x13 "Expand IO" header, as on the V2 board the V3
// shares (src/devices/guition_jc1060p470c_v2/hardware_io_profile.h). Signals
// already used by the panel, audio, touch, camera, SD or ESP-Hosted are
// deliberately absent. Taken over from the V2 for parity; not yet switched on
// a V3 unit.
inline constexpr Device::HardwareIoPinOption kHardwareIoPins[] = {
    {1, Device::kHardwareIoPinSwitch | Device::kHardwareIoPinTemperature,
     "Expand GPIO 1"},
    {2, Device::kHardwareIoPinSwitch | Device::kHardwareIoPinTemperature,
     "Expand GPIO 2"},
    {3, Device::kHardwareIoPinSwitch | Device::kHardwareIoPinTemperature,
     "Expand GPIO 3"},
    {4, Device::kHardwareIoPinSwitch | Device::kHardwareIoPinTemperature,
     "Expand GPIO 4"},
    {5, Device::kHardwareIoPinSwitch | Device::kHardwareIoPinTemperature,
     "Expand GPIO 5"},
    {20, Device::kHardwareIoPinSwitch | Device::kHardwareIoPinTemperature,
     "Expand GPIO 20"},
    {32, Device::kHardwareIoPinSwitch | Device::kHardwareIoPinTemperature,
     "Expand GPIO 32"},
    {33, Device::kHardwareIoPinSwitch | Device::kHardwareIoPinTemperature,
     "Expand GPIO 33"},
    {46, Device::kHardwareIoPinSwitch | Device::kHardwareIoPinTemperature,
     "Expand GPIO 46"},
    {47, Device::kHardwareIoPinSwitch | Device::kHardwareIoPinTemperature,
     "Expand GPIO 47"},
};

inline constexpr Device::HardwareIoProfile kHardwareIoProfile =
    Device::makeHardwareIoProfile(kHardwareIoPins);

}  // namespace DeviceGuitionJC1060P470CV3
