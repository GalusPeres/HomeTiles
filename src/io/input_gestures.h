#pragma once

#include <stdint.h>

// What a push button and a rotary encoder on a GPIO do, without hardware:
// hardware_inputs.cpp feeds it, tools/tests/io/test-input-gestures.mjs runs it
// on the host. Times are milliseconds and may wrap.
namespace input_gestures {

enum class Event : uint8_t { None, Press, DoublePress, LongPress, TurnLeft, TurnRight };

// The event's name on the wire and as Home Assistant event type.
inline const char* name(Event event) {
  switch (event) {
    case Event::Press: return "press";
    case Event::DoublePress: return "double_press";
    case Event::LongPress: return "long_press";
    case Event::TurnLeft: return "turn_left";
    case Event::TurnRight: return "turn_right";
    case Event::None: break;
  }
  return "";
}

// The contact is read every kSampleMs; a level counts once it was read
// kStableSamples times in a row (20 ms), longer than contacts bounce.
constexpr uint32_t kSampleMs = 5;
constexpr uint8_t kStableSamples = 4;
// Held this long it is a long press, reported while still held.
constexpr uint32_t kLongMs = 600;
// A second press within this time after the release makes a double press. A
// single press is reported when the time has passed without one.
constexpr uint32_t kDoubleMs = 300;

inline bool reached(uint32_t now, uint32_t since, uint32_t wait) {
  return static_cast<int32_t>(now - since) >= static_cast<int32_t>(wait);
}

class Debounce {
 public:
  void reset(bool pressed) {
    pressed_ = pressed;
    differing_ = 0;
  }
  // One reading; true when the contact has settled in the other state.
  bool sample(bool pressed) {
    if (pressed == pressed_) {
      differing_ = 0;
      return false;
    }
    if (++differing_ < kStableSamples) return false;
    pressed_ = pressed;
    differing_ = 0;
    return true;
  }
  bool pressed() const { return pressed_; }

 private:
  bool pressed_ = false;
  uint8_t differing_ = 0;
};

// The settled contact's edges in their order, each with its own time: the loop
// that calls next() may be held up by a drawn frame for longer than a press.
class Button {
 public:
  void edge(bool pressed, uint32_t ms) {
    settle(ms);
    if (pressed) {
      if (state_ == State::Idle) {
        state_ = State::Down;
        since_ = ms;
      } else if (state_ == State::Released) {
        push(Event::DoublePress);
        state_ = State::Done;
      }
      return;
    }
    if (state_ == State::Down) {
      state_ = State::Released;
      since_ = ms;
    } else if (state_ == State::Done) {
      state_ = State::Idle;
    }
  }

  // The next event up to `now`, None without one.
  Event next(uint32_t now) {
    settle(now);
    if (!count_) return Event::None;
    const Event event = queue_[0];
    for (uint8_t i = 1; i < count_; ++i) queue_[i - 1] = queue_[i];
    --count_;
    return event;
  }

 private:
  // Idle; held down; released and waiting for a second press; reported and
  // still held (a press the panel found already held stays Idle).
  enum class State : uint8_t { Idle, Down, Released, Done };

  void settle(uint32_t ms) {
    if (state_ == State::Down && reached(ms, since_, kLongMs)) {
      push(Event::LongPress);
      state_ = State::Done;
    } else if (state_ == State::Released && reached(ms, since_, kDoubleMs)) {
      push(Event::Press);
      state_ = State::Idle;
    }
  }

  void push(Event event) {
    if (count_ < sizeof(queue_) / sizeof(queue_[0])) queue_[count_++] = event;
  }

  State state_ = State::Idle;
  uint32_t since_ = 0;
  Event queue_[8] = {};
  uint8_t count_ = 0;
};

// Quadrature counts to the encoder's clicks (detents). Right is positive.
class Encoder {
 public:
  // At rest for this long, the encoder stands in a detent: counts left over
  // from a lost edge no longer shift the following clicks.
  static constexpr uint32_t kRestMs = 250;

  // The counts since the last call; returns the whole clicks they make.
  int32_t add(int32_t counts, uint8_t counts_per_click, uint32_t now) {
    const int32_t per_click = counts_per_click ? counts_per_click : 1;
    if (counts) {
      rest_ += counts;
      moved_ms_ = now;
    } else if (rest_ && reached(now, moved_ms_, kRestMs)) {
      rest_ = 0;
    }
    const int32_t clicks = rest_ / per_click;
    rest_ -= clicks * per_click;
    return clicks;
  }

 private:
  int32_t rest_ = 0;
  uint32_t moved_ms_ = 0;
};

}  // namespace input_gestures
