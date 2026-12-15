#pragma once

#include <stdint.h>

// Blue flashes on P4 panels (user 2026-10-31, b642: three short ones after a
// start; 2026-10-30 on Web Admin tab switches). A blue flash is the DSI bridge
// running out of pixels: the frame buffer could not be read from PSRAM fast
// enough (DPI underrun). ESP-IDF's bridge interrupt reports it only through
// esp_rom_printf, and the ROM console never reaches the USB CDC log of these
// builds, so no log ever showed one. Test builds take the underrun bit over:
// an esp_timer polls the sticky raw bit and logs each burst once, after it has
// been quiet for kQuietMs, with its length and the loop step that was running.
//
// b826 flashed with the watch active and no underrun line, so the watch also
// reads what else the DSI path reports (v0.9.11b3): the host's two error
// registers and the PHY PLL lock. Host bits (DesignWare DSI host, cleared by
// the read):
//   host0  0-15 acknowledge error report of the panel, 16-20 D-PHY errors
//   host1  0 HS transmit timeout, 1 LP receive timeout, 2/3 ECC, 4 CRC,
//          5 packet size, 6 EoTp, 7 DPI payload FIFO written while full,
//          8-12 command FIFOs, 19 DPI payload FIFO ran empty
namespace dpi_underrun {

constexpr uint32_t kPollMs = 5;
constexpr uint32_t kQuietMs = 100;
// A fault that never goes quiet still gets its line, and a stuck bit cannot
// flood the log.
constexpr uint32_t kMaxBurstMs = 2000;
constexpr uint32_t kMaxLines = 40;

// What one poll saw.
struct Sample {
  bool underrun = false;      // bridge: frame buffer read too slowly
  uint32_t host0 = 0;         // DSI host INT_ST0
  uint32_t host1 = 0;         // DSI host INT_ST1
  bool pll_unlocked = false;  // PHY PLL lost its lock
  bool any() const { return underrun || host0 || host1 || pll_unlocked; }
};

// Polls of the underrun bit grouped into bursts: one log line per burst.
struct Burst {
  uint32_t first_ms = 0, last_ms = 0, hits = 0;
  const char* step = nullptr;
  bool open = false;
  // Everything the burst saw, OR-ed over its polls.
  Sample seen;
  uint32_t underrun_hits = 0;

  // One poll. True when an open burst has stayed quiet for kQuietMs: the
  // caller logs it; the next hit opens a new burst.
  bool poll(bool underrun, uint32_t now_ms, const char* step_now) {
    Sample sample;
    sample.underrun = underrun;
    return poll(sample, now_ms, step_now);
  }

  bool poll(const Sample& sample, uint32_t now_ms, const char* step_now) {
    if (sample.any()) {
      if (open && now_ms - first_ms >= kMaxBurstMs) {
        // Still faulting: report this stretch, the next hit opens a new one.
        open = false;
        return true;
      }
      if (!open) {
        open = true;
        first_ms = now_ms;
        hits = 0;
        underrun_hits = 0;
        seen = Sample();
        step = step_now;
      }
      last_ms = now_ms;
      ++hits;
      if (sample.underrun) ++underrun_hits;
      seen.underrun = seen.underrun || sample.underrun;
      seen.host0 |= sample.host0;
      seen.host1 |= sample.host1;
      seen.pll_unlocked = seen.pll_unlocked || sample.pll_unlocked;
      return false;
    }
    if (open && now_ms - last_ms >= kQuietMs) {
      open = false;
      return true;
    }
    return false;
  }
};

}  // namespace dpi_underrun

#if (defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA) || defined(HOMETILES_CAMERA_BETA)) && \
    defined(ESP_PLATFORM)
#include <sdkconfig.h>
#if CONFIG_IDF_TARGET_ESP32P4
#define HOMETILES_DPI_UNDERRUN 1
#endif
#endif

#if defined(HOMETILES_DPI_UNDERRUN)
#include <Arduino.h>
#include <esp_timer.h>
#include <soc/mipi_dsi_bridge_struct.h>
#include <soc/mipi_dsi_host_struct.h>

// Declared here instead of including loop_stall.h: the sketch includes both,
// and the nested include reaches loop_stall.h by a second path, which GCC on
// Windows takes for another file (#pragma once does not hold, b643 build).
namespace loop_stall {
const char* currentStepName();
}  // namespace loop_stall

namespace dpi_underrun {

inline Burst burst;

// esp_timer task: keeps running while the loop task is blocked.
inline void poll(void*) {
  static uint32_t lines = 0;
  Sample sample;
  sample.underrun = MIPI_DSI_BRIDGE.int_raw.underrun_int_raw;
  if (sample.underrun) MIPI_DSI_BRIDGE.int_clr.underrun_int_clr = 1;
  // Reading the host's error registers clears them; nothing else reads them.
  sample.host0 = MIPI_DSI_HOST.int_st0.val;
  sample.host1 = MIPI_DSI_HOST.int_st1.val;
  sample.pll_unlocked = !MIPI_DSI_HOST.phy_status.phy_lock;
  if (!burst.poll(sample, millis(), loop_stall::currentStepName())) return;
  if (lines >= kMaxLines) return;
  ++lines;
  Serial.printf("[Display] DSI fault (blue flash): underrun=%u polls, host0=0x%08x host1=0x%08x pll_unlocked=%u, "
                "%u ms long, %u polls, at %u ms, loop step %s%s\n",
                static_cast<unsigned>(burst.underrun_hits), static_cast<unsigned>(burst.seen.host0),
                static_cast<unsigned>(burst.seen.host1), burst.seen.pll_unlocked ? 1u : 0u,
                static_cast<unsigned>(burst.last_ms - burst.first_ms + kPollMs),
                static_cast<unsigned>(burst.hits), static_cast<unsigned>(burst.first_ms),
                burst.step ? burst.step : "?", lines == kMaxLines ? " (last line, further faults not logged)" : "");
}

// After the DPI panel is running (BoardHAL::init).
inline void begin() {
  static esp_timer_handle_t timer = nullptr;
  if (timer) return;
  // ESP-IDF's bridge interrupt would clear the bit first and print to the ROM
  // console only; without it the raw bit still sets and the poll clears it.
  MIPI_DSI_BRIDGE.int_ena.underrun_int_ena = 0;
  MIPI_DSI_BRIDGE.int_clr.underrun_int_clr = 1;
  // Errors of the panel's start-up commands are not a flash: read them away.
  const uint32_t boot0 = MIPI_DSI_HOST.int_st0.val;
  const uint32_t boot1 = MIPI_DSI_HOST.int_st1.val;
  esp_timer_create_args_t args = {};
  args.callback = &poll;
  args.dispatch_method = ESP_TIMER_TASK;
  args.name = "dpi_underrun";
  args.skip_unhandled_events = true;
  esp_err_t err = esp_timer_create(&args, &timer);
  if (err == ESP_OK) err = esp_timer_start_periodic(timer, kPollMs * 1000ULL);
  if (err != ESP_OK) {
    Serial.printf("[Display] DPI underrun watch unavailable: %s\n", esp_err_to_name(err));
    return;
  }
  Serial.printf("[Display] DPI underrun watch active (poll %u ms), DSI host errors since the start: host0=0x%08x host1=0x%08x\n",
                static_cast<unsigned>(kPollMs), static_cast<unsigned>(boot0), static_cast<unsigned>(boot1));
}

}  // namespace dpi_underrun

#else

namespace dpi_underrun {
inline void begin() {}
}  // namespace dpi_underrun

#endif
