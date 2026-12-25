#pragma once

#include <stddef.h>
#include <stdint.h>

// What the CPU wrote into a framebuffer goes from its cache to the memory the
// panel reads. Every call for that costs about 3.7 us, whatever it covers (V2
// logs 2026-10-24: 30 calls fewer in a frame, 0.11 ms less), and the lines
// nobody wrote cost next to nothing (2026-12-16: 24 calls over 1.4 MB each
// within 2.6 ms, with the copies). On a panel the UI is turned on, one row of
// the panel is one column of the UI: a pressed 404x320 tile went out in 2,828
// calls, about 10 ms of the 42 ms until it lit up. So one call takes as many
// rows as lie within kMostBytes; it runs without interrupts, therefore not
// more (the V2 has used this size for small areas since b537).
namespace p4_dsi_writeback {

constexpr size_t kMostBytes = 64 * 1024;

// `write_back(first, bytes)` for all of the rectangle's rows. `stride`: the
// framebuffer's width in pixels.
template <typename WriteBack>
inline void rect(const uint16_t* framebuffer, size_t stride, int32_t x, int32_t y, int32_t w, int32_t h,
                 WriteBack write_back) {
  if (!framebuffer || stride == 0 || w <= 0 || h <= 0) return;
  const size_t row_bytes = static_cast<size_t>(w) * sizeof(uint16_t);
  const size_t stride_bytes = stride * sizeof(uint16_t);
  const int32_t rows =
      row_bytes >= kMostBytes ? 1 : static_cast<int32_t>((kMostBytes - row_bytes) / stride_bytes) + 1;
  for (int32_t row = 0; row < h; row += rows) {
    const size_t count = static_cast<size_t>(h - row < rows ? h - row : rows);
    write_back(framebuffer + static_cast<size_t>(y + row) * stride + static_cast<size_t>(x),
               (count - 1) * stride_bytes + row_bytes);
  }
}

}  // namespace p4_dsi_writeback
