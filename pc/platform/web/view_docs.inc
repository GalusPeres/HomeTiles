
// ---- Browser build only: CMakeLists.txt appends this to its copy of
// src/ui/navigation/view_navigation.cpp ----
// The docs show a folder on one browser panel and a tile's popup on a second
// one beside it (web/doku.js). On the panel started with
// HOMETILES_POPUPS_ELSEWHERE=1 a tile's popup never shows: the panel says
// which tile asked for it ({base}/stat/view_popup, the tile's view id) and
// closes it again before the next frame is drawn, and the page opens it on
// the other panel. A popup without a tile of its own (a Power Flow node)
// stays here, since the other panel has no target for it.
#include <stdlib.h>

static void webClosePopup(void*) { viewNavigationClosePopups(); }

static void webPopupElsewhere() {
  static const bool on = [] {
    const char* value = getenv("HOMETILES_POPUPS_ELSEWHERE");
    return value && *value == '1';
  }();
  if (!on || remote_opening || !popup_source) return;
  const String tile(popup_source);
  networkManager.mqttEnqueuePublish(topic("/stat/view_popup").c_str(), tile.c_str(), false);
  // Not from inside the popup's own opening: LVGL runs this before its next
  // refresh, so the popup is gone again before a frame shows it.
  lv_async_call(webClosePopup, nullptr);
}
