#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Test builds only: can the finger's place be read without the touch chip's
// own filter? This board's GT911 says the same point again and again while a
// finger goes slowly (83 % of its reports on 2026-10-07) and then steps up to
// 10 pixels, on every slider. Its settings cannot be changed: from version 90
// on Goodix' driver takes them as fixed, this chip says 250.
//
// b31 looked for the matrix of measurements where Goodix' self test reads it
// (gt9xx_openshort.c, 0x8B98): all zeros here, by command 1 too. But 0x8944 to
// 0x8B2C, right before it, changes with a finger down. This one prints what is
// there: every line of the chip's memory that is another one with a finger
// held, in normal use and by command 1, and 0x88F8 to 0x8B98, as large as the
// matrix, in pictures along slow drags with the chip's own place beside them.
//
// Reads only; the one command it sends (0x8040) is the chip's documented
// switch between places and measurements and is taken back at once.
class TouchRawProbe {
 public:
  static constexpr uint16_t kFrom = 0x8180;
  static constexpr uint32_t kBytes = 0xC000 - kFrom;
  static constexpr uint32_t kLine = 28;  // one driver line of 14 sensors
  static constexpr uint16_t kArea = 0x88F8;
  static constexpr uint32_t kAreaBytes = 24 * kLine;
  static constexpr uint32_t kChunk = 96;
  static constexpr uint32_t kFrames = 36, kFramesEach = 9, kFrameMs = 300;
  struct Frame {
    uint32_t ms;
    int16_t x, y;
    uint8_t bytes[kAreaBytes];
  };
  static constexpr uint32_t kScans = 5;
  static constexpr uint32_t kMemory = kScans * kBytes + kFrames * sizeof(Frame);

  // The chip gives no places now: the last one stays.
  bool holds_place() const { return command_; }
  bool done() const { return state_ == State::kDone; }
  // When done: what bus.memory() gave.
  void* memory() const { return memory_; }

  // `bus`: read(reg, to, bytes), write(reg, value), line(text), memory() or
  // nullptr.
  template <typename Bus>
  void step(Bus& bus, bool down, int32_t x, int32_t y, uint32_t now_ms) {
    if (state_ == State::kDone) return;
    if (down != down_) {
      down_ = down;
      since_ms_ = now_ms;
      at_x_ = x;
      at_y_ = y;
      each_ = 0;
      if (scanning() && !command_) at_ = 0;
    }
    const uint32_t lasts_ms = now_ms - since_ms_;
    if (down && scanning() && !command_ && (away(x - at_x_) || away(y - at_y_))) {
      at_x_ = x;  // a finger that moves on starts the reading again
      at_y_ = y;
      at_ = 0;
    }
    switch (state_) {
      case State::kWait:
        if (now_ms < 20000 || down || lasts_ms < 2000) return;
        memory_ = static_cast<uint8_t*>(bus.memory());
        if (!memory_) say(bus, "no memory");
        next(memory_ ? State::kIdleA : State::kDone);
        break;
      case State::kIdleA:
        if (!down && lasts_ms > 500 && scan(bus, 0)) next(State::kIdleB);
        break;
      case State::kIdleB:
        if (down || lasts_ms <= 500 || !scan(bus, 1)) break;
        say(bus, "1. Hold a finger still for 5 s");
        next(State::kHeld);
        break;
      case State::kHeld:
        if (!down || lasts_ms < 300 || !scan(bus, 2)) break;
        held(bus, "Normal use");
        next(State::kPrintHeld);
        break;
      case State::kPrintHeld:
        if (!print_changes(bus, 0, 1, 2)) break;
        say(bus, "2. Lift for 5 s, then hold a finger still for 5 s again");
        next(State::kCommandIdle);
        break;
      case State::kCommandIdle:
        if (!command_ && (down || lasts_ms <= 1000)) break;
        if (!by_command(bus, 3, now_ms)) break;
        next(State::kCommandHeld);
        break;
      case State::kCommandHeld:
        if (!command_ && (!down || lasts_ms < 400)) break;
        if (!by_command(bus, 4, now_ms)) break;
        held(bus, "By command 1");
        next(State::kPrintCommand);
        break;
      case State::kPrintCommand:
        if (!print_changes(bus, 3, 3, 4)) break;
        say(bus, "3. Drag slowly, 4 times: twice to the side, twice up and down");
        next(State::kDrag);
        break;
      case State::kDrag:
        if (down) {
          take_frame(bus, x, y, now_ms);
        } else if (count_ > printed_) {
          next(State::kPrintDrag);
        }
        break;
      case State::kPrintDrag:
        if (!print_frame(bus)) break;
        if (printed_ < count_) break;
        next(count_ < kFrames ? State::kDrag : State::kDone);
        if (state_ == State::kDone) say(bus, "Done");
        break;
      default:
        break;
    }
  }

