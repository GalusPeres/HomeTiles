#pragma once
#include "esp_err.h"
typedef int gpio_num_t;
#define GPIO_NUM_NC (-1)
typedef enum { GPIO_MODE_DISABLE, GPIO_MODE_INPUT, GPIO_MODE_OUTPUT } gpio_mode_t;
typedef enum { GPIO_FLOATING, GPIO_PULLUP_ONLY, GPIO_PULLDOWN_ONLY } gpio_pull_mode_t;
static inline esp_err_t gpio_set_level(gpio_num_t p, uint32_t v) { (void)p; (void)v; return ESP_ERR_NOT_SUPPORTED; }
static inline int gpio_get_level(gpio_num_t p) { (void)p; return 0; }
static inline esp_err_t gpio_set_direction(gpio_num_t p, gpio_mode_t m) { (void)p; (void)m; return ESP_ERR_NOT_SUPPORTED; }
static inline esp_err_t gpio_reset_pin(gpio_num_t p) { (void)p; return ESP_ERR_NOT_SUPPORTED; }
static inline esp_err_t gpio_set_pull_mode(gpio_num_t p, gpio_pull_mode_t m) { (void)p; (void)m; return ESP_ERR_NOT_SUPPORTED; }
enum { GPIO_MODE_INPUT_OUTPUT_OD = 7, GPIO_MODE_INPUT_OUTPUT = 3 };
enum { GPIO_PULLUP_DISABLE = 0, GPIO_PULLUP_ENABLE = 1, GPIO_PULLDOWN_DISABLE = 0, GPIO_PULLDOWN_ENABLE = 1, GPIO_INTR_DISABLE = 0 };
typedef struct { uint64_t pin_bit_mask; int mode; int pull_up_en; int pull_down_en; int intr_type; } gpio_config_t;
static inline esp_err_t gpio_config(const gpio_config_t* c) { (void)c; return ESP_ERR_NOT_SUPPORTED; }
