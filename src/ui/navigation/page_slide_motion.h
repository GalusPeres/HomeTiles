#pragma once

#include <stdint.h>

// Where a page slide stands: how far the new page has come in, in pixels of
// the screen's width. The finger sets where it should be; next() is asked once
// for every picture the panel shows, from its interrupt, so the slide moves in
// every picture even while the loop draws a page. Whole numbers only.
namespace page_slide {

// Where the finger is when a picture is shown. Its points come at uneven times
// and tremble by a few pixels; a page that goes to the newest one moved 0.6
// pixels in one picture and 3 in the next (V2 b20, 240 pictures a second). A
// straight line through the last points says where the finger is now and how
// fast it goes.
// How a page follows. A chip whose points tremble or come late needs a calm
// page; one that is at the finger with every point does not: 16 instead of 110
// ms behind a slow finger on the Guition S3, as even as before.
struct Follow {
  int32_t calm = 15;  // of 256, for a slow finger
  int32_t quick = 102;
  uint32_t window_us = 80000;
  uint32_t short_us = 35000;
};
constexpr Follow kAtTheFinger{150, 150, 50000, 30000};

class Finger {
 public:
  struct Line {
    int32_t place16 = 0;  // in 1/16 pixels
    int32_t speed = 0;    // pixels per second
    bool turned = false;  // it stopped or turned round just now
  };

  void begin(const Follow& follow) {
    count_ = 0;
    window_us_ = follow.window_us;
    short_us_ = follow.short_us;
  }
  void clear() { count_ = 0; }
  void add(int32_t place, uint32_t us) {
    if (count_ == kPoints) {
      for (uint32_t i = 1; i < kPoints; ++i) points_[i - 1] = points_[i];
      --count_;
    }
    points_[count_].place16 = place * 16;
    points_[count_].us = us;
    count_ = count_ + 1;
  }

  // When the last point came; 0: none yet.
  __attribute__((always_inline)) inline uint32_t last_us() const {
    const uint32_t count = count_;
    return count ? points_[count - 1].us : 0;
  }
  // The line of a finger that has only just begun to pull. Many a chip holds a
  // finger that starts for up to 100 ms and then gives its way in one or two
  // leaps, 39 and 73 pixels on the Waveshare 4B for a finger that goes 8 in
  // that time (video 2026-12-26). So it is not beyond its last point, and as
  // fast as on its whole way so far, or since `start_us`, the last point the
  // page started with, once there is a newer one.
  __attribute__((always_inline)) inline void begins(Line& line, uint32_t start_us) const {
    const uint32_t count = count_;
    if (!count) return;
    const Point& last = points_[count - 1];
    uint32_t from = 0;
    while (last.us != start_us && from + 1 < count && points_[from].us != start_us) ++from;
    const int32_t way16 = last.place16 - points_[from].place16;
    const uint32_t took_us = last.us - points_[from].us;
    line.speed = took_us ? static_cast<int32_t>(static_cast<int64_t>(way16) * 62500 / static_cast<int64_t>(took_us)) : 0;
    if (line.speed >= 0 ? line.place16 > last.place16 : line.place16 < last.place16) line.place16 = last.place16;
  }

