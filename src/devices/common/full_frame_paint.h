#pragma once

#include <stdint.h>

// How the camera's full screen starts and ends (Device::displayBeginFullFrames,
// displayEndFullFrames), the same for every board: device.cpp holds what the
// caller wants while the board does it.

namespace full_frame_paint {

using Paint = void (*)(uint16_t* pixels, void* context);

inline Paint g_paint = nullptr;
inline void* g_context = nullptr;
inline bool g_keep = false;

// Begin: what the panel shows stays until the first full frame. Otherwise black.
inline bool keep() { return g_keep; }

// End: the caller's picture into the UI as kept, the whole framebuffer, before
// it shows. Written by the CPU; the board writes its cache back. False: nothing
// was painted.
inline bool into(uint16_t* pixels) {
  if (!g_paint || !pixels) return false;
  g_paint(pixels, g_context);
  return true;
}

}  // namespace full_frame_paint
