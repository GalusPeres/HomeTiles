#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Test builds only: can the finger's place be read without the touch chip's
// own filter? This board's GT911 says the same point again and again while a
// finger goes slowly and then steps up to 10 pixels, on every slider. Its
// settings are fixed (version 250; Goodix' driver sends none from 90 on).
//
// What b32 showed: the chip is an ARM core with 8 KB of memory, and register
// 0x8000 is its address 0x200014BC, up to the end of the memory at 0x8B44
// (pointers on its stack against what they point at). At 0x89D8 it keeps the
// knot of its 14 x 12 grid with the most signal, the signal there and the sum.
// While the chip said 324 and 357, that knot was 15 and 14 pixels ahead, at 65
// pixels a second. The measurements themselves have to lie in the lower part
// of its memory, which would be 0x6B44 to 0x8000. This reads that part and
// prints it, first without a finger and then along ordinary touches.
//
// Reads only, nothing is sent to the chip but addresses.
class TouchRawProbe {
 public:
  static constexpr uint16_t kFrom = 0x6B44;
  static constexpr uint32_t kBytes = 0x8180 - kFrom;
  static constexpr uint16_t kKnot = 0x89D8;
  static constexpr uint32_t kKnotBytes = 56;
  static constexpr uint32_t kLine = 28;
  static constexpr uint32_t kArea = 24 * kLine;
  static constexpr uint32_t kChunk = 96;
  static constexpr uint32_t kFrames = 24, kFramesEach = 6, kFrameMs = 200;
  struct Frame {
    uint32_t ms;
    int16_t x, y;
    uint8_t knot[kKnotBytes];
    uint8_t bytes[kArea];
  };
  static constexpr uint32_t kMemory = 3 * kBytes + kFrames * sizeof(Frame);

  bool done() const { return state_ == State::kDone; }
  // When done: what bus.memory() gave.
  void* memory() const { return memory_; }

  // `bus`: read(reg, to, bytes), line(text), memory() or nullptr.
  template <typename Bus>
  void step(Bus& bus, bool down, int32_t x, int32_t y, uint32_t now_ms) {
    if (state_ == State::kDone) return;
    if (down != down_) {
      down_ = down;
      since_ms_ = now_ms;
      each_ = 0;
      if (state_ == State::kIdleA || state_ == State::kIdleB || state_ == State::kTouch) at_ = 0;
    }
    const uint32_t lasts_ms = now_ms - since_ms_;
    switch (state_) {
      case State::kWait:
        if (now_ms < 20000 || down || lasts_ms < 2000) return;
        memory_ = static_cast<uint8_t*>(bus.memory());
        if (!memory_) say(bus, "no memory");
        next(memory_ ? State::kIdleA : State::kDone);
        break;
      case State::kIdleA:
        if (!down && lasts_ms > 500 && scan(bus, 0, 1)) next(State::kIdleB);
        break;
      case State::kIdleB:
        if (down || lasts_ms <= 500 || !scan(bus, 1, 1)) break;
        next(idle_report(bus) ? State::kTouch : State::kDone);
        break;
      case State::kTouch:
        // 36 ms: a finger that goes slowly hardly moves on meanwhile.
        if (!down || lasts_ms < 150 || !scan(bus, 2, 4)) break;
        if (!bus.read(kKnot, first_.knot, kKnotBytes)) memset(first_.knot, 0, kKnotBytes);
        first_.x = static_cast<int16_t>(x);
        first_.y = static_cast<int16_t>(y);
        next(State::kPrintTouch);
        break;
      case State::kPrintTouch:
        if (down || !print_changes(bus)) break;
        choose_area(bus);
        next(State::kDrag);
        break;
      case State::kDrag:
        if (down) {
          if (lasts_ms > 40) take_frame(bus, x, y, now_ms);
        } else if (count_ > printed_) {
          next(State::kPrintDrag);
        }
        break;
      case State::kPrintDrag:
        if (down || !print_frame(bus) || printed_ < count_) break;
        next(count_ < kFrames ? State::kDrag : State::kDone);
        if (state_ == State::kDone) say(bus, "Done");
        break;
      default:
        break;
    }
  }

 private:
  enum class State : uint8_t { kWait, kIdleA, kIdleB, kTouch, kPrintTouch, kDrag, kPrintDrag, kDone };

