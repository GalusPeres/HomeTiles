#pragma once
#include <stddef.h>
#include "esp_err.h"
#define ESP_CACHE_MSYNC_FLAG_DIR_C2M 1
#define ESP_CACHE_MSYNC_FLAG_DIR_M2C 2
#define ESP_CACHE_MSYNC_FLAG_INVALIDATE 4
#define ESP_CACHE_MSYNC_FLAG_UNALIGNED 8
#define ESP_CACHE_MSYNC_FLAG_TYPE_DATA 16
static inline esp_err_t esp_cache_msync(void* p, size_t n, int flags) { (void)p; (void)n; (void)flags; return ESP_OK; }
