#pragma once

#include "src/devices/device_select.h"

#if defined(DEVICE_ESP32_S3_RGB_480)

#include <esp_lcd_panel_ops.h>

#include <cstddef>
#include <cstdint>

// The camera's full screen on the ESP32-S3 RGB panels (Device::displayBegin-
// FullFrames and its companions, #65). Every board has two framebuffers and
// needs the second one only for a moment (a page under the finger, a frame
// drawn out of sight). While the full screen shows, a picture is decoded into
// the one the panel does not send, then the panel goes over to it. Until
// v0.9.13 it was decoded into a buffer of its own, read from there by LVGL and
// written into the framebuffer: three ways through the PSRAM and 43 ms of the
// UI's core for every picture (log 2026-12-25).
//
// The UI is not kept, both framebuffers have the video. Whoever ends it has
// LVGL draw the screen anew. Everything here runs in the UI's loop.
namespace rgb_full_frames {

// What a board's display gives, all called in the loop.
struct Panel {
  esp_lcd_panel_handle_t handle = nullptr;
  uint16_t* framebuffers[2] = {nullptr, nullptr};
  int32_t width = 0;
  int32_t height = 0;
  // Nothing else has the framebuffers any more: a page is at rest, no frame is
  // drawn out of sight. False during a flash write.
  bool (*take)() = nullptr;
  // The framebuffer the panel shows, and that it is another one now.
  uint8_t (*shown)() = nullptr;
  void (*shows)(uint8_t framebuffer) = nullptr;
  // The UI draws into the framebuffer the panel shows and nothing moves it: no
  // page under the finger, no frame drawn out of sight, no flash write. A board
  // that draws every frame out of sight gives none.
  bool (*still)() = nullptr;
  // How the UI lies on the panel, in quarter turns clockwise.
  uint8_t (*quarters)() = nullptr;
};

// Once, with the display running.
void offer(const Panel& panel);

bool active();
// The panel may still send the picture before: which framebuffer it sends
// cannot be told.
bool switching();

bool info(uint16_t& width, uint16_t& height, uint16_t& turn_cw);
bool begin(bool keep_shown);
// The hidden framebuffer. The panel may still be sending it for the last time:
// let_pass() before anything is written into it.
uint16_t* acquire(size_t& bytes);
// Waits until the panel is through with the first rows of a picture that begins
// in this row of the frame, and returns for how long. A picture takes the
// decoder longer than the panel needs to send one, so from there on it stays
// behind the read-out.
constexpr int32_t kWholeFrame = 0x7FFF;
uint32_t let_pass(int32_t first_row);
bool submit();
void end();

// A picture of the camera's popup, straight into the framebuffer the panel
// shows, close behind its read-out: every picture on the glass is of one piece.
// LVGL drew it in strips over some 45 ms, two passes of the panel, so that most
// of them were mixed with the one before (calculated 2026-12-31; the user saw
// it as tearing). False: as before, by LVGL (a quarter turn, a page that moves).
struct Window {
  int32_t x = 0;
  int32_t y = 0;
  int32_t w = 0;
  int32_t h = 0;
  int32_t stride = 0;  // pixels per row of the picture
  const uint16_t* pixels = nullptr;
  uint32_t waited_us = 0;  // out: for the read-out
  uint32_t copied_us = 0;
};
bool show(Window& window);

}  // namespace rgb_full_frames

#endif  // DEVICE_ESP32_S3_RGB_480