  __attribute__((always_inline)) inline int32_t last_place16() const {
    const uint32_t count = count_;
    return count ? points_[count - 1].place16 : 0;
  }
  // Where a page has to stop that goes on, forward or back, while the finger
  // slows down or lies still. False: it goes on as the line does. That one is
  // through the last 80 ms and still moves when the finger has stopped: the page
  // ran 9 to 15 pixels past it and crept back for half a second (measured in the
  // live demo, user 2026-12-26). `speed`: the line's, and then the finger's
  // newest one.
  __attribute__((always_inline)) inline bool stops(uint32_t now_us, bool forward, int32_t& speed, int32_t& place16) const {
    const uint32_t count = count_;
    if (count < 2) return false;
    const Point& last = points_[count - 1];
    int32_t far16 = last.place16;
    uint32_t from = count - 1;
    while (from > 0 && (from == count - 1 || last.us - points_[from - 1].us <= kNewestUs)) {
      --from;
      if (forward ? points_[from].place16 > far16 : points_[from].place16 < far16) far16 = points_[from].place16;
    }
    const int32_t age_us = static_cast<int32_t>(now_us - last.us);
    const int32_t took_us = static_cast<int32_t>(last.us - points_[from].us);
    int32_t newest = 0;
    // No new point for a while: it lies still. Not sooner, a loop that was held
    // up tells of the next one late (Waveshare 4B, test-page-finger-read-again).
    if (took_us > 0 && age_us <= kBeyondUs) {
      newest = static_cast<int32_t>(static_cast<int64_t>(last.place16 - points_[from].place16) * 62500 / took_us);
      if (forward ? newest < 0 : newest > 0) newest = 0;
      const int32_t size = newest < 0 ? -newest : newest, line = speed < 0 ? -speed : speed;
      if (size * 8 >= line * 5 && size >= kSlow) return false;
    }
    speed = newest;
    place16 = far16;
    if (age_us > kBackUs) place16 += static_cast<int32_t>(static_cast<int64_t>(newest) * 16 * (age_us - kBackUs) / 1000000);
    return true;
  }
  // For a control that is dragged (drag_point.h): the farthest place, that way,
  // of the newest points, what the chip saw.
  int32_t farthest16(bool forward) const {
    const uint32_t count = count_;
    if (!count) return 0;
    const Point& last = points_[count - 1];
    int32_t far16 = last.place16;
    for (uint32_t i = count - 1; i-- > 0 && last.us - points_[i].us <= kNewestUs;) {
      if (forward ? points_[i].place16 > far16 : points_[i].place16 < far16) far16 = points_[i].place16;
    }
    return far16;
  }
  // How much later than the place the line gives (kBackUs ago) one lies between
  // two points that are known, for a chip whose points are far apart.
  int32_t later_us() const {
    const uint32_t count = count_;
    if (count < 3) return 0;
    const uint32_t first = count > 5 ? count - 5 : 0;
    const int32_t apart = static_cast<int32_t>((points_[count - 1].us - points_[first].us) / (count - 1 - first));
    return apart <= kBackUs ? 0 : apart < kBackUs + 14000 ? apart - kBackUs : 14000;
  }
  // Only the last ones count from here on.
  __attribute__((always_inline)) inline void keep_last(uint32_t most) {
    const uint32_t count = count_;
    if (count <= most) return;
    for (uint32_t i = 0; i < most; ++i) points_[i] = points_[count - most + i];
    count_ = most;
  }

  // False: no point yet.
  __attribute__((always_inline)) inline bool at(uint32_t now_us, Line& line) const {
    const uint32_t count = count_;
    if (!count) return false;
    const Point& last = points_[count - 1];
    line.place16 = last.place16;
    line.speed = 0;
    line.turned = false;
    if (!fit(count, now_us, window_us_, 3, line)) return true;
    // Far from the last point: a finger that stopped or turned round. Only the
    // newest points count then.
    const int32_t age_us = static_cast<int32_t>(now_us - last.us);
    const int32_t there16 = line.place16 + static_cast<int32_t>(static_cast<int64_t>(line.speed) * 16 * (kBackUs - age_us) / 1000000);
    if (last.place16 - there16 > kTurned16 || there16 - last.place16 > kTurned16) {
      Line fresh = line;
      if (fit(count, now_us, short_us_, 2, fresh)) line = fresh;
      line.turned = true;
    }
    // Never far beyond what the chip saw.
    const int32_t most16 = static_cast<int32_t>(static_cast<int64_t>(line.speed < 0 ? -line.speed : line.speed) * 16 * kBeyondUs / 1000000) + 32;
    if (line.place16 > last.place16 + most16) line.place16 = last.place16 + most16;
    if (line.place16 < last.place16 - most16) line.place16 = last.place16 - most16;
    return true;
  }

