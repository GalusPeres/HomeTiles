#pragma once

#include <algorithm>

#include "src/tiles/config/grid_layout.h"
#include "src/tiles/config/tile_config.h"
#include "src/types/media/cover_geometry.h"
#include "src/types/media/tile_layout.h"

namespace media_layout {

// The largest cover a Media tile shows on this board: a 3x3 tile
// (MEDIA_TILE_MAX_SPAN) in each layout's grid, cover_side without the
// picture's limit (user 2026-12-11: the 3x3 cover must fill its height). The
// Bridge sends covers at least this large (bridge_images.cpp coverEdge), so
// no tile stretches one.
constexpr int largest_tile_cover() {
  int best = 0;
  for (int i = 0; i < grid_layout::kLayoutCount; ++i) {
    const grid_layout::Layout layout = static_cast<grid_layout::Layout>(i);
    if (!grid_layout::available(layout)) continue;
    const grid_layout::Shown grid = grid_layout::layout_grid(layout);
    const int gap = Device::kGridGap;
    const int span_w = std::min<int>(MEDIA_TILE_MAX_SPAN, grid.cols);
    const int span_h = std::min<int>(MEDIA_TILE_MAX_SPAN, grid.rows);
    const int width = span_w * grid.cell_w + (span_w - 1) * gap - 2 * media_tile::kPadH;
    const int height = span_h * grid.cell_h + (span_h - 1) * gap - 2 * media_tile::kPadV;
    const int footer = media_tile::kControlButtonSize - media_tile::kControlBottomOffset + media_tile::kFooterGap;
    best = std::max(best, cover_side(width, height, media_tile::cover_top(true), footer, 1 << 15));
  }
  return best;
}

}  // namespace media_layout
