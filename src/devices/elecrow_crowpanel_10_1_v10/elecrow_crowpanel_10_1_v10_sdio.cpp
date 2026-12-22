// SPDX-FileCopyrightText: 2026 HomeTiles contributors
// SPDX-License-Identifier: MIT

// The CrowPanel 10.1 V1.0 (issue #197) talks to its ESP32-C6 over one SDIO data
// line. Elecrow's own V1.0 projects set a 1-bit bus at 40 MHz, and its version
// list names 4-wire SDIO as new in V1.1, the board that also got series
// resistors on these lines. The four data lines are routed on V1.0 too, but
// one line is what the maker runs. Only this build links the wrapper
// (device-profiles.json elfFlags).

#include "src/devices/device_select.h"

#if defined(DEVICE_ELECROW_CROWPANEL_10_1_V10)

#include <esp_hosted.h>
#include <esp_hosted_transport_config.h>

extern "C" struct esp_hosted_sdio_config
__real_esp_hosted_get_default_sdio_config(void);

// The pins come from WiFi.setPins() in the board's init.
extern "C" struct esp_hosted_sdio_config
__wrap_esp_hosted_get_default_sdio_config(void) {
  struct esp_hosted_sdio_config config =
      __real_esp_hosted_get_default_sdio_config();
  config.clock_freq_khz = 40000;
  config.bus_width = 1;
  return config;
}

#endif