 private:
  static constexpr uint32_t kPoints = 12;
  // The place this long ago: a little late, but between points that are known.
  static constexpr int32_t kBackUs = 12000;
  static constexpr int32_t kBeyondUs = 32000;
  static constexpr int32_t kTurned16 = 72;
  static constexpr uint32_t kNewestUs = 30000;
  static constexpr int32_t kSlow = 20;  // pixels a second
  static constexpr uint32_t kTickUs = 64;

  struct Point {
    int32_t place16;
    uint32_t us;
  };

  // The line through the points of the last `window_us`, at least `least`.
  __attribute__((always_inline)) inline bool fit(uint32_t count, uint32_t now_us, uint32_t window_us, uint32_t least, Line& line) const {
    int32_t n = 0, times = 0, places = 0, squares = 0;
    int64_t products = 0;
    for (uint32_t i = 0; i < count; ++i) {
      const uint32_t age_us = now_us - points_[i].us;
      if (age_us > window_us) continue;
      const int32_t t = -static_cast<int32_t>(age_us / kTickUs);
      ++n;
      times += t;
      places += points_[i].place16;
      squares += t * t;
      products += static_cast<int64_t>(t) * points_[i].place16;
    }
    if (n < static_cast<int32_t>(least)) return false;
    const int64_t below = static_cast<int64_t>(n) * squares - static_cast<int64_t>(times) * times;
    if (below <= 0) return false;
    const int64_t above = products * n - static_cast<int64_t>(times) * places;
    constexpr int32_t kBackTicks = kBackUs / static_cast<int32_t>(kTickUs);
    line.place16 = static_cast<int32_t>((places + above * (-kBackTicks * n - times) / below) / n);
    // 1/16 pixels in 64 us are 15625/16 pixels in a second.
    line.speed = static_cast<int32_t>(above * 15625 / (below * 16));
    return true;
  }

  Point points_[kPoints] = {};
  volatile uint32_t count_ = 0;
  uint32_t window_us_ = Follow{}.window_us;
  uint32_t short_us_ = Follow{}.short_us;
};

class Motion {
 public:
  // `limit`: how far it may come in before the new page is drawn (open()).
  void begin(int32_t width, int32_t limit, const Follow& follow = Follow{}) {
    width_ = width;
    limit_ = limit;
    follow_ = follow;
    finger_.begin(follow);
    fresh_ = true;
    begins_ = kBegins;
    place_ = 0;
    place256_ = 0;
    speed65536_ = 0;
    settling_ = false;
    settled_ = false;
  }
  void open() { limit_ = width_; }

  // The finger was there at that time.
  void follow(int32_t distance, uint32_t us) {
    if (!settling_) finger_.add(distance, us);
  }
  // There, without a finger.
  void go(int32_t distance, uint32_t us) {
    if (settling_) return;
    finger_.clear();
    finger_.add(distance, us);
  }

  // Lets go: on to the new page (forward) or back. `speed` is the finger's, in
  // pixels per second towards that end; a quick one ends sooner.
  void settle(bool forward, int32_t speed, uint32_t now_us) {
    from_ = place_;
    to_ = forward ? width_ : 0;
    const int32_t way = to_ > from_ ? to_ - from_ : from_ - to_;
    // The curve starts three times as fast as an even one: this long, it goes
    // on at the finger's own speed.
    const uint32_t longest_us = kSettleUs + static_cast<uint32_t>(width_) * kSettlePerPixelUs;
    uint32_t us = longest_us;
    if (speed > 0) {
      const uint64_t own = static_cast<uint64_t>(way) * 3000000U / static_cast<uint32_t>(speed);
      if (own < us) us = static_cast<uint32_t>(own);
    }
    // A short way takes less time than the whole width.
    const uint32_t by_way = kShortestUs + static_cast<uint32_t>(
        static_cast<uint64_t>(longest_us - kShortestUs) * static_cast<uint32_t>(way) / static_cast<uint32_t>(width_ > 0 ? width_ : 1));
    if (us > by_way) us = by_way;
    if (us < kShortestUs) us = kShortestUs;
    // No page came: the one that gave way springs back like a rubber band.
    if (!forward && limit_ < width_) us = kSpringsBackUs;
    lasts_us_ = us;
    since_us_ = now_us;
    settled_ = false;
    settling_ = true;
  }

