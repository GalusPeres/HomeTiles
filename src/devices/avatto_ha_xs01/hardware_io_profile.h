#pragma once

// Onboard relay outputs of the AVATTO HA-XS01, from the official X01 GPIO
// table ("relay chnnal1/2") and the boot log (restore_mode: always OFF).
// Both are available in the default hardware variant.

#include "src/devices/hardware_io_profile.h"

namespace DeviceAvattoHaXs01 {

inline constexpr Device::HardwareIoPinOption kHardwareIoPins[] = {
    {32, Device::kHardwareIoPinSwitch | Device::kHardwareIoPinOnboard,
     "Relay 1 (GPIO 32)", nullptr, Device::HardwareIoOutputLogic::ActiveHigh},
    {46, Device::kHardwareIoPinSwitch | Device::kHardwareIoPinOnboard,
     "Relay 2 (GPIO 46)", nullptr, Device::HardwareIoOutputLogic::ActiveHigh},
};

inline constexpr Device::HardwareIoProfile kHardwareIoProfile =
    Device::makeHardwareIoProfile(kHardwareIoPins);

}  // namespace DeviceAvattoHaXs01
