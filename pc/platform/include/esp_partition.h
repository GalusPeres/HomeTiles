#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef enum { ESP_PARTITION_TYPE_APP, ESP_PARTITION_TYPE_DATA } esp_partition_type_t;
typedef enum { ESP_PARTITION_SUBTYPE_ANY = 0xff, ESP_PARTITION_SUBTYPE_DATA_COREDUMP = 3 } esp_partition_subtype_t;
typedef struct { uint32_t address, size, erase_size; char label[17]; esp_partition_type_t type; int subtype; } esp_partition_t;
static inline const esp_partition_t* esp_partition_find_first(esp_partition_type_t t, int s, const char* l) { (void)t; (void)s; (void)l; return 0; }
static inline esp_err_t esp_partition_erase_range(const esp_partition_t* p, size_t at, size_t n) { (void)p; (void)at; (void)n; return ESP_ERR_NOT_SUPPORTED; }
static inline esp_err_t esp_partition_write(const esp_partition_t* p, size_t at, const void* in, size_t n) { (void)p; (void)at; (void)in; (void)n; return ESP_ERR_NOT_SUPPORTED; }
static inline esp_err_t esp_partition_read(const esp_partition_t* p, size_t at, void* out, size_t n) { (void)p; (void)at; (void)out; (void)n; return ESP_ERR_NOT_SUPPORTED; }
