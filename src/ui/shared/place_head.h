#pragma once

#include <lvgl.h>

#include "src/fonts/ui_fonts.h"
#include "src/ui/popups/popup_layout.h"

// The head of a place, a folder or Settings (user 2026-12-08, mockup
// build/design-mockups/notifications/interactive.html#fM): its name beside
// the circle and under it the way back, a pill with a chevron and the name
// of where it goes. A place has its way back on the left; only a card (a
// popup, the status card, the pages' overview) has an X at the right.
// The head bar (home_bar.cpp) and the Settings head (settings_screen.cpp)
// draw the same parts from here.
namespace place_head {

// The name's font, when it fits, and the way back's: the two of a popup head
// with a value (popup_layout::headerValueFont over headerCompactTitleFont).
// The small panels' time is 20: their name stops there, one step above
// their popup title.
inline const lv_font_t* name_font() {
#if defined(DEVICE_LAYOUT_1024X600) || defined(DEVICE_LAYOUT_480X480)
  return &ui_font_20;
#else
  return popup_layout::headerValueFont();
#endif
}
inline const lv_font_t* back_font() { return popup_layout::headerCompactTitleFont(); }

// The pill starts this far left of the name, so its text does not stand
// right of the name's.
inline int back_inset() { return popup_layout::scale(4); }

struct Places {
  int back_h;     // the pill's height
  int back_y;     // its top
  int name_base;  // the name's baseline
};
// The mockup's places on the 72 px circle: the pill 30 high, its lower edge
// the circle's (b696 HW: sized from the fonts' line boxes it was 33 high and
// hung a pixel below the circle), the name's baseline 10 above the pill
// (user 2026-12-08: the name close above the pill, not up at the circle's
// top). `center_y` in the caller's coordinates.
inline Places places(int center_y, int disc) {
  Places p{};
  p.back_h = LV_MAX(popup_layout::scale(30), static_cast<int>(lv_font_get_line_height(back_font())));
  p.back_y = center_y + disc / 2 - p.back_h;
  p.name_base = p.back_y - popup_layout::scale(10);
  return p;
}
// The top of a name's label in `font` (a long name takes a smaller one): its
// baseline stays, whatever the font's line box. A page's name over its dots
// stands on the same line (home_bar.cpp), so the name never moves between a
// page and a folder.
inline int name_y(const Places& p, const lv_font_t* font) {
  return p.name_base - (static_cast<int>(lv_font_get_line_height(font)) - font->base_line);
}

// The pill at x, y in `parent`, its text ending before `max_right`: the
// chevron (a drawn line: the icon font has one size per layout, far larger
// than this), then the name it goes back to. Not clickable: the head's whole
// left side is the touch area.
inline lv_obj_t* create_back(lv_obj_t* parent, const char* text, int x, int y, int max_right, uint32_t fill,
                             uint32_t ink) {
  const Places p = places(0, 0);
  const lv_font_t* font = back_font();
  const int line = lv_font_get_line_height(font);
  const int text_x = popup_layout::scale(28);
  const int pad_right = popup_layout::scale(14);
  lv_point_t size{};
  lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  const int room = max_right - x - text_x - pad_right;
  const int text_w = LV_MAX(1, LV_MIN(static_cast<int>(size.x), room));

  lv_obj_t* pill = lv_obj_create(parent);
  lv_obj_remove_style_all(pill);
  lv_obj_remove_flag(pill, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  lv_obj_set_pos(pill, x, y);
  lv_obj_set_size(pill, text_x + text_w + pad_right, p.back_h);
  lv_obj_set_style_radius(pill, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(pill, lv_color_hex(fill), 0);
  lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);

  // One chevron shape for every pill: the line keeps the pointer.
  static lv_point_precise_t points[3];
  const int chevron_w = popup_layout::scale(7);
  const int chevron_half = popup_layout::scale(12) / 2;
  points[0] = {static_cast<lv_value_precise_t>(chevron_w), 0};
  points[1] = {0, static_cast<lv_value_precise_t>(chevron_half)};
  points[2] = {static_cast<lv_value_precise_t>(chevron_w), static_cast<lv_value_precise_t>(2 * chevron_half)};
  lv_obj_t* chevron = lv_line_create(pill);
  lv_obj_remove_flag(chevron, LV_OBJ_FLAG_CLICKABLE);
  lv_line_set_points(chevron, points, 3);
  lv_obj_set_style_line_width(chevron, LV_MAX(2, popup_layout::scale(2)), 0);
  lv_obj_set_style_line_rounded(chevron, true, 0);
  lv_obj_set_style_line_color(chevron, lv_color_hex(ink), 0);
  lv_obj_set_pos(chevron, popup_layout::scale(10), (p.back_h - 2 * chevron_half) / 2);

  lv_obj_t* label = lv_label_create(pill);
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_style_text_color(label, lv_color_hex(ink), 0);
  lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
  lv_obj_set_size(label, text_w, line);
  lv_label_set_text(label, text);
  lv_obj_set_pos(label, text_x, (p.back_h - line) / 2);
  return pill;
}

}  // namespace place_head
