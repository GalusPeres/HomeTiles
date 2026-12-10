// SPDX-FileCopyrightText: 2026 HomeTiles contributors
// SPDX-License-Identifier: MIT

// The Guition JC4880P443 with an ESP32-P4 v3.x (issue #168, a v3.2 unit)
// froze when Wi-Fi connected and then restarted in a loop at the core's
// 40 MHz SDIO clock to the ESP32-C6. EspControl and Tessera run this board at
// 20 MHz ("reliable C6 communication across production panels"), and our
// Waveshare 7B rev3 lost packets at 40 MHz the same way (issue #41). Only this
// build takes it: the board before v3.0 shares the define but not the v3
// silicon, and no other board links this wrapper (device-profiles.json
// elfFlags).

#include "src/devices/device_select.h"
#include <sdkconfig.h>

#if defined(DEVICE_GUITION_JC4880P443_PORTRAIT) && CONFIG_ESP_REV_MIN_FULL >= 300

#include <esp_hosted.h>
#include <esp_hosted_transport_config.h>

extern "C" struct esp_hosted_sdio_config
__real_esp_hosted_get_default_sdio_config(void);

// SDIO at 20 MHz; bus width and pins stay as the core sets them.
extern "C" struct esp_hosted_sdio_config
__wrap_esp_hosted_get_default_sdio_config(void) {
  struct esp_hosted_sdio_config config =
      __real_esp_hosted_get_default_sdio_config();
  config.clock_freq_khz = 20000;
  return config;
}

#endif