  // To the end of the way at once (another touch, a popup).
  void jump() {
    if (!settling_) return;
    lasts_us_ = 0;
  }

  // The place in the picture that starts now.
  __attribute__((always_inline)) inline int32_t next(uint32_t now_us) {
    if (settling_) {
      const uint32_t gone = now_us - since_us_;
      if (gone >= lasts_us_) {
        place_ = to_;
        settled_ = true;
        return place_;
      }
      // Slows down towards the end: what is left shrinks with its cube.
      const int64_t left = 1024 - static_cast<int64_t>(gone) * 1024 / lasts_us_;
      place_ = to_ - static_cast<int32_t>((static_cast<int64_t>(to_ - from_) * left * left * left) >> 30);
      return place_;
    }
    follow_finger(now_us);
    return place_;
  }

  int32_t place() const { return place_; }
  bool settling() const { return settling_; }
  // The end is in the picture that is being shown.
  bool settled() const { return settled_; }

 private:
  static constexpr uint32_t kShortestUs = 80000;
  static constexpr uint32_t kSpringsBackUs = 200000;
  // The longest way: 140 ms over the V2's 1280 pixels, 120 over the S3's 480.
  // With 210 and 150 most of a page turn was this run after the finger, 205 of
  // 285 ms on the V2, and swiping felt slow (user 2026-12-23).
  static constexpr uint32_t kSettleUs = 108000;
  static constexpr uint32_t kSettlePerPixelUs = 25;

  // The page has a speed of its own and takes over the finger's bit by bit,
  // so it moves evenly from picture to picture: a slow one more calmly, a
  // fast one with less delay.
  __attribute__((always_inline)) inline void follow_finger(uint32_t now_us) {
    // The first picture has none before it: taken for 50 ms after one, the page
    // went three pictures ahead of the finger and then back.
    const uint32_t gone_us = fresh_ ? kFirstPictureUs : now_us - last_us_;
    last_us_ = now_us;
    // Until the chip has told of it often enough since the page started.
    if (begins_ && (fresh_ || finger_.last_us() != known_us_)) {
      // The chip's leaps are behind it then.
      if (fresh_) start_us_ = finger_.last_us();
      else if (--begins_ == 0) finger_.keep_last(kBegins + 1);
      known_us_ = finger_.last_us();
    }
    Finger::Line finger;
    if (!finger_.at(now_us, finger)) return;
    if (begins_) finger_.begins(finger, start_us_);
    const int32_t was256 = place256_;
    const int32_t picture_us = gone_us > 50000U ? 50000 : static_cast<int32_t>(gone_us);
    const int32_t quick = finger.speed < 0 ? -finger.speed : finger.speed;
    // The finger's way in one picture, in 1/65536 pixels.
    const int32_t own = static_cast<int32_t>(static_cast<int64_t>(finger.speed) * picture_us * 4096 / 62500);
    const int32_t slow_down = speed65536_ < 0 ? -speed65536_ : speed65536_;
    if (finger.turned && (own < 0 ? -own : own) < slow_down) speed65536_ = own;
    int32_t gap = finger.place16 * 16 - place256_ - speed65536_ / 256;
    const int32_t wide = gap < 0 ? -gap : gap;
    if (wide > kCatchUp256 || fresh_) {
      // Far behind, as when the new page has just been drawn, or on its first
      // picture: most of the way at once, then along with the finger.
      fresh_ = false;
      speed65536_ = own;
      place256_ += own / 256 + (finger.place16 * 16 - place256_ - own / 256) * 5 / 8;
    } else {
      int32_t part = follow_.calm + (follow_.quick - follow_.calm) * (quick < 500 ? quick : 500) / 500;
      const int32_t by_gap = wide / 60;
      if (by_gap > part) part = by_gap > follow_.quick ? follow_.quick : by_gap;
      place256_ += speed65536_ / 256 + gap * part / 256;
      speed65536_ += gap * (part * part * 141 / 256) / 256;
      // Where the finger rests, the page comes to rest.
      if (quick < 20) speed65536_ -= speed65536_ / 4;
    }
    // Nor with its own speed past a finger that is not known yet.
    if (begins_) {
      const int32_t told256 = finger_.last_place16() * 16;
      const bool past = told256 >= was256 ? place256_ > told256 : place256_ < told256;
      if (past) {
        place256_ = told256;
      }
    }
    // It stops where the finger does.
    if (place256_ != was256) {
      const bool forward = place256_ > was256;
      int32_t newest = finger.speed, there16 = 0;
      const bool stops = finger_.stops(now_us, forward, newest, there16);
      const int32_t there256 = there16 * 16;
      if (stops && (forward ? place256_ > there256 : place256_ < there256)) {
        place256_ = (forward ? was256 > there256 : was256 < there256) ? was256 : there256;
        speed65536_ = static_cast<int32_t>(static_cast<int64_t>(newest) * picture_us * 4096 / 62500);
      }
    }
    const int32_t most256 = limit_ * 256;
    if (place256_ < 0 || place256_ > most256) {
      place256_ = place256_ < 0 ? 0 : most256;
      speed65536_ = 0;
    }
    place_ = (place256_ + 128) / 256;
  }

