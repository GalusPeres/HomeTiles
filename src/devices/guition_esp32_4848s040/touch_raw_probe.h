#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

// Test builds only: can the finger's place be read without the touch chip's
// own filter? This board's GT911 says the same point again and again while a
// finger goes slowly (83 % of its reports on 2026-10-07) and then steps up to
// 10 pixels, on every slider. Its settings cannot be changed: from version 90
// on Goodix' driver takes them as fixed, this chip says 250. The same source
// (gt9xx_openshort.c) reads what each crossing of the panel measures: a matrix
// at 0x8B98, 16 bit each, after command 1 to 0x8040. This looks whether that
// matrix also moves in normal use, and writes both places side by side.
//
// Reads only; the one command it may send (0x8040) is the chip's documented
// switch between places and measurements and is taken back at once. Every step
// is one short read next to the normal ones, the finger works meanwhile.
class TouchRawProbe {
 public:
  static constexpr uint16_t kFrom = 0x8180;
  static constexpr uint32_t kBytes = 0xC000 - kFrom;
  static constexpr uint16_t kMatrix = 0x8B98;
  static constexpr uint32_t kDrivers = 24, kSensors = 14;  // the chip's settings, 0x8062 to 0x8064
  static constexpr uint32_t kMatrixBytes = kDrivers * kSensors * 2;
  static constexpr uint32_t kChunk = 96;
  static constexpr uint32_t kRecords = 160;
  static constexpr uint32_t kTouches = 8;
  struct Record {
    uint32_t ms;
    int16_t x, y, driver100, sensor100;
    int32_t sum;
  };
  static constexpr uint32_t kMemory = 3 * kBytes + kRecords * sizeof(Record) + kMatrixBytes;

  // The chip gives no places now: the last one stays.
  bool holds_place() const { return command_; }
  bool done() const { return state_ == State::kDone; }
  // When done: what bus.memory() gave.
  void* memory() const { return memory_; }

  // `bus`: read(reg, to, bytes), write(reg, value), line(text), memory() or
  // nullptr. `fresh`: the chip had a new report in this reading.
  template <typename Bus>
  void step(Bus& bus, bool down, bool fresh, int32_t x, int32_t y, uint32_t now_ms) {
    if (state_ == State::kDone) return;
    if (down != down_) {
      down_ = down;
      since_ms_ = now_ms;
      at_x_ = x;
      at_y_ = y;
      if (!command_) at_ = 0;
    }
    const uint32_t lasts_ms = now_ms - since_ms_;
    if (state_ == State::kWait) {
      if (now_ms < 20000 || down || lasts_ms < 2000) return;
      memory_ = static_cast<uint8_t*>(bus.memory());
      state_ = memory_ ? State::kIdleA : State::kDone;
      if (!memory_) say(bus, "no memory");
      return;
    }
    switch (state_) {
      case State::kIdleA:
        if (!down && lasts_ms > 500 && scan(bus, 0)) next(State::kIdleB);
        break;
      case State::kIdleB:
        if (!down && lasts_ms > 500 && scan(bus, 1)) {
          idle_report(bus);
          if (state_ != State::kDone) next(State::kHold);
        }
        break;
      case State::kHold:
        // A finger that moves on starts the reading again.
        if (!down || lasts_ms < 300) break;
        if (away(x - at_x_) || away(y - at_y_)) {
          at_x_ = x;
          at_y_ = y;
          at_ = 0;
        }
        if (scan(bus, 2)) {
          held_report(bus, x, y);
          next(live_ ? State::kTrack : State::kCommandIdle);
        }
        break;
      case State::kCommandIdle:
        if (command_ || (!down && lasts_ms > 1000)) by_command(bus, false, x, y, now_ms);
        break;
      case State::kCommandHeld:
        if (command_ || (down && lasts_ms > 400)) by_command(bus, true, x, y, now_ms);
        break;
      case State::kTrack:
        track(bus, down, fresh, x, y, now_ms);
        break;
      default:
        break;
    }
  }

 private:
  enum class State : uint8_t { kWait, kIdleA, kIdleB, kHold, kCommandIdle, kCommandHeld, kTrack, kDone };

