#pragma once
#include "lwip/ip_addr.h"
struct netif { struct netif* next; uint8_t num; char name[2]; };
#define netif_list ((struct netif*)0)
