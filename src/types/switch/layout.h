#pragma once

#include <stdint.h>

#include <algorithm>
#include <cmath>

// Switch tile layouts and the geometry of their control bar. Pure logic
// without LVGL, shared by the renderer and the host tests.
//
// The layout is stored in Tile::sensor_decimals (Web field switch_style):
//   0 Icon button: icon above the title, the whole tile is the button.
//   1 Switch: Sensor header, a toggle bar below (replaces the old LVGL
//     switch; tiles stored with 1 become this layout).
//   2 Dimmer: Sensor header, a brightness bar below; entities that cannot dim
//     show the toggle bar instead.
//   3 Automatic: the dimmer for lights that can dim, else the toggle.
// Half-height tiles never show a bar: they use the Sensor compact layout.
namespace switch_layout {

enum class Layout : uint8_t {
  IconButton = 0,
  Switch = 1,
  Dimmer = 2,
  Automatic = 3,
};
inline constexpr uint8_t kLayoutMax = 3;
// New tiles start with Automatic (Web Admin default).
inline constexpr Layout kNewTileLayout = Layout::Automatic;

// The bar upright (user 2026-10-26, mockup switch-vertical): the header on
// top, the bar below over the rest of the tile, filled from the bottom.
// Stored as 4..6 for Switch, Dimmer and Automatic: the packed format keeps
// sensor_decimals at 0..6, and older firmware shows such a tile as an icon
// button (a value it does not know).
inline constexpr uint8_t kUprightOffset = 3;
inline bool upright_stored(uint8_t value) { return value > kLayoutMax && value <= kLayoutMax + kUprightOffset; }

inline Layout from_stored(uint8_t value) {
  if (upright_stored(value)) value = static_cast<uint8_t>(value - kUprightOffset);
  return value <= kLayoutMax ? static_cast<Layout>(value) : Layout::IconButton;
}

inline bool horizontal(Layout layout) { return layout != Layout::IconButton; }

// The handle line across an upright bar: as long for the bar's width as the
// Light popup's brightness handle is for its slider (46 of 160 px), so tile
// and popup match (user 2026-10-26).
inline int upright_handle_length(int width) { return width * 46 / 160; }

// The stored value of a layout and its orientation; the icon button has no
// bar and stays as it is.
inline uint8_t to_stored(Layout layout, bool upright) {
  const uint8_t value = static_cast<uint8_t>(layout);
  return upright && horizontal(layout) ? static_cast<uint8_t>(value + kUprightOffset) : value;
}

// From 1.5 rows a header layout looks like a Sensor tile: the title top
// right, the state large and centered between the corner disc and the bar
// (the Sensor value sizes), and the bar grows by a third of the height above
// one row (approved mockup switch-tall, 2026-10-01). One row high (1x1, 2x1)
// keeps the header beside the disc, and so does an upright bar at any height.
inline bool sensor_look(Layout layout, float span_h, bool upright = false) {
  return horizontal(layout) && span_h > 1.0f && !upright;
}
inline int bar_growth(int tile_height, int cell_height) {
  return tile_height > cell_height ? (tile_height - cell_height) / 3 : 0;
}

enum class Bar : uint8_t {
  None,
  Toggle,
  Dimmer,
};

// `dimmable`: a light whose Home Assistant supported_color_modes include
// brightness, a color or a color temperature mode.
inline Bar bar_for(Layout layout, bool half_height, bool dimmable) {
  if (half_height || !horizontal(layout)) return Bar::None;
  if (layout == Layout::Switch) return Bar::Toggle;
  return dimmable ? Bar::Dimmer : Bar::Toggle;
}

// Dimmer bar geometry in bar-local pixels (approved mockup
// switch-tiles-left, 2026-10-01). The fill always stays inside the bar's
// rounded shape (like overflow: hidden): its start is the bar's own round
// end, its moving end has one fixed rounding (a quarter of the bar height)
// that grows into the bar's radius only where it would leave the bar's round
// right end, so 100 % is exactly the bar. The smallest piece (1 %) is as wide
// as the bar radius plus the end rounding: both roundings meet tangentially,
// without an edge, and the handle line sits exactly in its middle.
struct Dimmer {
  int width = 0;
  int height = 0;
  int radius = 0;
  // The one-row bar height (0 = `height`). A taller bar (sensor_look) keeps
  // the end rounding and handle width of the one-row bar; only the handle
  // line grows with the bar's height.
  int base_height = 0;

