#pragma once

#include <stdint.h>

// What a swipe from an edge of the screen does: the same on every panel, there
// is nothing to choose (user 2026-12-27, until then a menu in the Web Admin).
//
//  Bottom: one level up, as on a phone. A popup, a card or Settings closes, a
//          folder gives way to its page, a page to Home, Home to the
//          screensaver.
//  Left:   back. With the head bar any swipe to the right is that already,
//          where there is no page to turn to (UIManager::turnPage).
//  Top:    Settings, where no head bar has the pages' overview and the status
//          card there.
//  Right:  nothing of its own; with the head bar the next page.
//
// All of them can be switched off together (Web Admin, Global tab, user
// 2026-12-30): then only a tap leads anywhere. The swipe from the top stays
// where nothing else on the panel leads to Settings: no head bar and the
// Settings tile put away.
namespace swipe_gestures {

enum Action : uint8_t { kOff = 0, kSettings = 1, kHome = 2, kBack = 3 };
// Edges follow SettingsRevealEdge: 0 left, 1 right, 2 top, 3 bottom.
inline constexpr uint8_t kEdgeCount = 4;
inline constexpr uint8_t kBottomEdge = 3;
inline constexpr uint8_t kEdgeOff = 4;
// What new panels store as the edge of Settings (settings_access_record.h).
inline constexpr uint8_t kDefaultSettingsEdge = 2;

inline void actions(bool head_bar, bool swipes, bool settings_tile_hidden, uint8_t out[kEdgeCount]) {
  out[0] = swipes && !head_bar ? kBack : kOff;
  out[1] = kOff;
  out[2] = !head_bar && (swipes || settings_tile_hidden) ? kSettings : kOff;
  out[kBottomEdge] = swipes ? kBack : kOff;
}

// The way out of the screensaver (user 2026-12-23): down, against the swipe that
// opened it, or from right to left.
inline bool leaves_screensaver(int32_t dx, int32_t dy, int32_t least) {
  const int32_t wide = dx < 0 ? -dx : dx, high = dy < 0 ? -dy : dy;
  if (wide > high) return wide >= least && dx < 0;
  return high > wide && high >= least && dy > 0;
}

}  // namespace swipe_gestures
