#pragma once

#include <stdint.h>

// What the camera's full screen starts and ends with (src/video/picture_fit.h):
// the last picture of the view that ends, painted into the framebuffer before
// the panel shows it. device.cpp holds the caller's painter while the board
// begins or ends its full frames; a board that finds none starts black.

namespace full_frame_paint {

using Paint = void (*)(uint16_t* pixels, void* context);

inline Paint g_paint = nullptr;
inline void* g_context = nullptr;

// Begin: `pixels` is where the board's full frames lie (displayFullFrameInfo's
// size), every one of them written. End: the UI as kept, the whole
// framebuffer. Written by the CPU; the board writes its cache back. False:
// nothing was painted.
inline bool into(uint16_t* pixels) {
  if (!g_paint || !pixels) return false;
  g_paint(pixels, g_context);
  return true;
}

}  // namespace full_frame_paint
