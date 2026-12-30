#include "src/audio/speaker_select.h"

#if defined(DEVICE_AVATTO_HA_XS01) && defined(HOMETILES_SPEAKER)

#include "src/devices/avatto_ha_xs01/speaker_board.h"

#include "src/devices/avatto_ha_xs01/device_avatto_ha_xs01.h"

namespace speaker_board {

i2c_master_bus_handle_t bus() { return DeviceAvattoHaXs01::sharedI2cBus(); }

}  // namespace speaker_board

#endif  // defined(DEVICE_AVATTO_HA_XS01) && defined(HOMETILES_SPEAKER)
