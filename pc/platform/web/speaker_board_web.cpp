// The browser build's speaker board (src/devices/linux_panel/speaker_board.h):
// no control bus, no amplifier pin, and no audio chip that could answer on a
// bus, so the codec drivers find nothing and the board's amplifier and PDM
// microphone are used.
#include "src/audio/speaker_select.h"

#if defined(HOMETILES_SPEAKER)

#include "src/audio/codecs/codec_bus.h"
#include "src/devices/linux_panel/speaker_board.h"

namespace speaker_board {

i2c_master_bus_handle_t bus() { return nullptr; }
void setAmp(bool) {}

}  // namespace speaker_board

namespace codec_bus {

esp_err_t attach(uint8_t, Device*) { return ESP_ERR_NOT_FOUND; }
esp_err_t write(const Device&, uint8_t, uint8_t) { return ESP_ERR_NOT_FOUND; }
esp_err_t read(const Device&, uint8_t, uint8_t*) { return ESP_ERR_NOT_FOUND; }
void detach(Device* device) {
  if (device) device->attached = false;
}

}  // namespace codec_bus

#endif  // defined(HOMETILES_SPEAKER)
