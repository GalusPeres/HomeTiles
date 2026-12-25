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
// Long enough to cost nothing, far from the watchdog's 5 s.
constexpr uint32_t kMostAwayMs = 200;
// Nobody waits longer than this for a task that does not rest.
constexpr uint32_t kMostRestTicks = 50;

int g_core = -1;
uint32_t g_ticks_per_us = 240;
// Cycles of this core: whoever reads them runs on it.
std::atomic<uint32_t> g_last_turn{0};
std::atomic<uint32_t> g_longest_away{0};

uint32_t awayCycles() { return esp_cpu_get_cycle_count() - g_last_turn.load(std::memory_order_relaxed); }

// Runs in the idle task, in every pass of its loop. False: the next pass at
// once; true: sleep until the next interrupt (esp_freertos_hooks.h). A yield is
// no blocking call: the idle task stays ready. It is for the tasks at its own
// priority (the built-in camera's).
bool giveWay() {
  const uint32_t before = esp_cpu_get_cycle_count();
  const uint32_t away = before - g_last_turn.load(std::memory_order_relaxed);
  g_last_turn.store(before, std::memory_order_relaxed);
  // The first turn has none before it.
  static bool turned = false;
  if (!turned) {
    turned = true;
  } else if (away > g_longest_away.load(std::memory_order_relaxed)) {
    g_longest_away.store(away, std::memory_order_relaxed);
  }
  taskYIELD();
  // Someone else ran meanwhile and may not be done: ask again before sleeping.
  return esp_cpu_get_cycle_count() - before < kAloneUs * g_ticks_per_us;
}

}  // namespace

void begin(int core) {
  if (g_core >= 0) return;
  g_ticks_per_us = esp_rom_get_cpu_ticks_per_us();
  const bool watched =
      esp_register_freertos_idle_hook_for_cpu(giveWay, static_cast<UBaseType_t>(core)) == ESP_OK;
  Serial.printf("[Tasks] The idle task of core %d is %s\n", core, watched ? "watched" : "not watched: no hook left");
  if (watched) g_core = core;
}

void rest() {
  if (g_core < 0) {
    // No hook, no way to know: a tick every round, as until b62.
    vTaskDelay(1);
    return;
  }
  if (xPortGetCoreID() != g_core) return;
  for (uint32_t ticks = 0; ticks < kMostRestTicks && awayCycles() > kMostAwayMs * 1000U * g_ticks_per_us; ++ticks) {
    vTaskDelay(1);
  }
}

uint32_t takeLongestAwayMs() {
  return g_longest_away.exchange(0, std::memory_order_relaxed) / (g_ticks_per_us * 1000U);
}

}  // namespace idle_gives_way
