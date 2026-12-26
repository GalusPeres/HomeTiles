#pragma once
#include <stdint.h>
// Cycle counts are nanoseconds here (esp_cpu.h).
static inline uint32_t esp_rom_get_cpu_ticks_per_us(void) { return 1000; }
