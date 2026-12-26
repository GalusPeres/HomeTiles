#pragma once
#include "lwip/ip_addr.h"
typedef ip4_addr_t esp_ip4_addr_t;
typedef ip6_addr_t esp_ip6_addr_t;
typedef ip_addr_t esp_ip_addr_t;
typedef enum { ESP_IP6_ADDR_IS_UNKNOWN, ESP_IP6_ADDR_IS_GLOBAL, ESP_IP6_ADDR_IS_LINK_LOCAL, ESP_IP6_ADDR_IS_SITE_LOCAL, ESP_IP6_ADDR_IS_UNIQUE_LOCAL, ESP_IP6_ADDR_IS_IPV4_MAPPED_IPV6 } esp_ip6_addr_type_t;
static inline esp_ip6_addr_type_t esp_netif_ip6_get_addr_type(esp_ip6_addr_t* a) { (void)a; return ESP_IP6_ADDR_IS_UNKNOWN; }