  void next(State state) {
    state_ = state;
    at_ = 0;
    shown_ = 0;
  }
  uint8_t* set(uint32_t i) { return memory_ + i * kBytes; }
  Frame* frames() { return reinterpret_cast<Frame*>(memory_ + 3 * kBytes); }
  static int32_t word(const uint8_t* p) { return static_cast<int16_t>(p[1] << 8 | p[0]); }
  static int32_t wide(int32_t d) { return d < 0 ? -d : d; }
  template <typename Bus>
  static void say(Bus& bus, const char* text) {
    char line[230];
    snprintf(line, sizeof(line), "[TouchRaw] %s", text);
    bus.line(line);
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

  // `chunks` pieces of the chip's memory a step; true: all of it is there.
  template <typename Bus>
  bool scan(Bus& bus, uint32_t to, uint32_t chunks) {
    for (; chunks && at_ < kBytes; --chunks) {
      const uint32_t n = kBytes - at_ < kChunk ? kBytes - at_ : kChunk;
      if (!bus.read(static_cast<uint16_t>(kFrom + at_), set(to) + at_, n)) {
        if (++failed_ < 200) return false;
        char text[60];
        snprintf(text, sizeof(text), "The chip refuses 0x%04X", static_cast<unsigned>(kFrom + at_));
        say(bus, text);
        state_ = State::kDone;
        return false;
      }
      at_ += n;
    }
    return at_ >= kBytes;
  }

  // False: there is nothing to be read below 0x8000.
  template <typename Bus>
  bool idle_report(Bus& bus) {
    uint32_t differ = 0, alone = 0;
    for (uint32_t i = 0; i < 0x8000U - kFrom; ++i) {
      differ += set(0)[i] != set(0)[0];
      alone += set(0)[i] != set(1)[i];
    }
    char text[150];
    snprintf(text, sizeof(text), "Below 0x8000: %lu of %lu bytes are not 0x%02X, %lu change by themselves", static_cast<unsigned long>(differ),
             static_cast<unsigned long>(0x8000U - kFrom), set(0)[0], static_cast<unsigned long>(alone));
    say(bus, text);
    if (differ < 16) {
      say(bus, "Done, nothing to be read there");
      return false;
    }
    say(bus, "Now use the panel, best drag sliders slowly");
    return true;
  }

  int32_t change(uint32_t i) { return word(set(2) + i) - word(set(0) + i); }

  // One line a step where a word changed more than it does by itself.
  template <typename Bus>
  bool print_changes(Bus& bus) {
    char text[150];
    if (at_ == 0 && !shown_) {
      const int used = snprintf(text, sizeof(text), "First touch, chip %d,%d, knot ", first_.x, first_.y);
      hex(text + used, first_.knot, kKnotBytes);
      say(bus, text);
      shown_ = 1;
      return false;
    }
    for (; at_ + kLine <= kBytes; at_ += kLine) {
      bool changed = false;
      for (uint32_t i = at_; i < at_ + kLine; i += 2) changed = changed || (wide(change(i)) >= 20 && wide(change(i)) > 3 * wide(word(set(1) + i) - word(set(0) + i)));
      if (!changed || ++shown_ > 90) continue;
      int used = snprintf(text, sizeof(text), "%04X ", static_cast<unsigned>(kFrom + at_));
      used += hex(text + used, set(0) + at_, kLine);
      text[used++] = '|';
      hex(text + used, set(2) + at_, kLine);
      say(bus, text);
      at_ += kLine;
      return false;
    }
    return true;
  }

  // Where most of the change is: what the pictures show.
  template <typename Bus>
  void choose_area(Bus& bus) {
    uint32_t sum = 0, most = 0;
    const auto weight = [&](uint32_t i) { return static_cast<uint32_t>(wide(change(i)) > 1000 ? 0 : wide(change(i))); };
    area_ = 0;
    for (uint32_t i = 0; i + 1 < kBytes; i += 2) {
      sum += weight(i);
      if (i >= kArea) sum -= weight(i - kArea);
      if (sum > most) {
        most = sum;
        area_ = i + 2 >= kArea ? i + 2 - kArea : 0;
      }
    }
    area_ &= ~3U;
    char text[80];
    snprintf(text, sizeof(text), "Pictures of 0x%04X to 0x%04X", static_cast<unsigned>(kFrom + area_), static_cast<unsigned>(kFrom + area_ + kArea));
    say(bus, text);
  }

  // The area at once, so a moving finger is one picture (17 ms on the bus).
  template <typename Bus>
  void take_frame(Bus& bus, int32_t x, int32_t y, uint32_t now_ms) {
    if (count_ >= kFrames || each_ >= kFramesEach || (each_ && now_ms - frame_ms_ < kFrameMs)) return;
    Frame& frame = frames()[count_];
    for (uint32_t i = 0; i < kArea; i += kChunk) {
      if (!bus.read(static_cast<uint16_t>(kFrom + area_ + i), frame.bytes + i, kArea - i < kChunk ? kArea - i : kChunk)) return;
    }
    if (!bus.read(kKnot, frame.knot, kKnotBytes)) return;
    frame.ms = now_ms - since_ms_;
    frame.x = static_cast<int16_t>(x);
    frame.y = static_cast<int16_t>(y);
    frame_ms_ = now_ms;
    ++count_;
    ++each_;
  }
  // One line a step, those that a finger changes.
  template <typename Bus>
  bool print_frame(Bus& bus) {
    const Frame& frame = frames()[printed_];
    const uint8_t* before = set(0) + area_;
    char text[190];
    if (at_ == 0 && !shown_) {
      shown_ = 1;
      const int used = snprintf(text, sizeof(text), "Picture %lu at %lu ms, chip %d,%d, knot ", static_cast<unsigned long>(printed_ + 1),
                                static_cast<unsigned long>(frame.ms), frame.x, frame.y);
      hex(text + used, frame.knot, kKnotBytes);
      say(bus, text);
      return false;
    }
    for (; at_ < kArea; at_ += kLine) {
      bool changed = false;
      for (uint32_t i = at_; i < at_ + kLine; i += 2) changed = changed || wide(word(frame.bytes + i) - word(before + i)) >= 16;
      if (!changed) continue;
      const int used = snprintf(text, sizeof(text), "%04X ", static_cast<unsigned>(kFrom + area_ + at_));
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
  uint32_t at_ = 0, failed_ = 0, shown_ = 0, area_ = 0;
  uint32_t since_ms_ = 0, frame_ms_ = 0;
  uint32_t count_ = 0, each_ = 0, printed_ = 0;
  struct {
    int16_t x, y;
    uint8_t knot[kKnotBytes];
  } first_ = {};
  bool down_ = false;
};
