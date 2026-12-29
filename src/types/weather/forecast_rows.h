#pragma once

// The four rows of the Weather tile's forecast: the day (or the hour), its
// icon, and two values. They stand equally far from each other on every panel
// (user 2026-12-29: 12, 28 and 14 px before), measured on what one sees, a
// capital letter, the icon's drawing and a digit, not on the labels' boxes.
// Pure arithmetic; the Web Admin preview has the same (types/weather/admin.js,
// weatherForecastRows).
namespace weather_rows {

// What the fonts draw, in pixels: the first visible line below the label's
// top, and the height of the visible part.
struct Metrics {
  int day_ink = 0, day_h = 0;
  int icon_ink = 0, icon_h = 0;
  int value_ink = 0, value_h = 0;
  // The corner disc's bottom edge in the card.
  int head_bottom = 0;
  // The smallest distance between two rows that still reads.
  int min_gap = 0;
};

// The labels' tops in the card.
struct Rows {
  bool shown = false;
  // The current weather stands in the head beside the icon, and the forecast
  // takes the whole card below it (from 1.5 rows).
  bool state_in_head = false;
  int day = 0, icon = 0, high = 0, low = 0;
};

constexpr int content(const Metrics& m) { return m.day_h + m.icon_h + 2 * m.value_h; }

// Two rows and more: between the first line of the day and the last one of
// the lower value.
constexpr Rows between(const Metrics& m, int first, int last) {
  const int room = last - first - content(m);
  Rows rows;
  rows.shown = true;
  rows.day = first - m.day_ink;
  rows.icon = first + m.day_h + (room + 1) / 3 - m.icon_ink;
  rows.high = first + m.day_h + m.icon_h + (room * 2 + 1) / 3 - m.value_ink;
  rows.low = last - m.value_h - m.value_ink;
  return rows;
}

// Below two rows: the same distance also to the head and to the card's bottom
// edge; not shown where that leaves too little.
constexpr Rows below_head(const Metrics& m, int card_h) {
  const int room = card_h - m.head_bottom - content(m);
  Rows rows;
  if (room < 5 * m.min_gap) return rows;
  const int day = m.head_bottom + (room + 2) / 5;
  const int last = card_h - (room + 2) / 5;
  rows = between(m, day, last);
  rows.state_in_head = true;
  return rows;
}

}  // namespace weather_rows
