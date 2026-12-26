#pragma once
#include <stdint.h>
#include "esp_err.h"
// No memory card: everything lies in the data folder.
static inline esp_err_t esp_vfs_fat_info(const char* path, uint64_t* total, uint64_t* free_bytes) { (void)path; *total = 0; *free_bytes = 0; return ESP_ERR_INVALID_STATE; }
