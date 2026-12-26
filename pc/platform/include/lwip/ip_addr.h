#pragma once
// IPv4 only, like the firmware's configuration.
#include <stdint.h>
typedef struct { uint32_t addr; } ip4_addr_t;
typedef struct { uint32_t addr[4]; uint8_t zone; } ip6_addr_t;
typedef ip4_addr_t ip_addr_t;
