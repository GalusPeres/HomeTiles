#pragma once
// The ESP-IDF settings store on files: one folder per namespace below
// <data>/nvs, one file per key (platform/src/nvs.cpp).
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef uint32_t nvs_handle_t;
typedef nvs_handle_t nvs_handle;
typedef enum { NVS_READONLY, NVS_READWRITE } nvs_open_mode_t;
typedef nvs_open_mode_t nvs_open_mode;
typedef enum {
  NVS_TYPE_U8 = 0x01, NVS_TYPE_I8 = 0x11, NVS_TYPE_U16 = 0x02, NVS_TYPE_I16 = 0x12, NVS_TYPE_U32 = 0x04,
  NVS_TYPE_I32 = 0x14, NVS_TYPE_U64 = 0x08, NVS_TYPE_I64 = 0x18, NVS_TYPE_STR = 0x21, NVS_TYPE_BLOB = 0x42,
  NVS_TYPE_ANY = 0xff
} nvs_type_t;
#define NVS_KEY_NAME_MAX_SIZE 16
#define NVS_NS_NAME_MAX_SIZE 16
#define NVS_DEFAULT_PART_NAME "nvs"
#define ESP_ERR_NVS_BASE 0x1100
#define ESP_ERR_NVS_NOT_INITIALIZED (ESP_ERR_NVS_BASE + 0x01)
#define ESP_ERR_NVS_NOT_FOUND (ESP_ERR_NVS_BASE + 0x02)
#define ESP_ERR_NVS_TYPE_MISMATCH (ESP_ERR_NVS_BASE + 0x03)
#define ESP_ERR_NVS_READ_ONLY (ESP_ERR_NVS_BASE + 0x04)
#define ESP_ERR_NVS_NOT_ENOUGH_SPACE (ESP_ERR_NVS_BASE + 0x05)
#define ESP_ERR_NVS_INVALID_NAME (ESP_ERR_NVS_BASE + 0x06)
#define ESP_ERR_NVS_INVALID_HANDLE (ESP_ERR_NVS_BASE + 0x07)
#define ESP_ERR_NVS_KEY_TOO_LONG (ESP_ERR_NVS_BASE + 0x09)
#define ESP_ERR_NVS_INVALID_LENGTH (ESP_ERR_NVS_BASE + 0x0c)
#define ESP_ERR_NVS_NO_FREE_PAGES (ESP_ERR_NVS_BASE + 0x0d)
#define ESP_ERR_NVS_NEW_VERSION_FOUND (ESP_ERR_NVS_BASE + 0x10)
typedef struct { size_t used_entries, free_entries, available_entries, total_entries, namespace_count; } nvs_stats_t;
esp_err_t nvs_open(const char* ns, nvs_open_mode_t mode, nvs_handle_t* out);
esp_err_t nvs_open_from_partition(const char* part, const char* ns, nvs_open_mode_t mode, nvs_handle_t* out);
void nvs_close(nvs_handle_t h);
esp_err_t nvs_commit(nvs_handle_t h);
esp_err_t nvs_erase_key(nvs_handle_t h, const char* key);
esp_err_t nvs_erase_all(nvs_handle_t h);
esp_err_t nvs_find_key(nvs_handle_t h, const char* key, nvs_type_t* type);
esp_err_t nvs_get_stats(const char* part, nvs_stats_t* stats);
esp_err_t nvs_get_used_entry_count(nvs_handle_t h, size_t* used);
#define HT_NVS_INT(name, type) \
  esp_err_t nvs_set_##name(nvs_handle_t h, const char* key, type value); \
  esp_err_t nvs_get_##name(nvs_handle_t h, const char* key, type* out);
HT_NVS_INT(u8, uint8_t) HT_NVS_INT(i8, int8_t) HT_NVS_INT(u16, uint16_t) HT_NVS_INT(i16, int16_t)
HT_NVS_INT(u32, uint32_t) HT_NVS_INT(i32, int32_t) HT_NVS_INT(u64, uint64_t) HT_NVS_INT(i64, int64_t)
#undef HT_NVS_INT
esp_err_t nvs_set_str(nvs_handle_t h, const char* key, const char* value);
esp_err_t nvs_get_str(nvs_handle_t h, const char* key, char* out, size_t* length);
esp_err_t nvs_set_blob(nvs_handle_t h, const char* key, const void* value, size_t length);
esp_err_t nvs_get_blob(nvs_handle_t h, const char* key, void* out, size_t* length);
#ifdef __cplusplus
}
#endif
