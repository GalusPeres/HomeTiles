// SPDX-FileCopyrightText: 2026 HomeTiles contributors
// SPDX-License-Identifier: MIT

// The Guition JC1060P470C V3 (ESP32-P4 v3.x, issue #181) lost the ESP32-C6's
// answers at the core's 40 MHz SDIO clock: the receive queue overflowed, the
// MAC address and protocol queries timed out, the half-started Wi-Fi driver
// then received a packet and the panel restarted in a loop during setup.
// EspControl (devices/guition-esp32-p4-jc1060p470-v3) and the ESP32-P4
// Launcher (boards/guition_p4_7_v3) run this V3 at 10 MHz: on the New Panel
// boards 20 MHz puts a band of vertical streaks into the DSI picture, and
// Guition's own demo uses 10 MHz as well. Only this build links this wrapper
// (device-profiles.json elfFlags); the V1 and V2 keep their transport.

#include "src/devices/device_select.h"
#include <sdkconfig.h>

#if defined(DEVICE_GUITION_JC1060P470C_V3) && CONFIG_ESP_REV_MIN_FULL >= 300

#include <esp_hosted.h>
#include <esp_hosted_transport_config.h>

extern "C" struct esp_hosted_sdio_config
__real_esp_hosted_get_default_sdio_config(void);

// SDIO at 10 MHz; bus width and pins stay as the core sets them.
extern "C" struct esp_hosted_sdio_config
__wrap_esp_hosted_get_default_sdio_config(void) {
  struct esp_hosted_sdio_config config =
      __real_esp_hosted_get_default_sdio_config();
  config.clock_freq_khz = 10000;
  return config;
}

#endif
