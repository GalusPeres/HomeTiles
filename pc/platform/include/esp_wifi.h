#pragma once
#include <stdint.h>
#include "esp_err.h"
typedef enum { WIFI_MODE_NULL, WIFI_MODE_STA, WIFI_MODE_AP, WIFI_MODE_APSTA } wifi_mode_t;
typedef enum { WIFI_PS_NONE, WIFI_PS_MIN_MODEM, WIFI_PS_MAX_MODEM } wifi_ps_type_t;
typedef enum { WIFI_IF_STA, WIFI_IF_AP } wifi_interface_t;
typedef enum { WIFI_AUTH_OPEN, WIFI_AUTH_WEP, WIFI_AUTH_WPA_PSK, WIFI_AUTH_WPA2_PSK } wifi_auth_mode_t;
typedef struct { uint8_t bssid[6]; uint8_t ssid[33]; uint8_t primary; int8_t rssi; } wifi_ap_record_t;
static inline esp_err_t esp_wifi_scan_stop(void) { return ESP_ERR_INVALID_STATE; }
static inline esp_err_t esp_wifi_disconnect(void) { return ESP_ERR_INVALID_STATE; }
static inline esp_err_t esp_wifi_set_mode(wifi_mode_t m) { (void)m; return ESP_ERR_INVALID_STATE; }
static inline esp_err_t esp_wifi_get_ps(wifi_ps_type_t* p) { *p = WIFI_PS_NONE; return ESP_OK; }
static inline esp_err_t esp_wifi_set_ps(wifi_ps_type_t p) { (void)p; return ESP_OK; }
static inline esp_err_t esp_wifi_get_max_tx_power(int8_t* p) { *p = 0; return ESP_OK; }
static inline esp_err_t esp_wifi_sta_get_ap_info(wifi_ap_record_t* r) { (void)r; return ESP_ERR_INVALID_STATE; }
#ifdef __cplusplus
#include "esp_mac.h"
static inline esp_err_t esp_wifi_get_mac(wifi_interface_t, uint8_t* mac) { return esp_read_mac(mac, ESP_MAC_WIFI_STA); }
#endif
