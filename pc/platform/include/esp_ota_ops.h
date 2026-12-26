#pragma once
// No flash partitions: the running program is always valid and there is no
// slot to write a firmware into.
#include "esp_partition.h"
typedef uint32_t esp_ota_handle_t;
typedef enum { ESP_OTA_IMG_NEW, ESP_OTA_IMG_PENDING_VERIFY, ESP_OTA_IMG_VALID, ESP_OTA_IMG_INVALID, ESP_OTA_IMG_ABORTED, ESP_OTA_IMG_UNDEFINED = -1 } esp_ota_img_states_t;
static inline const esp_partition_t* esp_ota_get_running_partition(void) { return 0; }
static inline const esp_partition_t* esp_ota_get_boot_partition(void) { return 0; }
static inline const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t* p) { (void)p; return 0; }
static inline esp_err_t esp_ota_get_state_partition(const esp_partition_t* p, esp_ota_img_states_t* s) { (void)p; *s = ESP_OTA_IMG_VALID; return ESP_OK; }
static inline esp_err_t esp_ota_mark_app_valid_cancel_rollback(void) { return ESP_OK; }
