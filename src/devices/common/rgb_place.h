#pragma once

#include <stdint.h>

// Notices an RGB picture that stands a single pixel beside its place. The S3
// sends it from PSRAM without a pause and nothing lines it up again: a pixel
// too few or too many on the way to the glass, and the picture stays shifted
// until the stream starts anew (Guition S3, user 2026-12-27: "wieder um 1 px
// verschoben"). rgb_scanout_watch.h goes by the time of an interrupt and sees
// it from about 100 pixels on only; a finer clock saw the interrupt's own delay
// (2026-12-23, ten pixels for a picture in its place).
//
// This one counts instead. Between two pictures the display engine takes
// nothing, and the DMA has filled its FIFOs as far as they go, always in the
// same pieces from the picture's first pixel on. So the bytes that wait there
// are the same in every blanking whenever one looks; a pixel too late or too
// early on the way changes them. Each framebuffer has its own number, it goes
// by where in the memory the picture begins (Guition S3, user log 2026-12-27:
// 28 and 24, through 17 pages and lists; b18 took the second one for a shift).
// What is right is learnt behind the start of engine, FIFO and DMA together,
// the only one that is sure to begin with the first pixel.
//
// Such a start also puts the picture right (rgb_stream_start.h). When it does
// not bring the right number back, the number says something else than the
// place on that board: nothing is started for it any more.
//
// Pure, so a host test can run it.
namespace rgb_place {

class Check {
 public:
  enum class Found : uint8_t {
    Nothing,   // not enough looks yet, or switched off
    Right,
    Moved,     // start it anew, and say so with started_anew()
    Back,      // right again after that
    NotCured,  // off from here on
    Unsteady,  // off from here on
  };

  // So many looks in a row have to agree.
  static constexpr uint8_t kSame = 4;
  static constexpr uint16_t kMostLooks = 200;
  // Between two starts.
  static constexpr uint32_t kPauseMs = 3000;

  // `framebuffer`: the one the panel is sent, 0 or 1.
  Found look(uint8_t framebuffer, uint32_t bytes, uint32_t now_ms) {
    if (off_ || framebuffer > 1) return Found::Nothing;
    if (framebuffer != framebuffer_) {
      framebuffer_ = framebuffer;
      forget_looks();
    }
    if (same_ && bytes == bytes_) {
      ++same_;
    } else {
      bytes_ = bytes;
      same_ = 1;
    }
    if (same_ < kSame) {
      if (++looks_ < kMostLooks) return Found::Nothing;
      off_ = true;
      return Found::Unsteady;
    }
    same_ = 0;
    looks_ = 0;
    if (!known_[framebuffer]) {
      known_[framebuffer] = true;
      right_[framebuffer] = bytes;
      return Found::Right;
    }
    if (bytes == right_[framebuffer]) {
      const bool back = started_;
      started_ = false;
      return back ? Found::Back : Found::Right;
    }
    if (started_) {
      off_ = true;
      return Found::NotCured;
    }
    if (ever_started_ && now_ms - started_ms_ < kPauseMs) return Found::Nothing;
    return Found::Moved;
  }

  void started_anew(uint32_t now_ms) {
    started_ = true;
    ever_started_ = true;
    started_ms_ = now_ms;
    same_ = 0;
    looks_ = 0;
  }

  // Something else had the stream: looks from before it do not count.
  void forget_looks() {
    same_ = 0;
    looks_ = 0;
  }

  void switch_off() { off_ = true; }
  bool on() const { return !off_; }
  bool known() const { return known_[0] && known_[1]; }
  uint32_t right(uint8_t framebuffer) const { return right_[framebuffer & 1U]; }
  uint32_t last() const { return bytes_; }

 private:
  bool off_ = false;
  bool known_[2] = {false, false};
  uint8_t framebuffer_ = 0;
  bool started_ = false;  // anew, and not seen right since
  bool ever_started_ = false;
  uint32_t started_ms_ = 0;
  uint8_t same_ = 0;
  uint16_t looks_ = 0;
  uint32_t bytes_ = 0;
  uint32_t right_[2] = {0, 0};
};

// From when on, and until when, one can look in a blanking of that length: the
// panel's last pixels are out and the FIFOs full, and a start anew is over
// before the next picture. 0: too short.
constexpr uint32_t kFromUs = 200;
constexpr uint32_t kBeforeUs = 500;
constexpr bool looks_now(uint32_t since_end_us, uint32_t blank_us) {
  return blank_us > kFromUs + kBeforeUs && since_end_us >= kFromUs && since_end_us <= blank_us - kBeforeUs;
}

// The numbers of a run of pictures, for a test build's log: with which picture
// they changed.
struct Trace {
  static constexpr int kPlaces = 6;
  uint16_t pictures = 0;
  uint8_t changes = 0;           // kept: the first kPlaces of them
  uint16_t picture[kPlaces] = {};
  uint16_t bytes[kPlaces] = {};

  void add(uint32_t number, uint32_t waiting) {
    ++pictures;
    if (changes && changes <= kPlaces && bytes[changes - 1] == waiting) return;
    if (changes < kPlaces) {
      picture[changes] = static_cast<uint16_t>(number);
      bytes[changes] = static_cast<uint16_t>(waiting);
    }
    if (changes <= kPlaces) ++changes;
  }
};

}  // namespace rgb_place