  int reference_height() const { return base_height > 0 ? base_height : height; }
  int end_radius() const { return reference_height() / 4; }
  int min_fill() const {
    const int fill = radius + end_radius();
    return fill < width ? fill : width;
  }
  // The handle line sits this far inside the fill end: the middle of the
  // smallest piece.
  int handle_margin() const { return min_fill() / 2; }
  int handle_width() const {
    const int w = reference_height() * 7 / 100;
    return w < 3 ? 3 : w;
  }
  int handle_height() const { return height * 42 / 100; }
  // Handle position of 1 % and 100 %.
  int handle_low() const { return min_fill() - handle_margin(); }
  int handle_high() const { return width - handle_margin(); }

  // The Light popup's brightness logic sideways
  // (light_popup.cpp brightness_value_from_point): the finger is the handle;
  // at or before the 1 % position the value is 1, and it turns off (0) only
  // beyond the bar's end, like the popup slider.
  uint8_t value_at(int x) const {
    const int low = handle_low();
    const int high = handle_high();
    if (x < 0) return 0;
    if (x <= low) return 1;
    if (x >= high || high <= low) return 100;
    const int value = 1 + ((x - low) * 99 + (high - low) / 2) / (high - low);
    return static_cast<uint8_t>(value > 100 ? 100 : value);
  }

  int handle_x(uint8_t value) const {
    const int low = handle_low();
    const int high = handle_high();
    if (value <= 1 || high <= low) return low;
    if (value >= 100) return high;
    return low + ((value - 1) * (high - low) + 49) / 99;
  }

  // Width of the fill for a value (0 = off, no fill).
  int fill_width(uint8_t value) const {
    if (value == 0) return 0;
    const int fill = handle_x(value) + handle_margin();
    return fill > width ? width : fill;
  }

  // The fill for a value under a finger that holds the handle line at `finger`
  // (value_at's x, -1 without). It stays there as long as that place reads as
  // the value, so the bar goes with the finger instead of from percent to
  // percent (2 to 4 pixels, user 2026-12-23) and does not move when the finger
  // is lifted.
  int fill_at(uint8_t value, int finger) const {
    if (value == 0 || finger < 0 || value_at(finger) != value) return fill_width(value);
    const int low = handle_low();
    const int high = handle_high();
    const int handle = high <= low || finger < low ? low : finger > high ? high : finger;
    const int fill = handle + handle_margin();
    return fill > width ? width : fill;
  }

  // The end rounding for a fill width: the fixed rounding, larger only where
  // its corners would leave the bar's round right end; the bar radius at the
  // full width. Checked per pixel column against both circles.
  int end_radius_for(int fill) const {
    const int base = end_radius();
    if (fill <= width - radius || base >= radius) return base;
    const float corner = static_cast<float>(width - radius);
    for (int end = base; end < radius; ++end) {
      bool inside = true;
      for (int x = fill - end; x <= fill && inside; ++x) {
        const float dx_end = static_cast<float>(x - (fill - end));
        const float end_top = end - std::sqrt(std::max(0.0f, static_cast<float>(end * end) - dx_end * dx_end));
        const float dx_bar = static_cast<float>(x) - corner;
        const float bar_top = dx_bar <= 0.0f ? 0.0f
            : radius - std::sqrt(std::max(0.0f, static_cast<float>(radius * radius) - dx_bar * dx_bar));
        if (end_top + 0.01f < bar_top) inside = false;
      }
      if (inside) return end;
    }
    return radius;
  }
};

}  // namespace switch_layout
