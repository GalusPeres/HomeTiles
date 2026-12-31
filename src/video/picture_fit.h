#pragma once

// One camera picture drawn in the size and the place of the panel's other view
// (popup, full screen), smoothed, so that it can stand there until that view's
// own first picture: 0.25 to 0.35 s on the S3 (user log 2026-12-25). Until b66
// the screen was black for that time, which showed at every change (user: "sehr
// nervig"). The still picture of b318 was given up in b321 because it missed the
// video's size by the PPA's 1/16 steps and stood for a second; here every pixel
// lies where the video puts it.
//
// Plain memory and arithmetic, no LVGL and no driver: tools/tests/devices/
// test-camera-switch-picture.mjs runs it. RGB565; both sides may lie turned
// clockwise in memory, as the panels keep their framebuffers.

#include <stddef.h>
#include <stdint.h>

namespace picture_fit {

struct Rect {
  int32_t x = 0;
  int32_t y = 0;
  int32_t w = 0;
  int32_t h = 0;
};

// How a picture lies in memory: its size as one looks at it, the pixels from
// one row in memory to the next, and its clockwise turn (0, 90, 180, 270).
struct Plane {
  int32_t w = 0;
  int32_t h = 0;
  int32_t stride = 0;
  uint16_t turn = 0;
};

// The place in memory of the upright pixel (x, y): first + x * across + y * down.
struct Walk {
  int32_t first = 0;
  int32_t across = 0;
  int32_t down = 0;
};

inline Walk walk(const Plane& plane) {
  switch (plane.turn) {
    case 90: return {plane.h - 1, plane.stride, -1};
    case 180: return {(plane.h - 1) * plane.stride + plane.w - 1, -1, -plane.stride};
    case 270: return {(plane.w - 1) * plane.stride, -plane.stride, 1};
    default: return {0, 1, plane.stride};
  }
}

// An upright area as it lies in memory.
inline Rect in_memory(const Plane& plane, const Rect& area) {
  if (plane.turn == 90) return {plane.h - area.y - area.h, area.x, area.h, area.w};
  if (plane.turn == 180) return {plane.w - area.x - area.w, plane.h - area.y - area.h, area.w, area.h};
  if (plane.turn == 270) return {area.y, plane.w - area.x - area.w, area.h, area.w};
  return area;
}

// Where the Bridge puts a picture of this shape in a full screen (FFmpeg:
// force_original_aspect_ratio=decrease, force_divisible_by=2, then pad). The
// popup's 16:9 frames are not exactly that (752 x 424): within the Bridge's own
// tolerance they stand for a 16:9 camera.
inline Rect contained(int32_t w, int32_t h, int32_t full_w, int32_t full_h) {
  if (w <= 0 || h <= 0 || full_w <= 0 || full_h <= 0) return {};
  const int32_t off = w * 9 - h * 16;
  if (off <= 16 && off >= -16) {
    w = 16;
    h = 9;
  }
  // To the nearest even number, as FFmpeg does (720 wide: 406 high, not 404).
  int32_t fit_w = (full_h * w + h) / (2 * h) * 2;
  int32_t fit_h = (full_w * h + w) / (2 * w) * 2;
  if (fit_w > full_w) fit_w = full_w;
  if (fit_h > full_h) fit_h = full_h;
  return {(full_w - fit_w) / 2 & ~1, (full_h - fit_h) / 2 & ~1, fit_w, fit_h};
}

// The part of `area` a popup of this shape shows (FFmpeg: increase, then crop).
inline Rect covered(const Rect& area, int32_t w, int32_t h) {
  Rect part = area;
  if (w <= 0 || h <= 0) return part;
  if (static_cast<int64_t>(area.w) * h > static_cast<int64_t>(area.h) * w) {
    part.w = static_cast<int32_t>((static_cast<int64_t>(area.h) * w + h / 2) / h);
  } else {
    part.h = static_cast<int32_t>((static_cast<int64_t>(area.w) * h + w / 2) / w);
  }
  if (part.w < 1) part.w = 1;
  if (part.h < 1) part.h = 1;
  part.x = area.x + (area.w - part.w) / 2;
  part.y = area.y + (area.h - part.h) / 2;
  return part;
}

namespace detail {

// Red, green and blue apart, each with room to be multiplied by 32.
constexpr uint32_t kApart = 0x07E0F81FU;
// These run for every pixel; firmware is built for size, which would make calls
// of them.
#define PICTURE_FIT_HOT __attribute__((always_inline)) inline
PICTURE_FIT_HOT uint32_t apart(uint16_t pixel) { return (pixel | static_cast<uint32_t>(pixel) << 16) & kApart; }
PICTURE_FIT_HOT uint16_t together(uint32_t pixel) { return static_cast<uint16_t>(pixel | pixel >> 16); }
PICTURE_FIT_HOT uint32_t between(uint32_t a, uint32_t b, uint32_t part) { return (a + (((b - a) * part) >> 5)) & kApart; }

struct Sample {
  int16_t at = 0;    // the source pixel
  int16_t next = 0;  // the one after it
  uint8_t part = 0;  // how much of that one, in 1/32
};

// The middle of pixel `i` of `count` in a row of `from` source pixels.
inline Sample sample(int32_t i, int32_t count, int32_t from) {
  int64_t place = static_cast<int64_t>(2 * i + 1) * from * 16 / count - 16;
  const int64_t last = static_cast<int64_t>(from - 1) * 32;
  if (place < 0) place = 0;
  if (place > last) place = last;
  Sample out;
  out.at = static_cast<int16_t>(place >> 5);
  out.part = static_cast<uint8_t>(place & 31);
  out.next = static_cast<int16_t>(out.at < from - 1 ? out.at + 1 : out.at);
  return out;
}

template <bool kSwapped>
PICTURE_FIT_HOT uint32_t read(const uint16_t* pixels, int32_t index) {
  const uint16_t pixel = pixels[index];
  return apart(kSwapped ? static_cast<uint16_t>(pixel << 8 | pixel >> 8) : pixel);
}

// One source row stretched to `count` pixels.
template <bool kSwapped>
inline void stretch(const uint16_t* pixels, int32_t step, const Sample* samples, int32_t count, uint32_t* line) {
  for (int32_t i = 0; i < count; ++i) {
    const Sample& one = samples[i];
    const uint32_t a = read<kSwapped>(pixels, one.at * step);
    line[i] = one.part ? between(a, read<kSwapped>(pixels, one.next * step), one.part) : a;
  }
}

// How many pixels at a row's end a round corner touches, `row` rows from the
// edge: also those it only mixes with the color beside it.
inline int32_t corner_inset(int32_t row, int32_t radius) {
  if (row >= radius) return 0;
  const int32_t up = radius - row;
  int32_t inset = 0;
  while ((radius - inset) * (radius - inset) + up * up > radius * radius) ++inset;
  return inset;
}

#undef PICTURE_FIT_HOT
}  // namespace detail

// What draw() needs beside the pictures, for the longer side of `to_area`.
inline size_t work_bytes(const Rect& to_area) {
  const size_t longer = static_cast<size_t>(to_area.w > to_area.h ? to_area.w : to_area.h);
  return longer * (sizeof(detail::Sample) + 2 * sizeof(uint32_t)) + 16;
}

// Black where `area` of the picture is not (the bars beside it).
inline void clear_around(uint16_t* to, const Plane& plane, const Rect& area) {
  const bool lies = plane.turn == 90 || plane.turn == 270;
  const int32_t rows = lies ? plane.w : plane.h;
  const int32_t row_pixels = lies ? plane.h : plane.w;
  const Rect in = in_memory(plane, area);
  for (int32_t row = 0; row < rows; ++row) {
    uint16_t* const pixels = to + static_cast<size_t>(row) * plane.stride;
    const bool beside = row >= in.y && row < in.y + in.h;
    const int32_t left = beside ? in.x : row_pixels;
    for (int32_t i = 0; i < left; ++i) pixels[i] = 0;
    for (int32_t i = beside ? in.x + in.w : row_pixels; i < row_pixels; ++i) pixels[i] = 0;
  }
}

// `from_area` of one picture into `to_area` of the other. `swapped`: the source
// has its bytes swapped (LVGL's RGB565_SWAPPED); the result never has. `corner`:
// the source area's round corners, painted over with the popup's color, take the
// picture's own pixels beside them. `work`: work_bytes(), 4-byte aligned.
inline bool draw(const uint16_t* from, const Plane& from_plane, const Rect& from_area, bool swapped, int32_t corner,
                 uint16_t* to, const Plane& to_plane, const Rect& to_area, void* work) {
  using namespace detail;
  if (!from || !to || !work || from_area.w <= 0 || from_area.h <= 0 || to_area.w <= 0 || to_area.h <= 0 ||
      from_area.x < 0 || from_area.y < 0 || from_area.x + from_area.w > from_plane.w ||
      from_area.y + from_area.h > from_plane.h || to_area.x < 0 || to_area.y < 0 ||
      to_area.x + to_area.w > to_plane.w || to_area.y + to_area.h > to_plane.h) {
    return false;
  }
  const Walk source = walk(from_plane);
  const Walk target = walk(to_plane);
  // The target is written as it lies in memory, row after row; along such a row
  // runs the upright picture's x, or its y where it lies on its side.
  const bool across = target.across == 1 || target.across == -1;
  const int32_t in_count = across ? to_area.w : to_area.h;
  const int32_t out_count = across ? to_area.h : to_area.w;
  const int32_t in_from = across ? from_area.w : from_area.h;
  const int32_t out_from = across ? from_area.h : from_area.w;
  const int32_t in_step = across ? source.across : source.down;
  const int32_t out_step = across ? source.down : source.across;
  const bool in_back = (across ? target.across : target.down) < 0;
  const bool out_back = (across ? target.down : target.across) < 0;
  const uint16_t* const first = from + source.first + from_area.x * source.across + from_area.y * source.down;
  // The memory's first row and pixel of the target area.
  int32_t start = target.first + to_area.x * target.across + to_area.y * target.down;
  if (in_back) start -= in_count - 1;
  const int32_t row_step = across ? target.down : target.across;  // as one looks, may go up
  if (out_back) start += row_step * (out_count - 1);
  const int32_t to_stride = row_step < 0 ? -row_step : row_step;

  if (in_count == in_from && out_count == out_from && corner <= 0) {
    // The same size: only turned.
    const int32_t begin = in_back ? (in_count - 1) * in_step : 0;
    const int32_t step = in_back ? -in_step : in_step;
    for (int32_t row = 0; row < out_count; ++row) {
      const uint16_t* pixel = first + (out_back ? out_count - 1 - row : row) * out_step + begin;
      uint16_t* const out = to + start + row * to_stride;
      if (swapped) {
        for (int32_t i = 0; i < in_count; ++i, pixel += step) out[i] = static_cast<uint16_t>(*pixel << 8 | *pixel >> 8);
      } else {
        for (int32_t i = 0; i < in_count; ++i, pixel += step) out[i] = *pixel;
      }
    }
    return true;
  }

  uint32_t* lines[2] = {static_cast<uint32_t*>(work), static_cast<uint32_t*>(work) + in_count};
  Sample* const samples = reinterpret_cast<Sample*>(lines[1] + in_count);
  int32_t held[2] = {-1, -1};
  for (int32_t i = 0; i < in_count; ++i) samples[i] = sample(in_back ? in_count - 1 - i : i, in_count, in_from);

  // One source row along the target's rows, stretched.
  const auto stretch_row = [&](int32_t row, uint32_t* line) {
    const uint16_t* const pixels = first + row * out_step;
    if (swapped) stretch<true>(pixels, in_step, samples, in_count, line);
    else stretch<false>(pixels, in_step, samples, in_count, line);
    const int32_t inset = corner_inset(row < out_from - 1 - row ? row : out_from - 1 - row, corner);
    if (inset <= 0 || 2 * inset >= in_from) return;
    const int32_t low_at = inset * in_step;
    const int32_t high_at = (in_from - 1 - inset) * in_step;
    const uint32_t low = swapped ? read<true>(pixels, low_at) : read<false>(pixels, low_at);
    const uint32_t high = swapped ? read<true>(pixels, high_at) : read<false>(pixels, high_at);
    for (int32_t i = 0; i < in_count; ++i) {
      if (samples[i].at < inset) line[i] = low;
      else if (samples[i].next > in_from - 1 - inset) line[i] = high;
    }
  };
  // The line of a source row: kept, or in place of the one `beside` does not name.
  const auto line_of = [&](int32_t row, int32_t beside) {
    for (int i = 0; i < 2; ++i) {
      if (held[i] == row) return lines[i];
    }
    const int slot = held[0] == beside ? 1 : 0;
    stretch_row(row, lines[slot]);
    held[slot] = row;
    return lines[slot];
  };

  for (int32_t row = 0; row < out_count; ++row) {
    const Sample one = sample(out_back ? out_count - 1 - row : row, out_count, out_from);
    uint16_t* const out = to + start + row * to_stride;
    const uint32_t* const a = line_of(one.at, one.next);
    if (!one.part) {
      for (int32_t i = 0; i < in_count; ++i) out[i] = together(a[i]);
      continue;
    }
    const uint32_t* const b = line_of(one.next, one.at);
    const uint32_t part = one.part;
    for (int32_t i = 0; i < in_count; ++i) out[i] = together(between(a[i], b[i], part));
  }
  return true;
}

}  // namespace picture_fit