  static constexpr int32_t kCatchUp256 = 40 * 256;
  static constexpr uint32_t kFirstPictureUs = 16000;
  static constexpr int32_t kBegins = 4;

  Finger finger_;
  Follow follow_;
  bool fresh_ = true;  // no picture yet
  int32_t begins_ = kBegins;  // so many points more until the finger is known
  uint32_t known_us_ = 0;
  uint32_t start_us_ = 0;
  uint32_t last_us_ = 0;
  int32_t place256_ = 0;     // in 1/256 pixels
  int32_t speed65536_ = 0;   // of the page, in 1/65536 pixels per picture
  int32_t width_ = 0;
  volatile int32_t limit_ = 0;
  volatile int32_t place_ = 0;
  int32_t from_ = 0;
  int32_t to_ = 0;
  uint32_t since_us_ = 0;
  volatile uint32_t lasts_us_ = 0;
  volatile bool settling_ = false;
  volatile bool settled_ = false;
};

// The finger's speed over its last points, in pixels per second.
class Speed {
 public:
  void clear() { count_ = 0; }
  void add(int32_t x, uint32_t now_ms) {
    // Against the place it last moved to, not the point before: a slow finger
    // goes less than a pixel from one reading to the next.
    if (count_ == 0 || x - moved_x_ > kTremble || moved_x_ - x > kTremble) {
      moved_x_ = x;
      moved_ms_ = now_ms;
    }
    if (count_ == kPoints) {
      for (uint32_t i = 1; i < kPoints; ++i) points_[i - 1] = points_[i];
      --count_;
    }
    points_[count_++] = {x, now_ms};
  }
  // Points older than kWindowMs say nothing about how it was let go; a finger
  // that rested before the lift has no speed.
  int32_t at(uint32_t now_ms) const {
    if (count_ < 2) return 0;
    const Point& last = points_[count_ - 1];
    if (now_ms - last.ms > kRestMs) return 0;
    for (uint32_t i = 0; i + 1 < count_; ++i) {
      if (now_ms - points_[i].ms > kWindowMs) continue;
      const int32_t ms = static_cast<int32_t>(last.ms - points_[i].ms);
      return ms > 0 ? (last.x - points_[i].x) * 1000 / ms : 0;
    }
    return 0;
  }
  // The finger lay still before it was lifted: a moment, or held there.
  bool rested(uint32_t now_ms) const { return count_ == 0 || now_ms - moved_ms_ > kRestMs; }
  bool held(uint32_t now_ms) const { return count_ == 0 || now_ms - moved_ms_ > kHeldMs; }

