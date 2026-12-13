// SPDX-FileCopyrightText: 2026 HomeTiles contributors
// SPDX-License-Identifier: MIT

#pragma once

#include <sdkconfig.h>

#if defined(CONFIG_ESP_WIFI_REMOTE_ENABLED) && CONFIG_ESP_WIFI_REMOTE_ENABLED
// Once per boot, at the first Wi-Fi start: the ESP-Hosted host and C6
// firmware versions at ERROR level, so console-only logs (issues #168, #181)
// show which C6 firmware a board ships. Implemented beside the Wi-Fi start
// guard, outside Arduino's log macros.
void hometiles_log_coprocessor_version_once();
#endif
