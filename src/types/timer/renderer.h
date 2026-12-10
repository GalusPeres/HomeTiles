#pragma once

#include "src/tiles/runtime/tile_renderer.h"

// The Timer tile (user 2026-12-10, mockup build/design-mockups/timer/index.html),
// in two kinds by its Web Admin "Length:" (timer_preset.h):
//  - without a length a link tile in the Folder tile's layout (the icon
//    circle over the name): a tap opens the status card, on its Status tab
//    while a timer runs, else on its Timer tab;
//  - with a length a preset tile in the Light tile's layout (the corner
//    circle, the name over "7:00" beside it, the bar below): the bar says
//    Start, a tap starts a timer of that length named like the tile. While
//    that timer runs the line says "of 7:00" and the bar shows the time left
//    over the part still to go; a tap opens the Status tab, where it is
//    paused, extended or cancelled.
// The icon is the timer amber unless the tile has its own color; card,
// circle and bar follow the tile's colors and "Ausfuellen" in both themes.
lv_obj_t* render_timer_tile(lv_obj_t* parent, int col, int row, const Tile& tile, uint8_t index);

namespace timer_tile {

// The countdowns every tick, the state when the list changed (timer_ui's
// loop service). Loop task only.
void refresh();

}  // namespace timer_tile