  static bool away(int32_t d) { return d > 12 || d < -12; }
  void next(State state) {
    state_ = state;
    at_ = 0;
  }
  uint8_t* set(uint32_t i) { return memory_ + i * kBytes; }
  Record* records() { return reinterpret_cast<Record*>(memory_ + 3 * kBytes); }
  uint8_t* base() { return memory_ + 3 * kBytes + kRecords * sizeof(Record); }
  int32_t word(const uint8_t* p) const {
    return static_cast<int16_t>(high_first_ ? p[0] << 8 | p[1] : p[1] << 8 | p[0]);
  }
  static int32_t wide(int32_t d) { return d < 0 ? -d : d; }
  template <typename Bus>
  static void say(Bus& bus, const char* text) {
    char line[260];
    snprintf(line, sizeof(line), "[TouchRaw] %s", text);
    bus.line(line);
  }

  // One piece of the chip's memory a step; true: all of it is there.
  template <typename Bus>
  bool scan(Bus& bus, uint32_t to) {
    const uint32_t n = end_ - at_ < kChunk ? end_ - at_ : kChunk;
    if (!bus.read(static_cast<uint16_t>(kFrom + at_), set(to) + at_, n)) {
      if (++failed_ >= 3 && to == 0) end_ = at_;  // no memory from here on
      if (end_ == 0) state_ = State::kDone;
      return to == 0 && end_ && at_ >= end_;
    }
    failed_ = 0;
    at_ += n;
    return at_ >= end_;
  }

  template <typename Bus>
  void idle_report(Bus& bus) {
    if (end_ < kMatrix - kFrom + kMatrixBytes) {
      state_ = State::kDone;
      return say(bus, "The matrix cannot be read");
    }
    // The byte order in which the matrix hardly changes by itself.
    uint32_t moves[2] = {};
    int32_t least = 32767, most = -32768;
    for (int order = 0; order < 2; ++order) {
      high_first_ = order;
      for (uint32_t i = kMatrix - kFrom; i < kMatrix - kFrom + kMatrixBytes; i += 2) moves[order] += wide(word(set(1) + i) - word(set(0) + i));
    }
    high_first_ = moves[1] < moves[0];
    for (uint32_t i = kMatrix - kFrom; i < kMatrix - kFrom + kMatrixBytes; i += 2) {
      const int32_t v = word(set(0) + i);
      if (v < least) least = v;
      if (v > most) most = v;
    }
    char text[200];
    snprintf(text, sizeof(text), "No finger: memory up to 0x%04X, matrix %ld to %ld, moves by %lu.%lu on average, %s byte first. Now hold a finger still for 3 s",
             static_cast<unsigned>(kFrom + end_), static_cast<long>(least), static_cast<long>(most),
             static_cast<unsigned long>(moves[high_first_] / (kDrivers * kSensors)),
             static_cast<unsigned long>(moves[high_first_] * 10 / (kDrivers * kSensors) % 10), high_first_ ? "high" : "low");
    say(bus, text);
  }

  // Where the memory is another one with the finger down.
  template <typename Bus>
  void held_report(Bus& bus, int32_t x, int32_t y) {
    char text[230];
    snprintf(text, sizeof(text), "Finger held at %ld,%ld", static_cast<long>(x), static_cast<long>(y));
    say(bus, text);
    uint32_t shown = 0;
    for (uint32_t i = 0; i + 1 < end_;) {
      if (!hot(i)) {
        i += 2;
        continue;
      }
      const uint32_t first = i;
      uint32_t last = i, words = 0, peak_at = i;
      int32_t peak = 0;
      for (; i + 1 < end_ && i - last <= 40; i += 2) {
        if (!hot(i)) continue;
        last = i;
        ++words;
        const int32_t d = word(set(2) + i) - word(set(0) + i);
        if (wide(d) > wide(peak)) {
          peak = d;
          peak_at = i;
        }
      }
      if (words < 3 || ++shown > 16) continue;
      snprintf(text, sizeof(text), "Changed 0x%04X to 0x%04X: %lu words, most %ld at 0x%04X", static_cast<unsigned>(kFrom + first),
               static_cast<unsigned>(kFrom + last), static_cast<unsigned long>(words), static_cast<long>(peak), static_cast<unsigned>(kFrom + peak_at));
      say(bus, text);
    }
    live_ = matrix_report(bus, set(2) + (kMatrix - kFrom), set(0) + (kMatrix - kFrom));
    if (live_) {
      memcpy(base(), set(0) + (kMatrix - kFrom), kMatrixBytes);
      say(bus, "The matrix is live in normal use. Now drag a slider slowly, 8 times");
    } else {
      say(bus, "The matrix does not move in normal use. Now lift, wait 2 s and hold again");
    }
  }
  bool hot(uint32_t i) {
    const int32_t d = wide(word(set(2) + i) - word(set(0) + i));
    return d >= 30 && d >= 5 * wide(word(set(1) + i) - word(set(0) + i));
  }