 private:
  enum class State : uint8_t { kWait, kIdleA, kIdleB, kHeld, kPrintHeld, kCommandIdle, kCommandHeld, kPrintCommand, kDrag, kPrintDrag, kDone };

  static bool away(int32_t d) { return d > 12 || d < -12; }
  bool scanning() const { return state_ == State::kIdleA || state_ == State::kIdleB || state_ == State::kHeld; }
  void next(State state) {
    state_ = state;
    at_ = 0;
    shown_ = 0;
  }
  uint8_t* set(uint32_t i) { return memory_ + i * kBytes; }
  Frame* frames() { return reinterpret_cast<Frame*>(memory_ + kScans * kBytes); }
  template <typename Bus>
  static void say(Bus& bus, const char* text) {
    char line[230];
    snprintf(line, sizeof(line), "[TouchRaw] %s", text);
    bus.line(line);
  }
  template <typename Bus>
  void held(Bus& bus, const char* how) {
    char text[80];
    snprintf(text, sizeof(text), "%s, finger held at %ld,%ld, before | now:", how, static_cast<long>(at_x_), static_cast<long>(at_y_));
    say(bus, text);
  }

  // One piece of the chip's memory a step; true: all of it is there.
  template <typename Bus>
  bool scan(Bus& bus, uint32_t to) {
    const uint32_t n = kBytes - at_ < kChunk ? kBytes - at_ : kChunk;
    if (!bus.read(static_cast<uint16_t>(kFrom + at_), set(to) + at_, n)) {
      if (++failed_ < 200) return false;
      if (command_) end_command(bus);
      say(bus, "The chip's memory cannot be read");
      state_ = State::kDone;
      return false;
    }
    at_ += n;
    return at_ >= kBytes;
  }

  static uint32_t hex(char* to, const uint8_t* from, uint32_t bytes) {
    static constexpr char kDigits[] = "0123456789ABCDEF";
    for (uint32_t i = 0; i < bytes; ++i) {
      to[2 * i] = kDigits[from[i] >> 4];
      to[2 * i + 1] = kDigits[from[i] & 15];
    }
    to[2 * bytes] = 0;
    return 2 * bytes;
  }

  // One line of the memory a step, where `now` is another one than `a`, or
  // where it changes by itself (`a` against `b`, marked). True: at the end.
  template <typename Bus>
  bool print_changes(Bus& bus, uint32_t a, uint32_t b, uint32_t now) {
    // The lines start as those of the area do.
    constexpr uint32_t kFirst = (kArea - kFrom) % kLine;
    if (at_ == 0) at_ = kFirst;
    for (; at_ + kLine <= kBytes; at_ += kLine) {
      const bool alone = memcmp(set(a) + at_, set(b) + at_, kLine) != 0;
      if (!alone && memcmp(set(a) + at_, set(now) + at_, kLine) == 0) continue;
      if (++shown_ > 90) continue;
      char text[140];
      int used = snprintf(text, sizeof(text), "%04X%c", static_cast<unsigned>(kFrom + at_), alone ? '*' : ' ');
      used += hex(text + used, set(a) + at_, kLine);
      text[used++] = '|';
      hex(text + used, set(now) + at_, kLine);
      say(bus, text);
      at_ += kLine;
      return false;
    }
    char text[60];
    snprintf(text, sizeof(text), "%lu lines changed", static_cast<unsigned long>(shown_));
    say(bus, text);
    return true;
  }

