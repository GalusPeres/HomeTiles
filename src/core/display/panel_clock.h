#pragma once

#include <stdint.h>

#if defined(CONFIG_IDF_TARGET_ESP32P4)
#include "src/devices/common/p4_dsi_readout.h"
#elif defined(DEVICE_ESP32_S3_RGB_480) || defined(CONFIG_IDF_TARGET_ESP32S31)
#include "src/devices/common/rgb_readout.h"
#endif

// When the panel ended its last picture and how long one takes, from the
// drivers' interrupts. False where a driver does not tell.
namespace panel_clock {

inline bool read(uint32_t& since_end_us, uint32_t& period_us) {
#if defined(CONFIG_IDF_TARGET_ESP32P4)
  period_us = p4_dsi_readout::g_refresh_period_us;
  since_end_us = since_us(p4_dsi_readout::g_last_refresh_us);
#elif defined(DEVICE_ESP32_S3_RGB_480) || defined(CONFIG_IDF_TARGET_ESP32S31)
  period_us = rgb_readout::g_period_us;
  since_end_us = since_us(rgb_readout::g_frame_end_us);
#else
  period_us = 0;
  since_end_us = 0;
#endif
  return period_us > 0 && since_end_us <= 2 * period_us;
}

}  // namespace panel_clock
