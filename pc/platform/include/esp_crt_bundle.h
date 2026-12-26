#pragma once
#include "esp_err.h"
// HomeTiles never asks for the built-in certificate list; a connection that
// did would be refused instead of going through unchecked.
static inline esp_err_t esp_crt_bundle_attach(void* conf) { (void)conf; return ESP_ERR_NOT_SUPPORTED; }
static inline void esp_crt_bundle_detach(void* conf) { (void)conf; }
static inline esp_err_t esp_crt_bundle_set(const uint8_t* data, size_t size) { (void)data; (void)size; return ESP_ERR_NOT_SUPPORTED; }
