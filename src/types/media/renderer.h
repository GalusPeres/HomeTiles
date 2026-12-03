#pragma once

#include "src/tiles/runtime/tile_renderer.h"

// The tile's own icon: its configured one, else Home Assistant's entity
// icon, else "television". Read when it is needed: the Bridge's icons may
// arrive after the tile was built (the icon refresh changes the tile then).
String media_tile_icon_name(const Tile& tile);

// True for the Media tile that opened the popup (show_media_popup_event_cb).
// Only its updates reach the open popup: several tiles of one player each
// sent their own title, layout and color, and the last one won (user
// 2026-12-03: the Bath popup turned into Office's after next or stop).
bool media_popup_opened_from(GridType grid_type, uint8_t grid_index);

lv_obj_t* render_media_tile(lv_obj_t* parent,
                            int col,
                            int row,
                            const Tile& tile,
                            uint8_t index,
                            GridType grid_type);
