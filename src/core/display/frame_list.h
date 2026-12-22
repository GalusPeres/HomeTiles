#pragma once

// One walk per frame. LVGL draws a frame in bands, and for every band it walks
// the whole object tree again: events, styles, layout of each object, 29 times
// for a full screen on the 1280x800 panels. Counted on the Linux build of this
// firmware (2026-12-22, callgrind): a full Home frame redraws 1323 objects and
// looks up 30,000 styles for about 200 objects, two thirds of its CPU work; the
// V2 measured the same split (b601: walk 66 ms, pixels 39 ms of 111 ms).
//
// Here LVGL walks every changed area once. While it walks, its draw tasks are
// taken off its list into this module's own; when the walk is done, each band
// is drawn from that list alone and flushed. LVGL is told that its draw buffer
// holds the whole area: that buffer has no memory (data is null), so nothing
// can write to it, and code that paints straight into the band sees "no
// buffer" and hands LVGL draw tasks instead.
//
// With two bands the next one is drawn while the panel still copies the last
// (display_flush_gate.h). Two bands lost on LVGL's own walk (V2 b13, more bands
// meant more walks); from the list a band costs almost nothing extra.
//
// Frames whose areas fit one band, the camera's full-height buffer, the
// screensaver (it paints straight into the band) and a second draw unit keep
// LVGL's own way.

#include <stddef.h>
#include <stdint.h>

#include <lvgl.h>

namespace frame_list {

// The display's draw band(s), `second` null for one. Null `first`: LVGL draws
// its own way (PSRAM or camera buffers).
void set_bands(void* first, void* second, size_t bytes);

void attach(lv_display_t* display);

// For every wrapper around LVGL's draw unit, before anything else: true when
// the layer's tasks go to the list, with the value to return in `result`.
bool take(lv_layer_t* layer, int32_t* result);

// For the flush callback: true for LVGL's own flush of an area that was
// already drawn and flushed in bands here.
bool flushed(const uint8_t* pixels);

// LVGL's own flush of a whole area is on its way through the display's events
// (its bands were counted already).
bool whole_area_event();

// Frames keep LVGL's own way while this returns true.
void set_blocked(bool (*blocked)());

struct Stats {
  uint32_t frames;       // frames drawn from the list
  uint32_t tasks;        // the last frame's draw tasks
  uint32_t drawn;        // ... drawn, summed over its bands
  uint32_t bands;        // ... its bands
  uint32_t draw_us;      // ... drawing the bands
  uint32_t flush_us;     // ... in the flush callback
  uint32_t kept_out;     // draws left out below an opaque fill
  uint32_t ground_px;    // ground painted between the opaque boxes
};
const Stats& stats();

}  // namespace frame_list
