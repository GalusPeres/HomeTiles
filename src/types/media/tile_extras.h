#pragma once

#include <lvgl.h>
#include <stdint.h>

#include "src/tiles/config/tile_config.h"
#include "src/types/media/widgets.h"

// The Media tile's extra controls (#159; user 2026-12-11, mockup
// build/design-mockups/media-power), the same on every tile size: with the
// "volume" option a speaker on the left of the transport row, with "more
// buttons" three dots on the right. The speaker opens the volume bar (the
// popup's bar: the knob follows the finger, the first two thirds hold
// 0..30 %), the dots open on/off, stop, shuffle and repeat (the popup menu's
// order). Each opens as a small box over the row like the popup's menu: the
// card's color with a shadow, one distance to the tile's edge on every side
// (half the buttons' side distance), corners concentric with the tile; its
// opener sits in its corner (no circle at rest) and closes it, and so does a
// tap on the tile (instead of opening the popup). It closes itself 10 s
// after the last touch. Each button shows only when Home
// Assistant offers it for the player in its state, like the popup.
namespace media_tile_extras {

// What a state report says about the player (update_media_tile_state).
struct Report {
  const char* state = "";
  bool has_features = false;
  uint32_t features = 0;
  bool has_volume = false;
  float volume = 0.0f;
  bool muted = false;
  bool has_shuffle = false;
  bool shuffle = false;
  const char* repeat = "";  // Home Assistant's "off", "all", "one"; "" unknown
};

// Builds the speaker and the dots the tile's options ask for (hidden until a
// report shows what the player offers) and records them in the tile's widgets.
void build(lv_obj_t* card, const Tile& tile, MediaTileWidgets& widgets);

// A state report: shows or hides the row's buttons and refreshes an open box.
void apply(const MediaTileWidgets& widgets, const Report& report);

}  // namespace media_tile_extras
