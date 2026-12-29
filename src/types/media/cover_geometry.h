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

// A card below two rows (user 2026-12-29, mockup
// build/design-mockups/wetter-media): the cover stands under the head, down to
// the buttons' bottom edge, the texts and the three buttons beside it. In the
// content area's coordinates.
struct Low {
  // 0: too little is left for a cover beside the buttons, so none shows.
  int side = 0;
  int cover_y = 0;
  int text_x = 0;
  // The buttons' middle, and the distance from one to the next.
  int buttons_x = 0;
  int step = 0;
};
struct LowSizes {
  int cover_top, cover_left, text_after_cover, button, button_step, button_bottom, maximum;
};
constexpr Low low(int content_width, int content_height, const LowSizes& s) {
  Low out;
  out.buttons_x = content_width / 2;
  out.step = s.button_step;
  const int column_end = content_width - s.cover_left;
  // The buttons come first: one keeps clear of the next.
  const int least_step = std::min(s.button_step, s.button * 7 / 8);
  const int bottom = content_height + s.button_bottom;
  const int side = std::min({s.maximum, bottom - s.cover_top,
                             column_end - s.text_after_cover - s.button - 2 * least_step});
  if (side < s.button * 5 / 4) return out;
  out.side = side;
  out.cover_y = bottom - side;
  out.text_x = side + s.text_after_cover;
  out.buttons_x = (out.text_x + column_end) / 2;
  out.step = std::min(s.button_step, (column_end - out.text_x - s.button) / 2);
  return out;
}

}  // namespace media_layout
