#pragma once

#include <esp_attr.h>
#include <esp_timer.h>
#include <stdint.h>

// Microseconds since `stamp`, a time (esp_timer_get_time) that an interrupt
// sets. The stamp is read first: read after the clock, an interrupt between
// the two makes it the later one, and the difference wraps to 71 minutes.
// The V2's self-test took that for a panel that had stopped (b17-b22).
__attribute__((always_inline)) inline uint32_t since_us(const volatile uint32_t& stamp) {
  const uint32_t at = stamp;
  return static_cast<uint32_t>(esp_timer_get_time()) - at;
}
