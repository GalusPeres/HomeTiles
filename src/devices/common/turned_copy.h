#pragma once

#include <stdint.h>

// Copies a picture turned by 180 degrees, two pixels at a time. A panel
// mounted upside down gets every band this way: `first` is the place of the
// band's first pixel (the lower right one), rows and pixels run towards lower
// addresses. The GFX library moves single pixels, about ten CPU cycles each.
// Only pixels that differ are written, as in changed_copy.h.
namespace turned_copy {

typedef uint32_t __attribute__((__may_alias__)) Pair;

// The core builds for size; this loop runs for every pixel shown.
#if defined(__GNUC__) && !defined(__clang__)
__attribute__((optimize("O2")))
#endif
inline void copy_180(uint16_t* first, int32_t stride, const uint16_t* source, int32_t w, int32_t h) {
  for (; h > 0; --h, first -= stride, source += w) {
    uint16_t* to = first + 1;  // one past the pixel written next
    const uint16_t* from = source;
    int32_t left = w;
    if ((reinterpret_cast<uintptr_t>(to) & 2U) && left > 0) {
      *--to = *from++;
      --left;
    }
    Pair* pairs = reinterpret_cast<Pair*>(to);
    int32_t count = left >> 1;
    if (!(reinterpret_cast<uintptr_t>(from) & 2U)) {
      const Pair* in = reinterpret_cast<const Pair*>(from);
      for (; count >= 4; count -= 4, in += 4, pairs -= 4) {
        uint32_t a = in[0], b = in[1], c = in[2], d = in[3];
        a = (a >> 16) | (a << 16);
        b = (b >> 16) | (b << 16);
        c = (c >> 16) | (c << 16);
        d = (d >> 16) | (d << 16);
        if (((pairs[-1] ^ a) | (pairs[-2] ^ b) | (pairs[-3] ^ c) | (pairs[-4] ^ d)) == 0) continue;
        pairs[-1] = a;
        pairs[-2] = b;
        pairs[-3] = c;
        pairs[-4] = d;
      }
      for (; count > 0; --count) {
        const uint32_t a = *in++;
        *--pairs = (a >> 16) | (a << 16);
      }
    } else if (count > 0) {
      // The source starts in the middle of a word: every pair is the upper
      // half of one word and the lower half of the next.
      const Pair* in = reinterpret_cast<const Pair*>(from - 1);
      uint32_t before = *in++;
      for (; count > 0; --count) {
        const uint32_t next = *in++;
        *--pairs = (before & 0xFFFF0000U) | (next & 0xFFFFU);
        before = next;
      }
    }
    if (left & 1) *(reinterpret_cast<uint16_t*>(pairs) - 1) = source[w - 1];
  }
}

}  // namespace turned_copy
