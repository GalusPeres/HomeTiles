#include "src/types/media/content_layout.h"
#include "src/network/bridge/bridge_images.h"
#include "src/types/media/cover_geometry.h"
#include "src/types/media/tile_layout.h"
#include "src/tiles/runtime/tile_renderer_fonts.h"

// Below two rows (media_layout::low): the cover over the whole height under the
// head, beside it the texts from its top edge on and the buttons on its bottom
// edge. Without a cover the texts and the buttons have the card's width.
static void set_low_layout(MediaTileWidgets& widgets, bool cover_visible, int width, int height) {
  constexpr int top = media_tile::cover_top(true);
  const media_layout::Low low = media_layout::low(
      width, height,
      {top, media_tile::kCoverLeft, media_tile::kTextAfterCover, media_tile::kControlButtonSize,
       media_tile::kControlSideOffset, media_tile::kControlBottomOffset, bridge_images::coverEdge()});
  const int side = std::max(1, low.side);
  if (widgets.cover_clip && widgets.cover_image) {
    lv_obj_set_size(widgets.cover_clip, side, side);
    lv_obj_set_size(widgets.cover_image, side, side);
    lv_obj_set_y(widgets.cover_clip, low.side ? low.cover_y : top);
    // Still "shown" where it has no room, so that "From cover" keeps its color.
    lv_obj_set_style_opa(widgets.cover_clip, low.side ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
  }
  const bool beside = cover_visible && low.side;
  const int text_x = beside ? low.text_x : media_tile::kTextLeft;
  const int text_width = std::max<int>(1, width - text_x - media_tile::kTextRight);
  const bool has_subtitle = widgets.media_subtitle_label &&
      !lv_obj_has_flag(widgets.media_subtitle_label, LV_OBJ_FLAG_HIDDEN);
  auto line = [](lv_obj_t* label) {
    return label ? static_cast<int>(lv_font_get_line_height(lv_obj_get_style_text_font(label, LV_PART_MAIN))) : 0;
  };
  // Between the head and the buttons, the two lines closer where that is low.
  const int first = beside ? low.cover_y : top;
  const int title_height = line(widgets.media_title_label);
  const int lines = title_height + (has_subtitle ? line(widgets.media_subtitle_label) : 0);
  const int room = height + media_tile::kControlBottomOffset - media_tile::kControlButtonSize - first - lines;
  const int gap = has_subtitle ? std::max(0, std::min<int>(room, media_tile::kSubtitleGap)) : 0;
  const int y = beside ? first : first + std::max(0, (room - gap) / 2);
  if (widgets.media_title_label) {
    lv_obj_set_width(widgets.media_title_label, text_width);
    lv_obj_align(widgets.media_title_label, LV_ALIGN_TOP_LEFT, text_x, y);
  }
  if (widgets.media_subtitle_label) {
    lv_obj_set_width(widgets.media_subtitle_label, text_width);
    lv_obj_align(widgets.media_subtitle_label, LV_ALIGN_TOP_LEFT, text_x, y + title_height + gap);
  }
  const int middle = beside ? low.buttons_x - width / 2 : 0;
  const int step = beside ? low.step : media_tile::kControlSideOffset;
  int place = -1;
  for (lv_obj_t* label : {widgets.previous_label, widgets.play_pause_label, widgets.next_label}) {
    lv_obj_t* button = label ? lv_obj_get_parent(label) : nullptr;
    if (button) lv_obj_align(button, LV_ALIGN_BOTTOM_MID, middle + place * step, media_tile::kControlBottomOffset);
    ++place;
  }
}

void set_media_cover_text_layout(MediaTileWidgets& widgets, bool cover_visible) {
  lv_obj_t* parent = widgets.media_title_label
                         ? lv_obj_get_parent(widgets.media_title_label) : nullptr;
  if (!parent) return;
  lv_obj_update_layout(parent);
  const int width = lv_obj_get_content_width(parent);
  const int height = lv_obj_get_content_height(parent);
  const bool has_subtitle = widgets.media_subtitle_label &&
      !lv_obj_has_flag(widgets.media_subtitle_label, LV_OBJ_FLAG_HIDDEN);
  // Alignment offsets are relative to the padded content area. get_y() also
  // includes the parent's padding and would subtract that space twice.
  const int top = widgets.cover_clip ? lv_obj_get_style_y(widgets.cover_clip, LV_PART_MAIN) : tile_layout::scale(42);
  lv_obj_t* control = widgets.play_pause_label ? lv_obj_get_parent(widgets.play_pause_label) : nullptr;
  const int footer = control ? lv_obj_get_height(control) -
      lv_obj_get_style_y(control, LV_PART_MAIN) + media_tile::kFooterGap : tile_layout::scale(80);
  if (widgets.low) {
    set_low_layout(widgets, cover_visible, width, height);
    return;
  }
  const int side = media_layout::cover_side(width, height, top, footer, bridge_images::coverEdge());
  if (widgets.cover_clip && widgets.cover_image) {
    lv_obj_set_size(widgets.cover_clip, side, side);
    lv_obj_set_size(widgets.cover_image, side, side);
  }
  const int text_x = cover_visible ? side + media_tile::kTextAfterCover : media_tile::kTextLeft;
  const int text_width = std::max<int>(1, width - text_x - media_tile::kTextRight);
  int title_height = 0;
  int subtitle_height = 0;
  if (widgets.media_title_label) {
    lv_obj_set_width(widgets.media_title_label, text_width);
    title_height = lv_font_get_line_height(lv_obj_get_style_text_font(widgets.media_title_label, LV_PART_MAIN));
  }
  if (widgets.media_subtitle_label) {
    lv_obj_set_width(widgets.media_subtitle_label, text_width);
    if (has_subtitle) subtitle_height = lv_font_get_line_height(
        lv_obj_get_style_text_font(widgets.media_subtitle_label, LV_PART_MAIN));
  }
  const int gap = has_subtitle ? media_tile::kSubtitleGap : 0;
  // The playing bars stand over the title, in the same centred block.
  const bool has_bars = widgets.bars && !lv_obj_has_flag(widgets.bars, LV_OBJ_FLAG_HIDDEN);
  const int bars_height = has_bars ? media_tile::kBarsHeight + media_tile::kBarsGap : 0;
  const int block_height = bars_height + title_height + gap + subtitle_height;
  const int center = cover_visible ? top + side / 2 : (top + height - footer) / 2;
  const int block_y = std::max(top, std::min(center - block_height / 2,
                                          height - footer - block_height));
  if (has_bars) lv_obj_align(widgets.bars, LV_ALIGN_TOP_LEFT, text_x, block_y);
  const int title_y = block_y + bars_height;
  if (widgets.media_title_label) {
    lv_obj_align(widgets.media_title_label, LV_ALIGN_TOP_LEFT, text_x, title_y);
  }
  if (widgets.media_subtitle_label) {
    lv_obj_align(widgets.media_subtitle_label, LV_ALIGN_TOP_LEFT,
                 text_x, title_y + title_height + gap);
  }
}
