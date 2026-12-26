#pragma once
#include <stdint.h>
struct HtWiredState { uint32_t ip = 0, gateway = 0, dns = 0; };
HtWiredState ht_network_state();