  // Prints it as rows of one driver line each; true: a finger is in it.
  template <typename Bus>
  bool matrix_report(Bus& bus, const uint8_t* now, const uint8_t* before) {
    int32_t peak = 0;
    uint32_t at = 0;
    for (uint32_t i = 0; i < kDrivers * kSensors; ++i) {
      const int32_t d = word(now + i * 2) - word(before + i * 2);
      if (wide(d) > wide(peak)) {
        peak = d;
        at = i;
      }
    }
    char text[230];
    snprintf(text, sizeof(text), "Matrix: most %ld at driver %lu, sensor %lu", static_cast<long>(peak), static_cast<unsigned long>(at / kSensors),
             static_cast<unsigned long>(at % kSensors));
    say(bus, text);
    if (wide(peak) < 40) return false;
    for (uint32_t driver = 0; driver < kDrivers; ++driver) {
      int used = snprintf(text, sizeof(text), "%2lu:", static_cast<unsigned long>(driver));
      for (uint32_t sensor = 0; sensor < kSensors; ++sensor) {
        const uint32_t i = (driver * kSensors + sensor) * 2;
        used += snprintf(text + used, sizeof(text) - used, " %ld", static_cast<long>(word(now + i) - word(before + i)));
      }
      say(bus, text);
    }
    return true;
  }

  // The documented way: command 1, wait for "ready", read, command 0.
  template <typename Bus>
  void by_command(Bus& bus, bool held, int32_t x, int32_t y, uint32_t now_ms) {
    char text[200];
    if (!command_) {
      if (!bus.write(0x8040, 1)) return;
      command_ = true;
      command_ms_ = now_ms;
      ready_ms_ = 0;
      at_ = 0;
      bus.write(0x814E, 0);
      return;
    }
    uint8_t* to = set(held ? 2 : 1);
    if (!ready_ms_) {
      uint8_t status = 0;
      if (bus.read(0x814E, &status, 1) && (status & 0x80)) {
        ready_ms_ = now_ms;
      } else if (now_ms - command_ms_ > 600) {
        end_command(bus);
        say(bus, "Command 1: the chip never says ready");
        state_ = State::kDone;
      }
      return;
    }
    const uint32_t n = kMatrixBytes - at_ < kChunk ? kMatrixBytes - at_ : kChunk;
    if (bus.read(static_cast<uint16_t>(kMatrix + at_), to + at_, n)) at_ += n;
    if (at_ < kMatrixBytes && now_ms - command_ms_ < 1200) return;
    end_command(bus);
    snprintf(text, sizeof(text), "Command 1, %s: ready after %lu ms, read after %lu", held ? "finger held" : "no finger",
             static_cast<unsigned long>(ready_ms_ - command_ms_), static_cast<unsigned long>(now_ms - command_ms_));
    say(bus, text);
    if (!held) {
      next(State::kCommandHeld);
      say(bus, "Now hold a finger still for 2 s");
      return;
    }
    snprintf(text, sizeof(text), "Finger held at %ld,%ld", static_cast<long>(x), static_cast<long>(y));
    say(bus, text);
    matrix_report(bus, to, set(1));
    state_ = State::kDone;
    say(bus, "Done");
  }
  template <typename Bus>
  void end_command(Bus& bus) {
    for (int i = 0; i < 3 && !bus.write(0x8040, 0); ++i) {
    }
    bus.write(0x814E, 0);
    command_ = false;
  }

