#pragma once
// The shared code takes its ESP32-P4 paths here: large page caches, the JPEG
// decoder interface (libjpeg-turbo behind it), voice and camera full screen.
#define CONFIG_IDF_TARGET_ESP32P4 1
#define CONFIG_IDF_TARGET "linux"
#define CONFIG_FREERTOS_HZ 1000
#define CONFIG_SPIRAM 1
// The wired backend of the shared code, with ETH (ETH.h) on the system's network.
#define CONFIG_ETH_ENABLED 1
#define CONFIG_ESP_REV_MIN_FULL 100
#define CONFIG_ESP_REV_MAX_FULL 199
