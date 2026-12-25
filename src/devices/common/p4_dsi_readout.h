#pragma once

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_timer.h>

#include <cstdint>

#include "src/core/display/frame_pace.h"
#include "src/devices/common/interrupt_time.h"
#include "src/devices/common/p4_dsi_refresh_sync.h"

// Every P4 panel reads its framebuffer row by row, 60 times a second, while
// the UI writes small areas straight into it. A write the read-out crosses
// shows for one panel frame as two pictures side by side: a strip ahead of a
// quickly dragged slider (V2 videos 2026-12-09). The V2's test builds waited
// for the read-out since b751-b753 and the strips were gone; every P4 board
// does it now (user 2026-12-10: the improvements belong on every device).
//
// A driver notes each refresh in its refresh-done interrupt (noteRefresh) and
// tells the panel's framebuffer rows once (setPanelRows). A narrow area it
// writes with the CPU waits before the copy (beforeWrite) and reports the
// time the copy and its write-back took (afterWrite). The shared presenter
// does the same for the upright layout's writes. Full-width bands go at once.
namespace p4_dsi_readout {

// The PPA's band width: wider areas are the bands of a whole frame, narrower
// ones what a dragged control draws (the V2's CPU path).
constexpr int32_t kNarrowWidth = 600;
constexpr uint32_t kLongestWaitUs = 8000;

inline volatile uint32_t g_last_refresh_us = 0;
inline volatile uint32_t g_refresh_period_us = 0;
inline uint32_t g_panel_rows = 0;
// Measured, not assumed: rises at once, falls slowly, so a copy that took
// longer is never cut short.
inline uint32_t g_copy_us_per_row = 40;

inline void setPanelRows(uint32_t rows) { g_panel_rows = rows; }

// A frame that redraws a quarter of the screen or more (an opening popup, a
// page) takes several panel frames to draw, so its picture is put together
// over those frames whether a piece waits or not. Its narrow pieces (the
// popup's corners and shadow strips, the released tile) go at once: waiting
// for each cost 8-17 ms of every popup opening (V2 b842: flush 12-22 ms
// opening against 4.5 ms closing, 664000 px both). Noted when LVGL starts a
// frame (area_join.cpp).
inline bool g_large_frame = false;
// A frame of more than two bands (area_join.cpp's pixels, 40 KB of RGB565 a
// band) without a dragged control: a tile lights up under the finger, nothing
// in it moves. Its bands reach the panel over several of its frames either
// way, and each of them lies on the same rows where the UI is turned, so each
// waited again: 5 to 9 ms of the 42 ms a 404x320 tile took to light up (V2
// b41, reckoned with the wait below).
constexpr uint32_t kTwoBands = 2 * 20480;
inline bool g_many_bands = false;
inline void noteFrame(uint32_t dirty_pixels, uint32_t screen_pixels) {
  g_large_frame = dirty_pixels >= screen_pixels / 4;
  g_many_bands = dirty_pixels > kTwoBands;
}

// From the driver's refresh-done interrupt.
inline void IRAM_ATTR noteRefresh() {
  const uint32_t now_us = static_cast<uint32_t>(esp_timer_get_time());
  const uint32_t period_us = now_us - g_last_refresh_us;
  if (period_us > 10000 && period_us < 30000) g_refresh_period_us = period_us;
  g_last_refresh_us = now_us;
}

// A narrow area: narrower than the PPA's band and than the panel's width.
inline bool narrow(int32_t width, int32_t panel_width) {
  return width < (panel_width < kNarrowWidth ? panel_width : kNarrowWidth);
}

// Waits until the read-out is clear of framebuffer rows first_row and the
// rows after it (Presenter::BeforeWrite). Nothing is known yet: no wait.
inline void beforeWrite(int32_t first_row, int32_t rows) {
  if (g_large_frame || (g_many_bands && !frame_pace::g_active)) return;
  if (frame_pace::g_active) frame_pace::g_lead.wrote(static_cast<uint32_t>(esp_timer_get_time()));
  const uint32_t period_us = g_refresh_period_us;
  const uint32_t phase_us = since_us(g_last_refresh_us);
  if (period_us == 0 || g_panel_rows == 0 || phase_us > 2 * period_us || first_row < 0 || rows <= 0) return;
  const uint32_t wait_us = p4_dsi_refresh_sync::wait_before_copy_us(
      phase_us, period_us, g_panel_rows, static_cast<uint32_t>(first_row),
      static_cast<uint32_t>(first_row + rows - 1), static_cast<uint32_t>(rows) * g_copy_us_per_row);
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  static uint32_t copies = 0, waits = 0, skipped = 0, waited_us = 0, longest_us = 0, report_ms = 0;
  ++copies;
  if (wait_us > kLongestWaitUs) ++skipped;
  else if (wait_us > 0) {
    ++waits;
    waited_us += wait_us;
    if (wait_us > longest_us) longest_us = wait_us;
  }
#endif
  if (wait_us > 0 && wait_us <= kLongestWaitUs) delayMicroseconds(wait_us);
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  // Measurement, test builds only: how often and how long it waited.
  const uint32_t now_ms = millis();
  if (now_ms - report_ms < 5000) return;
  report_ms = now_ms;
  Serial.printf("[Display] Small writes: %lu, waited %lu (avg %lu us, max %lu us), too long %lu, copy %lu us per row, frame %lu us\n",
                static_cast<unsigned long>(copies), static_cast<unsigned long>(waits),
                static_cast<unsigned long>(waits ? waited_us / waits : 0), static_cast<unsigned long>(longest_us),
                static_cast<unsigned long>(skipped), static_cast<unsigned long>(g_copy_us_per_row),
                static_cast<unsigned long>(period_us));
  copies = waits = skipped = waited_us = longest_us = 0;
#endif
}

// The time a copy and its write-back took (Presenter::AfterWrite).
inline void afterWrite(int32_t rows, uint32_t copy_us) {
  if (rows <= 0) return;
  const uint32_t per_row = copy_us / static_cast<uint32_t>(rows) + 1;
  g_copy_us_per_row = per_row > g_copy_us_per_row ? per_row : (g_copy_us_per_row * 7 + per_row) / 8;
}

}  // namespace p4_dsi_readout
