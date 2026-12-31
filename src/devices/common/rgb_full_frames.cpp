#include "src/devices/common/rgb_full_frames.h"

#if defined(DEVICE_ESP32_S3_RGB_480)

#include <Arduino.h>
#include <rom/cache.h>

#include <cstring>

#include "src/devices/common/interrupt_time.h"
#include "src/devices/common/rgb_readout.h"
#include "src/devices/common/turned_copy.h"

namespace rgb_full_frames {
namespace {

Panel g_panel;
bool g_active = false;
uint8_t g_drawn = 2;  // the framebuffer handed out, 2: none
// The pictures the panel had sent when it is through with the one before.
uint32_t g_left_at = 0;
bool g_rim_black[2] = {false, false};

// The Bridge sends sizes in steps of 16 (camera_stream.py), the frame lies in
// the middle of the panel's rows.
int32_t rows() { return g_panel.height / 16 * 16; }
int32_t top() { return (g_panel.height - rows()) / 2; }
size_t row_bytes() { return static_cast<size_t>(g_panel.width) * sizeof(uint16_t); }

int32_t passes_left() { return static_cast<int32_t>(g_left_at - rgb_readout::g_frames_ended); }

// Until the panel is through with the rows down to `last_row`.
void wait_for_rows(int32_t last_row) {
  // A stopped or paused stream sends nothing: never longer than that.
  const uint32_t started_us = micros();
  const uint32_t longest_us = 3U * rgb_readout::g_period_us + 1000U;
  for (;;) {
    const uint32_t wait_us = rgb_readout::last_pass_us(passes_left(), since_us(rgb_readout::g_frame_end_us),
                                                       rgb_readout::g_period_us, rgb_readout::g_lines,
                                                       static_cast<uint32_t>(last_row));
    if (!wait_us || micros() - started_us > longest_us) return;
    if (wait_us > 2000U) {
      vTaskDelay(pdMS_TO_TICKS(wait_us / 1000U - 1U));
    } else {
      delayMicroseconds(wait_us < 200U ? wait_us : 200U);
    }
  }
}

}  // namespace

void offer(const Panel& panel) { g_panel = panel; }

bool active() { return g_active; }

bool switching() { return g_active && passes_left() > 0; }

bool info(uint16_t& width, uint16_t& height, uint16_t& turn_cw) {
  if (!g_panel.handle || !rgb_readout::g_period_us) return false;
  width = static_cast<uint16_t>(g_panel.width);
  height = static_cast<uint16_t>(rows());
  turn_cw = static_cast<uint16_t>((g_panel.quarters() & 3U) * 90U);
  return true;
}

bool begin(bool keep_shown) {
  if (g_active) return true;
  if (!g_panel.handle || !rgb_readout::g_period_us || !g_panel.take()) return false;
  g_active = true;
  g_drawn = 2;
  g_left_at = rgb_readout::g_frames_ended;
  g_rim_black[0] = g_rim_black[1] = false;
  if (!keep_shown) {
    size_t bytes = 0;
    if (uint16_t* const frame = acquire(bytes)) {
      let_pass(kWholeFrame);
      std::memset(frame, 0, bytes);
      submit();
    }
  }
  Serial.printf("[Display/S3] Full screen: both framebuffers for the video, %s\n",
                keep_shown ? "the UI on screen until its first picture" : "screen black");
  return true;
}

uint16_t* acquire(size_t& bytes) {
  bytes = 0;
  if (!g_active) return nullptr;
  g_drawn = g_panel.shown() ^ 1U;
  uint16_t* const framebuffer = g_panel.framebuffers[g_drawn];
  if (!g_rim_black[g_drawn] && rows() < g_panel.height) {
    // The rows the frames do not cover, faster than the panel reads.
    let_pass(kWholeFrame);
    const int32_t below = g_panel.height - top() - rows();
    std::memset(framebuffer, 0, static_cast<size_t>(top()) * row_bytes());
    std::memset(framebuffer + static_cast<size_t>(top() + rows()) * g_panel.width, 0,
                static_cast<size_t>(below) * row_bytes());
    g_rim_black[g_drawn] = true;
  }
  bytes = static_cast<size_t>(rows()) * row_bytes();
  return framebuffer + static_cast<size_t>(top()) * g_panel.width;
}

uint32_t let_pass(int32_t first_row) {
  if (!g_active || first_row < 0) return 0;
  const uint32_t started_us = micros();
  // The decoder's first piece is 16 rows high, the read-out has to be below it.
  const int32_t last_row = top() + first_row + 15;
  wait_for_rows(last_row < g_panel.height ? last_row : g_panel.height - 1);
  return micros() - started_us;
}

bool submit() {
  if (!g_active || g_drawn > 1) return false;
  const uint8_t next = g_drawn;
  g_drawn = 2;
  uint16_t* const framebuffer = g_panel.framebuffers[next];
  // Before the switch: the driver writes back only behind it, and the panel
  // could send what still lies in the cache.
  Cache_WriteBack_Addr(reinterpret_cast<uint32_t>(framebuffer), static_cast<uint32_t>(g_panel.height * row_bytes()));
  if (esp_lcd_panel_draw_bitmap(g_panel.handle, 0, 0, g_panel.width, g_panel.height, framebuffer) != ESP_OK) return false;
  g_left_at = rgb_readout::g_frames_ended +
              rgb_readout::passes_to_go(since_us(rgb_readout::g_frame_end_us), rgb_readout::g_period_us);
  g_panel.shows(next);
  return true;
}

bool show(Window& window) {
  // Measured: rises at once, falls slowly.
  static uint32_t ns_per_px = 130;
  // So many rows go to the PSRAM together, well before the panel comes back.
  constexpr int32_t kRowsAtOnce = 8;
  const int32_t w = window.w, h = window.h;
  if (g_active || !g_panel.handle || !g_panel.still || !g_panel.still() || !rgb_readout::g_period_us) return false;
  const uint8_t quarters = g_panel.quarters() & 3U;
  if ((quarters & 1U) || !window.pixels || window.x < 0 || window.y < 0 || w <= 0 || h <= 0 || window.stride < w ||
      window.x + w > g_panel.width || window.y + h > g_panel.height) {
    return false;
  }
  const bool turned = quarters == 2;
  const int32_t left = turned ? g_panel.width - window.x - w : window.x;
  const int32_t first_row = turned ? g_panel.height - window.y - h : window.y;
  uint16_t* const top = g_panel.framebuffers[g_panel.shown()] + static_cast<size_t>(first_row) * g_panel.width;

  const uint32_t asked_us = micros();
  const uint32_t copy_us = static_cast<uint32_t>(static_cast<uint64_t>(w * h) * ns_per_px / 1000U);
  // A stopped or paused stream has no read-out to wait for.
  if (const uint32_t phase_us = since_us(rgb_readout::g_frame_end_us);
      rgb_readout::g_frame_end_us && phase_us <= 2U * rgb_readout::g_period_us) {
    const uint32_t wait = rgb_readout::wait_behind_us(phase_us, rgb_readout::g_period_us, rgb_readout::g_lines,
                                                      static_cast<uint32_t>(first_row),
                                                      static_cast<uint32_t>(first_row + h - 1), copy_us, kRowsAtOnce);
    // Most of it for the other tasks, the end exactly.
    if (wait > 3000U) vTaskDelay(pdMS_TO_TICKS(wait / 1000U - 1U));
    const uint32_t slept_us = micros() - asked_us;
    if (slept_us < wait) delayMicroseconds(wait - slept_us);
  }
  const uint32_t started_us = micros();
  window.waited_us = started_us - asked_us;
  for (int32_t row = 0; row < h; row += kRowsAtOnce) {
    const int32_t rows = h - row < kRowsAtOnce ? h - row : kRowsAtOnce;
    uint16_t* const to = top + static_cast<size_t>(row) * g_panel.width;
    for (int32_t r = 0; r < rows; ++r) {
      uint16_t* const line = to + static_cast<size_t>(r) * g_panel.width + left;
      if (turned) {
        turned_copy::copy_180(line + w - 1, g_panel.width, window.pixels + static_cast<size_t>(h - 1 - row - r) * window.stride, w, 1);
      } else {
        std::memcpy(line, window.pixels + static_cast<size_t>(row + r) * window.stride, static_cast<size_t>(w) * sizeof(uint16_t));
      }
    }
    Cache_WriteBack_Addr(reinterpret_cast<uint32_t>(to), static_cast<uint32_t>(rows * row_bytes()));
  }
  window.copied_us = micros() - started_us;
  const uint32_t ns = static_cast<uint32_t>(static_cast<uint64_t>(window.copied_us) * 1000U / static_cast<uint32_t>(w * h)) + 1U;
  ns_per_px = ns > ns_per_px ? ns : (ns_per_px * 7U + ns) / 8U;
  return true;
}

void end() {
  if (!g_active) return;
  // The UI draws into the hidden one next: all of it has to be off the panel.
  wait_for_rows(g_panel.height - 1);
  g_active = false;
  g_drawn = 2;
  Serial.println("[Display/S3] Full screen ended: the UI draws again");
}

}  // namespace rgb_full_frames

#endif  // DEVICE_ESP32_S3_RGB_480