  // The documented way: command 1, wait for "ready", read, command 0. The chip
  // keeps the picture until "ready" is cleared.
  template <typename Bus>
  bool by_command(Bus& bus, uint32_t to, uint32_t now_ms) {
    if (!command_) {
      if (!bus.write(0x8040, 1)) return false;
      command_ = true;
      ready_ = false;
      command_ms_ = now_ms;
      at_ = 0;
      bus.write(0x814E, 0);
      return false;
    }
    if (!ready_) {
      uint8_t status = 0;
      ready_ = now_ms - command_ms_ > 60 && bus.read(0x814E, &status, 1) && (status & 0x80);
      if (!ready_ && now_ms - command_ms_ > 800) ready_ = true;  // reads it all the same
      return false;
    }
    if (!scan(bus, to)) return false;
    end_command(bus);
    return true;
  }
  template <typename Bus>
  void end_command(Bus& bus) {
    for (int i = 0; i < 3 && !bus.write(0x8040, 0); ++i) {
    }
    bus.write(0x814E, 0);
    command_ = false;
  }

  // The area at once, so a moving finger is one picture (16 ms on the bus).
  template <typename Bus>
  void take_frame(Bus& bus, int32_t x, int32_t y, uint32_t now_ms) {
    if (count_ >= kFrames || each_ >= kFramesEach || (each_ && now_ms - frame_ms_ < kFrameMs)) return;
    Frame& frame = frames()[count_];
    for (uint32_t i = 0; i < kAreaBytes; i += kChunk) {
      if (!bus.read(static_cast<uint16_t>(kArea + i), frame.bytes + i, kAreaBytes - i < kChunk ? kAreaBytes - i : kChunk)) return;
    }
    frame.ms = now_ms - since_ms_;
    frame.x = static_cast<int16_t>(x);
    frame.y = static_cast<int16_t>(y);
    frame_ms_ = now_ms;
    ++count_;
    ++each_;
  }
  // One line a step, only those that differ from the first scan without a finger.
  template <typename Bus>
  bool print_frame(Bus& bus) {
    const Frame& frame = frames()[printed_];
    const uint8_t* before = set(0) + (kArea - kFrom);
    char text[100];
    if (at_ == 0 && !shown_) {
      shown_ = 1;
      snprintf(text, sizeof(text), "Picture %lu at %lu ms, chip %d,%d", static_cast<unsigned long>(printed_ + 1), static_cast<unsigned long>(frame.ms), frame.x, frame.y);
      say(bus, text);
      return false;
    }
    for (; at_ < kAreaBytes; at_ += kLine) {
      if (memcmp(frame.bytes + at_, before + at_, kLine) == 0) continue;
      const int used = snprintf(text, sizeof(text), "%04X ", static_cast<unsigned>(kArea + at_));
      hex(text + used, frame.bytes + at_, kLine);
      say(bus, text);
      at_ += kLine;
      return false;
    }
    ++printed_;
    at_ = 0;
    shown_ = 0;
    return true;
  }

  State state_ = State::kWait;
  uint8_t* memory_ = nullptr;
  uint32_t at_ = 0, failed_ = 0, shown_ = 0;
  uint32_t since_ms_ = 0, command_ms_ = 0, frame_ms_ = 0;
  uint32_t count_ = 0, each_ = 0, printed_ = 0;
  int32_t at_x_ = 0, at_y_ = 0;
  bool command_ = false, ready_ = false, down_ = false;
};
