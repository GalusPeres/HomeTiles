#pragma once

#include <stddef.h>
#include <stdint.h>

// The Bridge's pictures decoded beside the display, on the chips without the
// P4's JPEG hardware. The loop that draws and reads the touch did it itself: a
// new cover or vacuum map held the S3 for about 100 ms, whatever the finger
// did (S3 logs 2026-12-23: 308 px in 96 ms, a page with a cover 147 ms). A
// small task on the other core takes one picture at a time now.
namespace picture_decoder {

struct Picture {
  uint16_t* pixels = nullptr;  // RGB565, free() them; nullptr: not decoded
  uint16_t width = 0;
  uint16_t height = 0;
  uint32_t took_ms = 0;
};

// Loop task: starts decoding `jpeg`, whose bytes stay as they are until
// finished(). `native`: the pixels in the CPU's byte order, else swapped as
// the covers take them. False: busy, or this chip decodes in the loop.
bool start(const uint8_t* jpeg, size_t length, bool native);
// Whether a started picture is still under way or waits to be taken.
bool busy();
// Loop task: true once the started picture is done.
bool finished(Picture& out);

}  // namespace picture_decoder
