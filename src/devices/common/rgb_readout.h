#pragma once

#include <Arduino.h>
#include <esp_attr.h>
#include <esp_timer.h>

#include <cstdint>
#include <initializer_list>

#include "src/core/display/frame_pace.h"
#include "src/devices/common/interrupt_time.h"

// An RGB panel reads the framebuffer from the top row to the bottom one, all
// the time. The graph's cursor is a line 240 rows high: written while the
// read-out was inside those rows, it stood in two or three pieces at
// different places for a whole picture (Guition S3, slow motion video
// 2026-12-23, like stairs). So the pieces of a paced frame (drag_frames.h) are
// written while the read-out is elsewhere, like the P4 boards' small areas
// (p4_dsi_readout.h).
namespace rgb_readout {

// Lines of one frame, the blanking included; `blank` of them come between a
// frame's end and its first row.
struct Lines {
  uint32_t all = 0;
  uint32_t blank = 0;
  // Behind bounce buffers the CPU reads that many rows at a time.
  uint32_t chunk = 1;
};

// Such a panel is read two buffers ahead of the glass: a frame's last rows
// while two buffers of it are still to be shown, the next one's first two in
// between, and from the third on each as the one before the last is out.
inline Lines bounce_lines(uint32_t all, uint32_t rows, uint32_t chunk) { return {all, all - rows + chunk, chunk}; }

constexpr uint32_t kMarginUs = 250;

// Microseconds until rows first..last can be written within copy_us without
// the read-out inside them. phase_us: since the last frame ended.
inline uint32_t wait_us(uint32_t phase_us, uint32_t period_us, Lines lines, uint32_t first_row, uint32_t last_row,
                        uint32_t copy_us) {
  if (period_us == 0 || lines.all == 0 || last_row < first_row) return 0;
  uint32_t enters_line = lines.blank + first_row;
  if (lines.chunk > 1) {
    enters_line = first_row < 2 * lines.chunk ? 0 : enters_line - first_row % lines.chunk;
    last_row += lines.chunk - 1 - last_row % lines.chunk;
  }
  const uint32_t in_frame_us = phase_us % period_us;
  const uint32_t enters_us = static_cast<uint32_t>(static_cast<uint64_t>(enters_line) * period_us / lines.all);
  const uint32_t leaves_us = static_cast<uint32_t>(static_cast<uint64_t>(lines.blank + last_row + 1) * period_us / lines.all) + kMarginUs;
  if (in_frame_us >= leaves_us) {
    // Past the rows: until the next frame reaches them.
    if (period_us - in_frame_us + enters_us > copy_us + kMarginUs) return 0;
    return period_us - in_frame_us + leaves_us;
  }
  if (in_frame_us + copy_us + kMarginUs < enters_us) return 0;
  return leaves_us - in_frame_us;
}

// Microseconds until rows first..last can be written from the top in copy_us:
// behind the read-out all the way down and out of its way before it comes back.
// For a block too high for wait_us(), a camera's picture; the CPU writes a row
// about as fast as the panel reads one. `together` rows leave the CPU's cache at
// some moment between the first one's writing and the last one's.
inline uint32_t wait_behind_us(uint32_t phase_us, uint32_t period_us, Lines lines, uint32_t first_row, uint32_t last_row,
                               uint32_t copy_us, uint32_t together) {
  if (period_us == 0 || lines.all == 0 || last_row < first_row) return 0;
  const uint32_t rows = last_row - first_row + 1;
  if (together < 1) together = 1;
  if (together > rows) together = rows;
  const auto at = [&](uint32_t line) { return static_cast<int32_t>(static_cast<uint64_t>(line) * period_us / lines.all); };
  const uint32_t reach = lines.chunk > 1 ? lines.chunk - 1 : 0;
  // A row's first and last moment under the read-out, whatever its place in a chunk.
  const auto enters = [&](uint32_t row) {
    return lines.chunk > 1 && row < 2 * lines.chunk ? 0 : at(lines.blank + row - reach);
  };
  const auto leaves = [&](uint32_t row) { return at(lines.blank + row + reach + 1); };
  const int32_t copy = static_cast<int32_t>(copy_us), period = static_cast<int32_t>(period_us);
  const int32_t margin = static_cast<int32_t>(kMarginUs);
  const int32_t piece = static_cast<int32_t>(static_cast<uint64_t>(copy_us) * together / rows);
  const int32_t behind_top = leaves(first_row + together - 1), behind_end = leaves(last_row) - copy + piece;
  const int32_t before_top = enters(first_row) - piece, before_end = enters(last_row - together + 1) - copy;
  const int32_t soonest = (behind_top > behind_end ? behind_top : behind_end) + margin;
  const int32_t latest = period + (before_top < before_end ? before_top : before_end) - margin;
  // Behind this frame's pass, or still behind the one before.
  const int32_t phase = static_cast<int32_t>(phase_us % period_us);
  for (const int32_t since : {phase, phase + period}) {
    if (since >= soonest && since <= latest) return 0;
  }
  return static_cast<uint32_t>(phase < soonest ? soonest - phase : soonest + period - phase);
}

// How long until the rows down to `last_row` are through for the last time.
// The panel was told to go over to another framebuffer: `passes` of the one
// before are still to end, the running one included (0: none). For whoever
// writes into it from the top, slower than the panel reads.
inline uint32_t last_pass_us(int32_t passes, uint32_t phase_us, uint32_t period_us, Lines lines, uint32_t last_row) {
  if (passes <= 0 || period_us == 0 || lines.all == 0) return 0;
  if (lines.chunk > 1) last_row += lines.chunk - 1 - last_row % lines.chunk;
  uint32_t past_us = static_cast<uint32_t>(static_cast<uint64_t>(lines.blank + last_row + 1) * period_us / lines.all) + kMarginUs;
  if (past_us > period_us) past_us = period_us;
  past_us += static_cast<uint32_t>(passes - 1) * period_us;
  return phase_us < past_us ? past_us - phase_us : 0;
}

// Right behind the switch to another framebuffer: how many times the one before
// still ends. The DMA has a frame's last piece, and with it the way to the next
// one, some rows ahead: so late the one before is sent once more.
constexpr uint32_t kFetchedUs = 1000;
inline uint32_t passes_to_go(uint32_t phase_us, uint32_t period_us) { return phase_us + kFetchedUs > period_us ? 2 : 1; }

inline volatile uint32_t g_frame_end_us = 0;
// Every frame's end is one more.
inline volatile uint32_t g_frames_ended = 0;
inline uint32_t g_period_us = 0;
inline Lines g_lines;
// Measured: rises at once, falls slowly.
inline uint32_t g_copy_ns_per_px = 160;

// A frame that redraws a quarter of the screen or more is put together over
// several pictures anyway; its bands go at once (area_join.cpp).
inline bool g_large_frame = false;
inline void noteFrame(uint32_t dirty_pixels, uint32_t screen_pixels) {
  g_large_frame = dirty_pixels >= screen_pixels / 4;
}

inline void setPanel(Lines lines, uint32_t period_us) {
  g_lines = lines;
  g_period_us = period_us;
}

// From the interrupt at the end of a frame's transfer.
inline void IRAM_ATTR noteFrameEnd(uint32_t now_us) {
  g_frame_end_us = now_us;
  g_frames_ended = g_frames_ended + 1;
}

// The pixel clock stood still for so long (rgb_pause.h).
inline void stood(uint32_t us) {
  if (g_frame_end_us) g_frame_end_us = g_frame_end_us + us;
}

inline void beforeWrite(int32_t first_row, int32_t rows, int32_t px) {
  if (!frame_pace::g_active || g_large_frame || first_row < 0 || rows <= 0 || px <= 0) return;
  frame_pace::g_lead.wrote(static_cast<uint32_t>(esp_timer_get_time()));
  const uint32_t phase_us = since_us(g_frame_end_us);
  if (g_frame_end_us == 0 || phase_us > 2 * g_period_us) return;
  const uint32_t wait = wait_us(phase_us, g_period_us, g_lines, static_cast<uint32_t>(first_row),
                                static_cast<uint32_t>(first_row + rows - 1),
                                static_cast<uint32_t>(static_cast<uint64_t>(px) * g_copy_ns_per_px / 1000));
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  static uint32_t writes = 0, waits = 0, waited_us = 0, longest_us = 0, report_ms = 0;
  ++writes;
  if (wait) {
    ++waits;
    waited_us += wait;
    if (wait > longest_us) longest_us = wait;
  }
#endif
  if (wait) {
    const uint32_t started_us = micros();
    // Most of it for the other tasks, the end exactly.
    if (wait > 3000) vTaskDelay(pdMS_TO_TICKS(wait / 1000 - 1));
    const uint32_t slept_us = micros() - started_us;
    if (slept_us < wait) delayMicroseconds(wait - slept_us);
  }
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  const uint32_t now_ms = millis();
  if (now_ms - report_ms < 5000) return;
  report_ms = now_ms;
  Serial.printf("[Display/S3] Paced writes: %lu, waited %lu (avg %lu us, max %lu us), copy %lu ns per px, lead %lu us\n",
                static_cast<unsigned long>(writes), static_cast<unsigned long>(waits),
                static_cast<unsigned long>(waits ? waited_us / waits : 0), static_cast<unsigned long>(longest_us),
                static_cast<unsigned long>(g_copy_ns_per_px), static_cast<unsigned long>(frame_pace::g_lead.us()));
  writes = waits = waited_us = longest_us = 0;
#endif
}

inline void afterWrite(int32_t px, uint32_t copy_us) {
  if (!frame_pace::g_active || px < 1000) return;
  const uint32_t ns = static_cast<uint32_t>(static_cast<uint64_t>(copy_us) * 1000 / static_cast<uint32_t>(px)) + 1;
  g_copy_ns_per_px = ns > g_copy_ns_per_px ? ns : (g_copy_ns_per_px * 7 + ns) / 8;
}

}  // namespace rgb_readout
