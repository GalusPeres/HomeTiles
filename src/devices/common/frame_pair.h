#pragma once

#include <stdint.h>

// Two framebuffers taken in turn: the panel shows one while the UI draws the
// next picture into the other. Before that the drawn one needs what the last
// picture changed, and nothing else: after a swap the two differ only there.
// Pure, so a host test can draw into it.
class FramePair {
 public:
  struct Area {
    int32_t x = 0, y = 0, w = 0, h = 0;
    bool empty() const { return w <= 0 || h <= 0; }
  };

  FramePair(int32_t width, int32_t height) : whole_{0, 0, width, height}, missing_(whole_) {}

  // What the drawn one lacks, to be copied from the one on show.
  const Area& missing() const { return missing_; }
  void caught_up() { missing_ = Area(); }

  void draw(int32_t x, int32_t y, int32_t w, int32_t h) {
    if (w <= 0 || h <= 0) return;
    if (drawn_.empty()) {
      drawn_ = {x, y, w, h};
      return;
    }
    const int32_t right = drawn_.x + drawn_.w > x + w ? drawn_.x + drawn_.w : x + w;
    const int32_t bottom = drawn_.y + drawn_.h > y + h ? drawn_.y + drawn_.h : y + h;
    if (x < drawn_.x) drawn_.x = x;
    if (y < drawn_.y) drawn_.y = y;
    drawn_.w = right - drawn_.x;
    drawn_.h = bottom - drawn_.y;
  }
  bool anything_drawn() const { return !drawn_.empty(); }

  // The panel shows the drawn one from here on.
  void swapped() {
    missing_ = drawn_;
    drawn_ = Area();
  }

  // Something else drew into them.
  void unknown() {
    missing_ = whole_;
    drawn_ = Area();
  }

 private:
  Area whole_;
  Area missing_;
  Area drawn_;
};
