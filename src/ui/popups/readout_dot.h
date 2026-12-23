#pragma once

#include <cmath>
#include <cstdint>

// The height of a graph readout's dot while the finger moves. A sensor
// reports now and then and keeps its value in between, so its curve is a
// staircase: a dot exactly on it stays level and jumps 15 to 40 pixels from
// one picture to the next (user 2026-12-23: the cursor moves in stairs, on
// every device). The dot rises and falls with the curve's mean around the
// finger instead, which turns stairs into a slope and leaves a smooth curve as
// it is, without falling behind. What that puts beside the curve fades within
// a moment, so a slow finger sees the dot slide along each step and a resting
// one has it exactly on the curve.
class ReadoutDot {
 public:
  static constexpr float kFadeMs = 55.0f;

  // A new touch, new data: exactly on the curve.
  void place(int32_t curve, float mean) {
    curve_ = curve;
    mean_ = mean;
    beside_ = 0.0f;
  }

  // The finger's next place, or the same one `ms` later.
  void move(int32_t curve, float mean, uint32_t ms) {
    beside_ += (mean - mean_) - static_cast<float>(curve - curve_);
    beside_ *= std::exp(-static_cast<float>(ms) / kFadeMs);
    curve_ = curve;
    mean_ = mean;
  }

  // How far the dot is beside the curve, in whole pixels.
  int32_t beside() const { return static_cast<int32_t>(std::lround(beside_)); }

  // The mean of the rows `tops` (area_graph::column_tops, -1 in a gap) around
  // column x, the same number on both sides; `curve` without any.
  static float mean(const int16_t* tops, int32_t width, int32_t x, int32_t reach, int32_t curve) {
    if (!tops || x < 0 || x >= width) return static_cast<float>(curve);
    if (reach > x) reach = x;
    if (reach > width - 1 - x) reach = width - 1 - x;
    int32_t sum = 0, count = 0;
    for (int32_t i = x - reach; i <= x + reach; ++i) {
      if (tops[i] < 0) continue;
      sum += tops[i];
      ++count;
    }
    return count ? static_cast<float>(sum) / static_cast<float>(count) : static_cast<float>(curve);
  }

 private:
  int32_t curve_ = 0;
  float mean_ = 0.0f;
  float beside_ = 0.0f;
};