 private:
  static constexpr uint32_t kPoints = 8;
  static constexpr uint32_t kWindowMs = 90;
  static constexpr uint32_t kRestMs = 70;
  static constexpr uint32_t kHeldMs = 300;
  static constexpr int32_t kTremble = 2;
  struct Point {
    int32_t x;
    uint32_t ms;
  };
  Point points_[kPoints] = {};
  uint32_t count_ = 0;
  uint32_t moved_ms_ = 0;
  int32_t moved_x_ = 0;
};

// How the finger let go, along the way towards the new page.
struct Release {
  int32_t moved = 0;      // from where it came down, in pixels
  int32_t place = 0;      // how far the new page has come in with it
  int32_t length = 0;     // how far it goes
  int32_t speed = 0;      // at the end, in pixels per second
  uint32_t held_ms = 0;   // the whole touch
  bool rested = false;    // it lay still for a moment before the lift
  bool held = false;      // or longer: the page was looked at, not swiped
  bool direct = false;    // the places are the finger's own, without a jump at the lift
};

// The speed that counts: a flick is over after a few points, on the Guition
// S3 often with the same one twice, so a short touch goes by its whole way.
constexpr int32_t release_speed(const Release& r) {
  constexpr uint32_t kFlickMs = 300;
  const int32_t whole = r.held_ms > 0 && r.held_ms <= kFlickMs && !r.rested
                            ? static_cast<int32_t>(static_cast<int64_t>(r.moved) * 1000 / static_cast<int64_t>(r.held_ms))
                            : 0;
  // One that turned round at the end is no flick any more.
  return r.speed < 0 || r.speed >= whole ? r.speed : whole;
}

// Whether the page turns, like on a phone (user 2026-12-23): a quick finger
// turns it, away from a tap that slipped; one that held the page still or
// pulled it back leaves the page that fills more of the screen.
constexpr bool turns(const Release& r, int32_t distance) {
  constexpr int32_t kQuick = 300;
  // Pulled a swipe's way and let go, however slowly: turns. Half of the V2's
  // screen are 11 cm, on a phone 3; pages that were pulled 1 to 4 cm all sprang
  // back (b27: 16 on the V2, 5 on the S3; b20: 49 pixels in 204 ms). A finger
  // that lifts often rolls back a little.
  constexpr int32_t kRollsBack = 90;
  if (!r.held && r.moved >= distance && r.speed > -kRollsBack) return true;
  const int32_t speed = release_speed(r);
  if (speed < -kQuick) return false;
  // Where a chip moves its last point before the lift, a quick one needs more
  // of the way. S3 b35: 14 pixels in 60 ms went back, and the user swiped again.
  if (speed > kQuick && r.moved * 3 >= (r.direct ? distance : distance * 2)) return true;
  return r.place * 2 >= r.length;
}

// How far the first and the last page give way to a finger that pulls on: as
// LVGL's lists beyond their end by a quarter of its way (ELASTIC_SLOWNESS_FACTOR),
// and less and less, never `most`.
constexpr int32_t gives_way(int32_t distance, int32_t most) {
  return distance <= 0 ? 0 : static_cast<int32_t>(static_cast<int64_t>(most) * distance / (distance + 4 * most));
}

// A point that far back within a moment is another touch: the finger was
// lifted and set down for the next swipe between two readings (S3 b20: 287
// pixels in 10 ms).
constexpr bool another_touch(int32_t last, int32_t now, uint32_t gone_ms, int32_t length) {
  return last - now > length / 4 && gone_ms < 40;
}

}  // namespace page_slide
