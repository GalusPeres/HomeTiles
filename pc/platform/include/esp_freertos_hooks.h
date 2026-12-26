#pragma once
#include "esp_err.h"
#include "freertos/FreeRTOS.h"
typedef bool (*esp_freertos_idle_cb_t)(void);
// The system shares its processors itself: there is no idle task to hook into,
// and HomeTiles lets its tasks rest a tick every round instead.
static inline esp_err_t esp_register_freertos_idle_hook_for_cpu(esp_freertos_idle_cb_t, UBaseType_t) { return ESP_ERR_NO_MEM; }
