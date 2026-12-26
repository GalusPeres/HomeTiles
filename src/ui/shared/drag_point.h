#pragma once

#include <stdint.h>

#include "src/ui/navigation/page_slide_motion.h"

// Where a control that is dragged goes, the same way on every device. Every
// touch chip looks for the finger at times of its own and trembles by some
// pixels, and the panel shows its pictures at others: a control that went to
// the newest place, or along the line through the last ones alone, stood still
// in one picture and jumped in the next, went back under a slow finger and
// never lay still under a resting one (user 2026-12-23, b39 and b40). So it has
// a speed of its own, as a page has (page_slide::Motion), and takes over the
// finger's bit by bit: a slow one more calmly, a quick one with little delay,
// and it brakes harder than it speeds up and never goes beyond the finger's
// newest places, so it stops where the finger does. One step for every picture
// of the panel, drawn or not. Nothing here is measured for one chip:
// test-drag-frames-lvgl.mjs runs it with places every 9 to 25 ms.
class DragFollower {
 public:
  struct Place {
    int32_t x = 0;
    int32_t y = 0;
  };

  void begin(int32_t x, int32_t y, uint32_t us) {
    x_.begin(x, us);
    y_.begin(y, us);
    seen_ = {x, y};
    seen_us_ = read_us_ = step_us_ = us;
    waits_ = false;
  }

  // A reading. Only another place is a new one; it came between the last two
  // readings.
  void read(int32_t x, int32_t y, uint32_t us) {
    const uint32_t since_us = us - read_us_;
    read_us_ = us;
    if (x != seen_.x || y != seen_.y) {
      count_waiting();
      const bool far = x - seen_.x >= kFar || seen_.x - x >= kFar || y - seen_.y >= kFar || seen_.y - y >= kFar;
      seen_ = {x, y};
      seen_us_ = us - (since_us < kReportUs ? since_us : kReportUs) / 2;
      // Some chips move their last place before a lift, by up to 20 pixels. One
      // that far from a slow finger counts when the next has come as well; a
      // shorter jump hardly moves the control in that time.
      if (far && !x_.quick() && !y_.quick()) waits_ = true;
      else add(seen_us_);
    } else if (us - seen_us_ > kRestsUs) {
      // Another one would have come: the finger rests there.
      count_waiting();
      seen_us_ = us - kReportUs / 2;
      add(seen_us_);
    }
  }

  // The control's place in the picture that is drawn at `us`.
  Place follow(uint32_t us, uint32_t period_us) {
    int32_t pictures = (static_cast<int32_t>(us - step_us_) + static_cast<int32_t>(period_us) / 2) / static_cast<int32_t>(period_us);
    if (pictures < 1) pictures = 1;
    if (pictures > 4) pictures = 4;
    for (int32_t i = pictures - 1; i >= 0; --i) {
      x_.step(us - static_cast<uint32_t>(i) * period_us, period_us);
      y_.step(us - static_cast<uint32_t>(i) * period_us, period_us);
    }
    step_us_ = us;
    return {x_.shown, y_.shown};
  }

 private:
  // No chip is much slower; between readings further apart the new place is
  // taken to have come this much before the last at most.
  static constexpr uint32_t kReportUs = 20000;
  // Longer than any chip takes for its next place: b40 took 22 ms for a rest
  // and stopped a slow finger's control again and again.
  static constexpr uint32_t kRestsUs = 45000;
  static constexpr int32_t kFar = 9;

  struct Axis {
    // The part of what is missing that kPartUs make up for, so a control goes
    // the same way on every panel: of a slow finger, and of one from
    // kQuickSpeed on.
    static constexpr float kPartUs = 14600.0f;
    static constexpr float kCalm = 0.06f;
    static constexpr float kQuick = 0.7f;
    static constexpr float kQuickSpeed = 600.0f;
    static constexpr float kBrakes = 0.9f;

    page_slide::Finger finger;
    float place = 0.0f;
    float speed = 0.0f;  // pixels in a picture
    float finger_speed = 0.0f;
    int32_t shown = 0;

    void begin(int32_t at, uint32_t us) {
      finger.begin(page_slide::Follow{});
      finger.add(at, us);
      place = static_cast<float>(at);
      speed = finger_speed = 0.0f;
      shown = at;
    }
    // The control's own speed: the line's swings with a trembling finger.
    bool quick() const { return speed >= 1.0f || speed <= -1.0f; }

    void step(uint32_t us, uint32_t period_us) {
      page_slide::Finger::Line line;
      if (!finger.at(us, line)) return;
      finger_speed = static_cast<float>(line.speed);
      const float own = finger_speed * static_cast<float>(period_us) * 1e-6f;
      if (line.turned && size(own) < size(speed)) speed = own;
      const float gap = static_cast<float>(line.place16) / 16.0f - finger_speed * static_cast<float>(finger.later_us()) * 1e-6f - place - speed;
      float part = kCalm + (kQuick - kCalm) * least(size(finger_speed) / kQuickSpeed, 1.0f);
      // Far behind it hurries.
      const float hurry = least(size(gap) / 60.0f, kQuick);
      if (hurry > part) part = hurry;
      if (gap * speed < 0.0f) {
        const float brake = kBrakes * least(size(speed) / 2.0f, 1.0f);
        if (brake > part) part = brake;
      }
      part = least(part * static_cast<float>(period_us) / kPartUs, 0.95f);
      const float was = place;
      place += speed + gap * part;
      speed += gap * part * part * 0.55f;
      if (size(finger_speed) < 20.0f) speed *= 0.75f;
      // Never beyond what the chip saw: where the finger stops, so does the
      // control. It went where the finger would have been next, up to 15 pixels
      // past it on a slider of 180, and sprang back (live demo, user 2026-12-26).
      const bool forward = place > was;
      const float most = static_cast<float>(finger.farthest16(forward)) / 16.0f;
      if (forward ? place > most : place < most) place = (forward ? was > most : was < most) ? was : most;
      // Whole pixels with one of play: nothing flickers between two.
      const float off = place - static_cast<float>(shown);
      if (off >= 1.0f || off <= -1.0f) shown = static_cast<int32_t>(place + (place < 0.0f ? -0.5f : 0.5f));
    }
    static float size(float v) { return v < 0.0f ? -v : v; }
    static float least(float a, float b) { return a < b ? a : b; }
  };

  void add(uint32_t us) {
    x_.finger.add(seen_.x, us);
    y_.finger.add(seen_.y, us);
  }
  void count_waiting() {
    if (!waits_) return;
    waits_ = false;
    add(seen_us_);
  }

  Axis x_;
  Axis y_;
  Place seen_;
  uint32_t seen_us_ = 0;
  uint32_t read_us_ = 0;
  uint32_t step_us_ = 0;
  bool waits_ = false;  // the place seen last does not count yet
};
