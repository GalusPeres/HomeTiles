#pragma once

#include <stdint.h>

namespace DeviceWaveshare4B {

// LCD controller fitted to this unit. The LCD-4B and the
// ESP32-P4-86-Panel-ETH-2RO ship with either an ST7703 or, in newer
// production runs, a JD9365DA ("8904ANT") panel (#172, #173).
enum class PanelKind : uint8_t {
  Unknown = 0,
  St7703,
  Jd9365,
};

struct PanelProbeResult {
  PanelKind kind = PanelKind::Unknown;
  uint8_t dcs_id[3] = {0, 0, 0};
  uint8_t jd_id[2] = {0, 0};
  bool dcs_read_ok = false;
  bool jd_read_ok = false;
};

// Reads the panel ID over MIPI DSI (DCS 0x04, then the JD9365 page 1 ID
// registers 0x8D/0x8E), as Waveshare's factory BSP does. The panel must be
// powered and out of reset. The probe creates and deletes its own DSI bus,
// so it must run before Arduino_GFX creates the display bus.
PanelProbeResult probePanel(uint32_t lane_bit_rate_mbps);

const char* panelKindName(PanelKind kind);

}  // namespace DeviceWaveshare4B
