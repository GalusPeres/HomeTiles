#include "src/audio/speaker_select.h"

#if defined(DEVICE_GUITION_JC1060P470C_V3) && defined(HOMETILES_SPEAKER)

#include "src/devices/guition_jc1060p470c_v3/speaker_board.h"

#include "src/devices/guition_jc1060p470c_v3/device_guition_jc1060p470c_v3.h"

namespace speaker_board {

i2c_master_bus_handle_t bus() { return DeviceGuitionJC1060P470CV3::sharedI2cBus(); }

}  // namespace speaker_board

#endif  // defined(DEVICE_GUITION_JC1060P470C_V3) && defined(HOMETILES_SPEAKER)
