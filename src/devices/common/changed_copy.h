#pragma once

#include <stdint.h>
#include <string.h>

// Copies a drawn band into a framebuffer in PSRAM and writes only what is
// different there. On the ESP32-S3 every cache line of the framebuffer is
// fetched before it can be written and sent back afterwards; a full frame of
// the 480x480 panels took 27 to 37 ms for its 14400 lines, half of the whole
// frame (S3 b71 FrameProbe "flush"). Between two pages most of the screen is
// the same (the background, the tiles' own color): a line that is left alone
// has no way back, and the panel's DMA gets the PSRAM meanwhile.
namespace changed_copy {

typedef uint32_t __attribute__((__may_alias__)) Word;

// The core builds for size; this loop runs for every pixel shown.
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("O2")))
#endif
inline void row(uint16_t* to, const uint16_t* from, int32_t w) {
  if (w <= 0) return;
  // One of the two starts in the middle of a word: the library's own copy.
  if ((reinterpret_cast<uintptr_t>(to) ^ reinterpret_cast<uintptr_t>(from)) & 2U) {
    memcpy(to, from, static_cast<size_t>(w) * sizeof(uint16_t));
    return;
  }
  if (reinterpret_cast<uintptr_t>(to) & 2U) {
    if (*to != *from) *to = *from;
    ++to;
    ++from;
    --w;
  }
  Word* out = reinterpret_cast<Word*>(to);
  const Word* in = reinterpret_cast<const Word*>(from);
  int32_t words = w >> 1;
  for (; words >= 4; words -= 4, out += 4, in += 4) {
    const uint32_t a = in[0], b = in[1], c = in[2], d = in[3];
    if (((out[0] ^ a) | (out[1] ^ b) | (out[2] ^ c) | (out[3] ^ d)) == 0) continue;
    out[0] = a;
    out[1] = b;
    out[2] = c;
    out[3] = d;
  }
  for (; words > 0; --words, ++out, ++in) {
    const uint32_t a = *in;
    if (*out != a) *out = a;
  }
  if (w & 1) {
    uint16_t* const last = reinterpret_cast<uint16_t*>(out);
    const uint16_t pixel = *reinterpret_cast<const uint16_t*>(in);
    if (*last != pixel) *last = pixel;
  }
}

// `first` is the place of the band's first pixel, `stride` the framebuffer's
// pixels per row; the band's rows lie one behind the other.
inline void rows(uint16_t* first, int32_t stride, const uint16_t* from, int32_t w, int32_t h) {
  for (; h > 0; --h, first += stride, from += w) row(first, from, w);
}

}  // namespace changed_copy
