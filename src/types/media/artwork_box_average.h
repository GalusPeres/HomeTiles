#pragma once

#include <stddef.h>
#include <stdint.h>

// A square RGB565 picture made smaller by averaging: every target pixel is
// the rounded mean of its box of source pixels (the Media popup's cover, the
// Vacuum map's copies). The P4 divides slowly: with the boxes' edges and
// three means divided for every target pixel, a 538 px copy of the 544 px
// map took 122 ms and a 158 px one 72 ms in the UI loop (V2 b684). Here the
// edges are stepped, every mean is a multiplication by a reciprocal, exact
// for the values that occur, and a box of one pixel is copied. The pixels
// are the same as divided (test-artwork-box-average.mjs).
namespace artwork_box_average {

// One axis' boxes in order: target pixel i covers the source pixels from
// floor(i * crop / side) up to floor((i + 1) * crop / side). For crop > side.
struct Steps {
  uint32_t whole;
  uint32_t rest;
  uint32_t side;
  uint32_t carry = 0;
  Steps(uint32_t crop, uint32_t side_) : whole(crop / side_), rest(crop % side_), side(side_) {}
  // The next box's length.
  uint32_t next() {
    carry += rest;
    if (carry < side) return whole;
    carry -= side;
    return whole + 1;
  }
};

// ceil(2^32 / d) for d >= 2: n / d == divide(n, reciprocal(d)) while
// n * d < 2^32.
inline uint32_t reciprocal(uint32_t d) {
  return static_cast<uint32_t>(((static_cast<uint64_t>(1) << 32) + d - 1) / d);
}
inline uint32_t divide(uint32_t n, uint32_t recip) {
  return static_cast<uint32_t>((static_cast<uint64_t>(n) * recip) >> 32);
}

// A box's channel sum plus half its pixel count is at most 63.5 times that
// count; below this count that times the count stays under 2^32.
constexpr uint32_t kExactBelow = 8192;

// kSwapped: the pixel's high byte comes first.
template <bool kSwapped>
inline void shrink_as(const uint8_t* origin, size_t stride, uint8_t* out, uint32_t crop, uint32_t side) {
  constexpr uint32_t kHigh = kSwapped ? 0 : 1;
  constexpr uint32_t kLow = 1 - kHigh;
  // The boxes are one of two lengths along each axis, one apart, so told
  // apart by their lowest bit: at most four pixel counts and reciprocals.
  uint32_t known_total[2][2] = {{0, 0}, {0, 0}};
  uint32_t known_recip[2][2] = {{0, 0}, {0, 0}};
  Steps down(crop, side);
  for (uint32_t y = 0; y < side; ++y) {
    const uint32_t rows = down.next();
    const uint8_t* box = origin;
    Steps across(crop, side);
    for (uint32_t x = 0; x < side; ++x, out += 2) {
      const uint32_t cols = across.next();
      const uint32_t total = rows * cols;
      if (total == 1) {
        out[0] = box[0];
        out[1] = box[1];
        box += 2;
        continue;
      }
      uint32_t r = 0, g = 0, b = 0;
      const uint8_t* line = box;
      for (uint32_t sy = 0; sy < rows; ++sy, line += stride) {
        const uint8_t* at = line;
        for (uint32_t sx = 0; sx < cols; ++sx, at += 2) {
          const uint32_t value = (static_cast<uint32_t>(at[kHigh]) << 8) | at[kLow];
          r += value >> 11;
          g += (value >> 5) & 0x3F;
          b += value & 0x1F;
        }
      }
      box += static_cast<size_t>(cols) * 2U;
      const uint32_t half = total / 2;
      uint32_t mean;
      if (total < kExactBelow) {
        uint32_t& known = known_total[rows & 1][cols & 1];
        uint32_t& recip = known_recip[rows & 1][cols & 1];
        if (known != total) {
          known = total;
          recip = reciprocal(total);
        }
        mean = (divide(r + half, recip) << 11) | (divide(g + half, recip) << 5) | divide(b + half, recip);
      } else {
        mean = (((r + half) / total) << 11) | (((g + half) / total) << 5) | ((b + half) / total);
      }
      out[kHigh] = static_cast<uint8_t>(mean >> 8);
      out[kLow] = static_cast<uint8_t>(mean);
    }
    origin += static_cast<size_t>(rows) * stride;
  }
}

// The square picture of crop x crop pixels at origin (rows stride bytes
// apart, the high byte first when swapped) averaged down to side x side
// pixels at out, in the same byte order. For crop > side > 0.
inline void shrink(const uint8_t* origin, size_t stride, uint8_t* out, uint32_t crop, uint32_t side, bool swapped) {
  if (swapped) {
    shrink_as<true>(origin, stride, out, crop, side);
  } else {
    shrink_as<false>(origin, stride, out, crop, side);
  }
}

}  // namespace artwork_box_average
