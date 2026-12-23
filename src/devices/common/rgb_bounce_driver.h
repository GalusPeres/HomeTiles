#pragma once

#include <stddef.h>
#include <stdint.h>

// Where ESP-IDF's RGB driver (6.1, esp_lcd_panel_rgb.c, esp_rgb_panel_t) keeps
// the number of its framebuffers and which one it shows. Nothing of it is
// public, so the place is found by the values around it, which are known from
// the configuration; a driver that holds something else is left alone. Pure,
// so a host test can lay the values out.
namespace rgb_bounce_driver {

struct Known {
  uintptr_t framebuffers[2] = {0, 0};
  size_t frame_bytes = 0;
  size_t bounce_bytes = 0;
  size_t burst_bytes = 0;
};

struct Place {
  volatile uint32_t* count = nullptr;  // num_fbs
  volatile uint8_t* shown = nullptr;   // cur_fb_index
};

constexpr uint32_t kDataLines = 16;    // data_width, and the framebuffer's bits per pixel
constexpr uint32_t kFramebuffers = 2;
constexpr int kWords = 64;             // both lie within the first 256 bytes

// `internal(word)`: a pointer into internal memory.
template <typename Internal>
bool find(void* panel, const Known& known, Internal internal, Place& place) {
  if (!panel || !known.framebuffers[0] || !known.framebuffers[1]) return false;
  auto* words = static_cast<uint32_t*>(panel);
  int count_at = -1, buffers_at = -1;
  for (int i = 0; i + 8 < kWords; ++i) {
    // data_width, num_fbs, in and out format, bits per pixel, burst size.
    if (count_at < 0 && words[i] == kDataLines && words[i + 1] == kFramebuffers && words[i + 2] == words[i + 3] &&
        words[i + 4] == kDataLines && words[i + 5] == known.burst_bytes) {
      count_at = i + 1;
    }
    if (buffers_at < 0 && words[i] == static_cast<uint32_t>(known.framebuffers[0]) &&
        words[i + 1] == static_cast<uint32_t>(known.framebuffers[1])) {
      buffers_at = i;
    }
  }
  if (count_at < 0 || buffers_at <= count_at || buffers_at + 8 > kWords) return false;
  // fbs[3], bounce_buffer[2], fb_size, bb_size, then both indices.
  const uint32_t* const after = words + buffers_at;
  if (after[2] != 0 || !internal(after[3]) || !internal(after[4]) || after[3] == after[4] ||
      after[5] != known.frame_bytes || after[6] != known.bounce_bytes) {
    return false;
  }
  auto* const index = reinterpret_cast<uint8_t*>(words + buffers_at + 7);
  if (index[0] > 1 || index[1] > 1) return false;
  place.count = words + count_at;
  place.shown = index;
  return true;
}

}  // namespace rgb_bounce_driver
