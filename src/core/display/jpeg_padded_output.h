#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

// The ESP32-P4 JPEG decoder writes whole MCUs: every output row is the image
// width rounded up to the MCU width, and the output has the height rounded up
// to the MCU height (esp_driver_jpeg, jpeg_parse_marker.c: process_h and
// process_v from the first component's sampling factors times 8). Images of
// any size can use the hardware this way; the padding is cut off after
// decoding.
namespace jpeg_padded_output {

inline uint32_t align_up(uint32_t value, uint32_t step) {
  return (value + step - 1) / step * step;
}

// Moves the visible width x height pixels to the front of the buffer, one row
// after the other. Destination rows never pass their source rows, so the
// buffer is reused in place.
inline void crop_in_place(uint16_t* pixels, uint32_t stride, uint32_t width, uint32_t height) {
  if (!pixels || stride == width) return;
  for (uint32_t y = 1; y < height; ++y) {
    memmove(pixels + static_cast<size_t>(y) * width, pixels + static_cast<size_t>(y) * stride,
            static_cast<size_t>(width) * sizeof(uint16_t));
  }
}

// esp_driver_jpeg turns a picture away whose width times height is not
// divisible by 8 (jpeg_parse_marker.c, jpeg_parse_sof_marker: "Picture sizes
// not divisible by 8 are not supported") before it rounds both up to the MCU
// itself; the hardware only ever gets the rounded size (process_h,
// process_v). A 299x236 tile picture went to the software decoder for that
// check alone (V2 b684: 52-69 ms per picture in the UI loop).
inline bool driver_refuses(uint32_t width, uint32_t height) { return (width * height) % 8 != 0; }

// Where a baseline JPEG's frame header (SOF0) keeps its height: two bytes,
// big endian, followed by the width's two. 0 when the stream has no such
// header before its first scan. Walks the segments by their lengths, so a
// marker inside a thumbnail or a comment is never taken for it.
inline size_t frame_size_offset(const uint8_t* data, size_t len) {
  if (!data || len < 4 || data[0] != 0xFF || data[1] != 0xD8) return 0;
  size_t at = 2;
  while (at + 4 <= len) {
    if (data[at] != 0xFF) return 0;
    const uint8_t marker = data[at + 1];
    if (marker == 0xFF) {  // a fill byte before the marker
      ++at;
      continue;
    }
    if (marker == 0x00 || marker == 0xD9 || marker == 0xDA) return 0;  // no marker, the end, scan data
    if (marker == 0x01 || (marker >= 0xD0 && marker <= 0xD8)) {  // markers without a length
      at += 2;
      continue;
    }
    const size_t length = (static_cast<size_t>(data[at + 2]) << 8) | data[at + 3];
    if (length < 2 || at + 2 + length > len) return 0;
    if (marker == 0xC0) return length >= 7 ? at + 5 : 0;  // Lf(2) P(1) Y(2) X(2)
    at += 2 + length;
  }
  return 0;
}

// Declares the MCU-padded size in a copy's frame header. The entropy-coded
// data holds whole MCUs either way and their number stays the same, so the
// stream is the same picture with its padding as part of it; the padding is
// cut off after decoding as for every other size. False when the header
// found does not hold width x height (another header than the driver read).
inline bool declare_padded_size(uint8_t* copy, size_t len, uint32_t width, uint32_t height, uint32_t padded_w,
                                uint32_t padded_h) {
  const size_t at = frame_size_offset(copy, len);
  if (!at || padded_w > 0xFFFF || padded_h > 0xFFFF) return false;
  if (((static_cast<uint32_t>(copy[at]) << 8) | copy[at + 1]) != height ||
      ((static_cast<uint32_t>(copy[at + 2]) << 8) | copy[at + 3]) != width) {
    return false;
  }
  copy[at] = static_cast<uint8_t>(padded_h >> 8);
  copy[at + 1] = static_cast<uint8_t>(padded_h);
  copy[at + 2] = static_cast<uint8_t>(padded_w >> 8);
  copy[at + 3] = static_cast<uint8_t>(padded_w);
  return true;
}

}  // namespace jpeg_padded_output
