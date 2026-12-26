#pragma once
#include <stddef.h>
#include <stdint.h>
#include "esp_err.h"
typedef struct {
  uint32_t exc_tcb, exc_pc;
  char exc_task[16];
  struct { uint32_t mstatus, mtvec, mcause, mtval, ra, sp, exc_a[8]; } ex_info;
  struct { uint32_t dump_size; uint8_t stackdump[4]; uint32_t depth; uint32_t bt[16]; bool corrupted; } exc_bt_info;
  uint32_t core_dump_version;
  uint8_t app_elf_sha256[65];
} esp_core_dump_summary_t;
static inline esp_err_t esp_core_dump_image_check(void) { return ESP_ERR_NOT_FOUND; }
static inline esp_err_t esp_core_dump_image_get(size_t* a, size_t* n) { *a = 0; *n = 0; return ESP_ERR_NOT_FOUND; }
static inline esp_err_t esp_core_dump_image_erase(void) { return ESP_OK; }
static inline esp_err_t esp_core_dump_get_summary(esp_core_dump_summary_t* s) { (void)s; return ESP_ERR_NOT_FOUND; }
static inline esp_err_t esp_core_dump_get_panic_reason(char* s, size_t n) { if (n) s[0] = 0; return ESP_ERR_NOT_FOUND; }
