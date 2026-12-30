#pragma once

#include <lvgl.h>

#include "src/devices/device_select.h"
#include "src/tiles/runtime/tile_renderer_fonts.h"

// Geometry and fonts of the weather tile: renderer.cpp builds it, the state
// update in tile_renderer.cpp fills it, and the Web Admin preview draws it
// from the same values (web_scripts.cpp).
namespace weather_tile {

// The forecast row sits this far above its default place.
#if defined(DEVICE_WAVESHARE_TOUCH_LCD_1280X800) || \
    defined(DEVICE_GUITION_JC8012P4A1) || \
    defined(DEVICE_GUITION_JC8012P4A1_V2)
constexpr lv_coord_t kForecastYOffset = -10;
#elif defined(DEVICE_LAYOUT_1024X600)
constexpr lv_coord_t kForecastYOffset = -5;
#else
constexpr lv_coord_t kForecastYOffset = 0;
#endif

// A forecast column is one cell high plus this headroom for its day label;
// the tops of its first and its last label within the column's content area.
// The two rows between them follow from the fonts (forecast_rows.h).
constexpr lv_coord_t kForecastHeadroom = tile_layout::scale(52);
constexpr lv_coord_t kForecastDayTop = kForecastHeadroom - tile_layout::scale(33);
constexpr lv_coord_t kForecastLowTop = kForecastHeadroom + tile_layout::scale(54) + tile_layout::scale(30);

// Where the columns' content area starts in the card: they stand on its bottom
// edge, one cell of the shown grid high plus the headroom.
inline lv_coord_t column_top(lv_coord_t card_h, lv_coord_t cell_h) {
  return card_h - cell_h - kForecastHeadroom + kForecastYOffset + tile_layout::scale_480(24);
}

// The weather icons' size (weather_icons::font()) and the part of it their
// drawings fill, in 48ths: from 5 on, 38 high.
#if defined(DEVICE_LAYOUT_1024X600)
constexpr int kIconPx = 40;
#elif defined(DEVICE_LAYOUT_480X480)
constexpr int kIconPx = 32;
#else
constexpr int kIconPx = 48;
#endif

// The unit beside a forecast temperature starts this far below the value's
// top edge; the compact layouts share the top edge.
#if defined(DEVICE_LAYOUT_1024X600) || defined(DEVICE_LAYOUT_480X480)
constexpr lv_coord_t kUnitYOffset = 0;
#else
constexpr lv_coord_t kUnitYOffset = 5;
#endif

// The condition and temperature line: the dot between them as in every state
// line (a bar until v0.9.13), also in the popup, the gap beside it, and the
// line's offset below the middle of the (top) cell, like the Sensor value.
constexpr const char* kValueSeparator = "\xC2\xB7";
constexpr lv_coord_t kValueGap = tile_layout::scale(8);
constexpr lv_coord_t kValueDy = tile_layout::scale(28);

inline const lv_font_t* value_font() { return FONT_VALUE; }

inline const lv_font_t* forecast_font() {
#if defined(DEVICE_LAYOUT_1024X600)
  return tile_layout::content_font_20();
#else
  return tile_layout::content_font_24();
#endif
}

inline const lv_font_t* forecast_day_font() {
#if defined(DEVICE_LAYOUT_1024X600)
  return tile_layout::content_font_20();
#else
  return FONT_TITLE;
#endif
}

// The space before the forecast temperatures' unit.
inline const char* unit_gap() {
#if defined(DEVICE_LAYOUT_1024X600)
  return " ";
#else
  return "\xE2\x80\x89";
#endif
}

inline const lv_font_t* unit_font() {
#if defined(DEVICE_LAYOUT_1024X600)
  return LV_FONT_DEFAULT;
#else
  return FONT_SMALL;
#endif
}

}  // namespace weather_tile
