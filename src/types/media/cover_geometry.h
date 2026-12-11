#pragma once

#include <algorithm>

namespace media_layout {

// The tile's cover fills the height between the header and the transport
// row (user 2026-12-11: "das Cover immer entsprechend anpassen"; a 3x3 tile
// left a third of its height empty under a 240 px cover), at most 60 % of
// the width so the title keeps its column (a 3x3 tile needs up to 59 %), and
// at most `maximum`: the picture the Bridge sends (bridge_images::coverEdge,
// the popup's cover or the largest tile cover), so a cover is never
// stretched.
constexpr int kCoverWidthPercent = 60;
constexpr int cover_side(int content_width, int content_height, int top,
                      int footer, int maximum) {
  return std::max(1, std::min({maximum, content_width * kCoverWidthPercent / 100,
                             content_height - top - footer}));
}

}  // namespace media_layout
