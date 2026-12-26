#pragma once

#include <stdint.h>

// One picture of a page slide, put together from two framebuffers without
// copying them: the panel's DMA reads the end of one and then the start of the
// other. The P4 panels stand upright inside and show the landscape UI turned
// by a quarter, so a step sideways is a step by whole framebuffer rows.
//
// The panel asks its DMA for bursts of 2048 bytes. A piece that ends in the
// middle of one has never been tried and could leave the panel waiting, so
// every piece here is a multiple of it: the burst over the seam comes from a
// small buffer that holds the last bytes of one picture and the first of the
// other.
namespace p4_dsi_slide {

constexpr uint32_t kBurstBytes = 2048;

struct Piece {
  const uint8_t* from;
  uint32_t bytes;
};

struct Frame {
  Piece pieces[3];
  uint32_t count;
};

// The picture's first `of_first` bytes from `first`, the rest from `second`.
// frame_bytes is a multiple of kBurstBytes. `copy(to, from, bytes)` fills the
// seam.
template <typename Copy>
__attribute__((always_inline)) inline Frame join(const uint8_t* first, uint32_t of_first, const uint8_t* second,
                                                 uint32_t frame_bytes, uint8_t* seam, Copy copy) {
  Frame frame = {};
  const uint32_t whole = of_first / kBurstBytes * kBurstBytes;
  if (whole) frame.pieces[frame.count++] = {first, whole};
  uint32_t of_second = 0;
  if (whole != of_first) {
    const uint32_t tail = of_first - whole;
    of_second = kBurstBytes - tail;
    copy(seam, first + whole, tail);
    copy(seam + tail, second, of_second);
    frame.pieces[frame.count++] = {seam, kBurstBytes};
  }
  const uint32_t rest = frame_bytes - whole - (of_second ? kBurstBytes : 0);
  if (rest) frame.pieces[frame.count++] = {second + of_second, rest};
  return frame;
}

// The picture starts `rows` rows into `first` and goes on with the start of
// `second`. 0 <= rows < its rows.
template <typename Copy>
__attribute__((always_inline)) inline Frame compose(const uint8_t* first, const uint8_t* second, uint32_t rows,
                                                    uint32_t row_bytes, uint32_t frame_bytes, uint8_t* seam,
                                                    Copy copy) {
  return join(first + rows * row_bytes, frame_bytes - rows * row_bytes, second, frame_bytes, seam, copy);
}

// The same moved rows of a page that is pushed off the new one, which lies
// still under it: up in the framebuffer (`up`, its first rows go) or down.
template <typename Copy>
__attribute__((always_inline)) inline Frame uncover(const uint8_t* page, const uint8_t* under, bool up, uint32_t rows,
                                                    uint32_t row_bytes, uint32_t frame_bytes, uint8_t* seam, Copy copy) {
  const uint32_t moved = rows * row_bytes;
  if (up) return join(page + moved, frame_bytes - moved, under + (frame_bytes - moved), frame_bytes, seam, copy);
  return join(under, moved, page, frame_bytes, seam, copy);
}

}  // namespace p4_dsi_slide