  // The finger's place out of the matrix, beside the chip's.
  template <typename Bus>
  void track(Bus& bus, bool down, bool fresh, int32_t x, int32_t y, uint32_t now_ms) {
    if (!down) {
      if (count_) {
        if (records()[count_ - 1].ms >= 400) {
          track_report(bus);
          if (++touches_ >= kTouches) {
            state_ = State::kDone;
            say(bus, "Done");
          }
        }
        count_ = 0;
      }
      at_ = 0;
      return;
    }
    uint8_t* now = set(2);
    if (at_ < kMatrixBytes) {  // all of it once, to find the finger
      const uint32_t n = kMatrixBytes - at_ < kChunk ? kMatrixBytes - at_ : kChunk;
      if (!bus.read(static_cast<uint16_t>(kMatrix + at_), now + at_, n)) return;
      at_ += n;
      if (at_ < kMatrixBytes) return;
      row_ = 0;
      int32_t most = 0;
      for (uint32_t i = 0; i < kDrivers * kSensors; ++i) {
        const int32_t d = wide(change(i));
        if (d > most) {
          most = d;
          row_ = i / kSensors;
        }
      }
      frames_ = 0;
      return;
    }
    if (!fresh) return;
    ++frames_;
    // Every report at the start, then every third.
    if (count_ >= kRecords || (count_ > 40 && frames_ % 3)) return;
    const uint32_t first = row_ < 2 ? 0 : row_ > kDrivers - 3 ? kDrivers - 5 : row_ - 2;
    const uint32_t from = first * kSensors * 2, bytes = 5 * kSensors * 2, half = 3 * kSensors * 2;
    if (!bus.read(static_cast<uint16_t>(kMatrix + from), now + from, half) ||
        !bus.read(static_cast<uint16_t>(kMatrix + from + half), now + from + half, bytes - half)) return;
    int32_t peak = 0;
    uint32_t at = first * kSensors;
    for (uint32_t i = first * kSensors; i < (first + 5) * kSensors; ++i) {
      if (wide(change(i)) > wide(peak)) {
        peak = change(i);
        at = i;
      }
    }
    row_ = at / kSensors;
    const int32_t column = static_cast<int32_t>(at % kSensors);
    // The middle of what it changes, without the noise around it.
    int32_t sum = 0, drivers = 0, sensors = 0;
    for (uint32_t driver = first; driver < first + 5; ++driver) {
      for (int32_t sensor = column - 2; sensor <= column + 2; ++sensor) {
        if (sensor < 0 || sensor >= static_cast<int32_t>(kSensors)) continue;
        const int32_t d = (peak < 0 ? -change(driver * kSensors + sensor) : change(driver * kSensors + sensor)) - wide(peak) / 8;
        if (d <= 0) continue;
        sum += d;
        drivers += d * static_cast<int32_t>(driver);
        sensors += d * sensor;
      }
    }
    if (sum <= 0) return;
    records()[count_++] = {now_ms - since_ms_, static_cast<int16_t>(x), static_cast<int16_t>(y), static_cast<int16_t>(static_cast<int64_t>(drivers) * 100 / sum),
                           static_cast<int16_t>(static_cast<int64_t>(sensors) * 100 / sum), sum};
  }
  int32_t change(uint32_t i) { return word(set(2) + i * 2) - word(base() + i * 2); }

  template <typename Bus>
  void track_report(Bus& bus) {
    char text[230];
    snprintf(text, sizeof(text), "Drag %lu, ms chip x,y own driver,sensor (1/100) sum:", static_cast<unsigned long>(touches_ + 1));
    say(bus, text);
    int used = 0;
    for (uint32_t i = 0; i < count_; ++i) {
      const Record& r = records()[i];
      used += snprintf(text + used, sizeof(text) - used, "%lu %d,%d %d,%d %ld|", static_cast<unsigned long>(r.ms), r.x, r.y, r.driver100, r.sensor100,
                       static_cast<long>(r.sum));
      if (used > 170 || i + 1 == count_) {
        say(bus, text);
        used = 0;
      }
    }
  }

  State state_ = State::kWait;
  uint8_t* memory_ = nullptr;
  uint32_t end_ = kBytes, at_ = 0, failed_ = 0;
  uint32_t since_ms_ = 0, command_ms_ = 0, ready_ms_ = 0;
  uint32_t row_ = 0, frames_ = 0, count_ = 0, touches_ = 0;
  int32_t at_x_ = 0, at_y_ = 0;
  bool high_first_ = false, live_ = false, command_ = false, down_ = false;
};
