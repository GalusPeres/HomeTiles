#include "src/core/tasks/idle_gives_way.h"

#include <Arduino.h>
#include <esp_cpu.h>
#include <esp_freertos_hooks.h>
#include <esp_rom_sys.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <atomic>

namespace idle_gives_way {
namespace {

// A yield without anyone to yield to is back within a few microseconds, also
// with its code fetched from flash.
constexpr uint32_t kAloneUs = 30;
uint32_t g_ticks_per_us = 240;
uint32_t g_last_turn = 0;  // idle task only
std::atomic<uint32_t> g_longest_away{0};

// Runs in the idle task, in every pass of its loop. False: the next pass at
// once; true: sleep until the next interrupt (esp_freertos_hooks.h). A yield is
// no blocking call: the idle task stays ready.
bool giveWay() {
  const uint32_t before = esp_cpu_get_cycle_count();
  const uint32_t away = before - g_last_turn;
  g_last_turn = before;
  if (away > g_longest_away.load(std::memory_order_relaxed)) {
    g_longest_away.store(away, std::memory_order_relaxed);
  }
  taskYIELD();
  // Someone else ran meanwhile and may not be done: ask again before sleeping.
  return esp_cpu_get_cycle_count() - before < kAloneUs * g_ticks_per_us;
}

}  // namespace

void begin(int core) {
  static bool begun = false;
  if (begun) return;
  g_ticks_per_us = esp_rom_get_cpu_ticks_per_us();
  g_last_turn = esp_cpu_get_cycle_count();
  begun = esp_register_freertos_idle_hook_for_cpu(giveWay, static_cast<UBaseType_t>(core)) == ESP_OK;
  Serial.printf("[Tasks] The idle task of core %d %s\n", core,
                begun ? "gives way to the tasks beside it" : "keeps its turns: no hook left");
}

uint32_t takeLongestAwayMs() {
  return g_longest_away.exchange(0, std::memory_order_relaxed) / (g_ticks_per_us * 1000U);
}

}  // namespace idle_gives_way
