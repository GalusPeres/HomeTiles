#pragma once
// The Raspberry Pi's video block as a JPEG decoder (platform/src/jpeg_hardware.cpp).
#include <stddef.h>
#include <stdint.h>

struct HtJpegJob {
  const uint8_t* data;
  size_t length;
  int width, height;   // of the picture
  uint16_t* out;       // RGB565, rows of `stride` pixels
  int stride, rows;    // padded to whole blocks, as the caller expects them
  bool swapped;        // bytes of every pixel exchanged
};

// Worth trying for this picture? False once the block is missing or not better.
bool ht_jpeg_hardware_wanted(int width, int height);
// Decodes it. Until the block has proven itself (right picture, less work for
// the processor), the result goes to a buffer of its own and is compared with
// job.out, which the software filled in `software_us` of processor time; `out`
// is then left alone and false returned.
bool ht_jpeg_hardware_decode(const HtJpegJob& job, uint32_t software_us);
bool ht_jpeg_hardware_proven();
