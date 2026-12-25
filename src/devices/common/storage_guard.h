#pragma once

#include <stdint.h>

// What an RGB panel does while the flash is written (rgb_pause.h). Brief: its
// pixel clock stands still once, for the whole write. Paced: once for every
// piece, with whole frames in between. Long: the screen is dark, and the
// stream starts anew after it. Writes lie within one another; whatever began
// lasts until the outermost ends, and a longer one inside takes over. Pure, so
// a host test can run it.
//
// Panel: static bool pause(); static bool resume();  // false: start anew
//        static bool pace(); static bool unpace();   // false: start anew
//        static void darken(); static void lighten();
template <typename Panel>
class StorageGuard {
 public:
  enum class Kind : uint8_t { Brief, Paced, Long };

  void begin(Kind kind) {
    if (depth_ < UINT16_MAX) ++depth_;
    if (state_ == State::Dark || state_ == State::Paced) {
      if (state_ == State::Paced && kind == Kind::Long) {
        Panel::unpace();
        darken();
      }
      return;
    }
    if (state_ == State::Paused) {
      if (kind == Kind::Brief) return;
      state_ = State::None;
      if (!Panel::resume()) kind = Kind::Long;
    }
    if (kind == Kind::Brief && depth_ == 1 && Panel::pause()) {
      state_ = State::Paused;
    } else if (kind == Kind::Paced && Panel::pace()) {
      state_ = State::Paced;
    } else {
      darken();
    }
  }

  void end() {
    if (depth_ == 0 || --depth_ != 0) return;
    if ((state_ == State::Paused && !Panel::resume()) || (state_ == State::Paced && !Panel::unpace())) {
      darken();
    }
    const bool dark = state_ == State::Dark;
    state_ = State::None;
    if (dark) Panel::lighten();
  }

 private:
  enum class State : uint8_t { None, Paused, Paced, Dark };

  // The stream starts anew after it, whatever went wrong before.
  void darken() {
    state_ = State::Dark;
    Panel::darken();
  }

  uint16_t depth_ = 0;
  State state_ = State::None;
};
