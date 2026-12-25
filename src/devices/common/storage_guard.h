#pragma once

#include <stdint.h>

// What an RGB panel does while the flash is written (rgb_pause.h): for a brief
// write its pixel clock stands still, a long one is hidden behind a dark
// backlight, and the stream starts anew after it. Writes lie within one
// another; whatever began lasts until the outermost ends, and a long one inside
// a brief one makes it dark. Pure, so a host test can run it.
//
// Panel: static bool pause(); static bool resume();  // false: start anew
//        static void darken(); static void lighten();
template <typename Panel>
class StorageGuard {
 public:
  void begin(bool brief) {
    if (depth_ < UINT16_MAX) ++depth_;
    if (dark_ || (paused_ && brief)) return;
    if (depth_ == 1 && brief) {
      paused_ = Panel::pause();
      if (paused_) return;
    }
    if (paused_) {
      paused_ = false;
      Panel::resume();  // it starts anew in any case
    }
    dark_ = true;
    Panel::darken();
  }

  void end() {
    if (depth_ == 0 || --depth_ != 0) return;
    if (paused_ && !Panel::resume()) {
      Panel::darken();
      dark_ = true;
    }
    paused_ = false;
    if (dark_) {
      dark_ = false;
      Panel::lighten();
    }
  }

 private:
  uint16_t depth_ = 0;
  bool paused_ = false;
  bool dark_ = false;
};
