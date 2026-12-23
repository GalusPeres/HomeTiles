#pragma once

#include <stdint.h>

// LVGL lays a screen out by walking every object on it, however few changed:
// one new label text on a page of 650 objects visits all 650, a popup opening
// does it a dozen times, and on the panels each visited object is read from
// PSRAM (11 % of opening the Sensor popup's instructions, callgrind on the
// Linux build, 2026-12-23). The way from the screen down to each changed
// object is noted here when LVGL marks it, and the walk takes only those ways:
// the same objects, in the same order, by the same LVGL functions.
//
// layout_paths.cpp wraps the LVGL functions that mark and walk
// (-Wl,--wrap=..., tools/build-firmware-local.ps1 and the release workflow);
// a build without the linker options lays out as LVGL does.
namespace layout_paths {

struct Stats {
  uint32_t updates;  // walks
  uint32_t full;     // of them over the whole screen (many changes at once)
  uint32_t visited;  // objects visited
  uint32_t missed;   // changed objects no way led to (none expected)
};
const Stats& stats();

// Off: LVGL's own walk (tests; switch while nothing is marked).
void set_enabled(bool enabled);

}  // namespace layout_paths
