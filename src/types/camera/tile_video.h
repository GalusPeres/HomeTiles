#pragma once

#include <Arduino.h>
#include <lvgl.h>

#include <algorithm>

// The video of a Camera tile (docs-dev/images.md "Video"): the Bridge's
// pictures come one by one on the tile's picture topic with "/live" at its
// end. The newest one waits, is decoded beside the display
// (video/tile_video_decoder.h) and shown by the loop; then the Bridge is told
// and sends the next. So the panel sets the pace, and nothing queues up behind
// a finger, a popup or a slow network. Loop task only.
namespace tile_video {

// Between the starts of two pictures of a tile, at least: about 16 a second (the
// Bridge makes 15), and half as long again as decoding one takes. The S3's
// processor does that itself: 15 ms for a 1x1 tile, a large one takes longer and
// comes less often (until b71 every tile there waited 90 ms).
constexpr uint32_t kEveryMs = 60;
inline uint32_t everyMs(uint32_t decode_us) { return std::max<uint32_t>(kEveryMs, decode_us * 3 / 2000); }

// The decoder takes sides in steps of 16: the picture is that much larger than
// the card and stands out evenly on both sides.
inline uint16_t pictureSide(int card_side) { return static_cast<uint16_t>((card_side + 15) & ~15); }

// The card's part of the picture with its corners.
struct Window {
  uint16_t left = 0;
  uint16_t top = 0;
  uint16_t width = 0;
  uint16_t height = 0;
  uint16_t radius = 0;
  uint16_t under = 0;  // the color behind the card, native RGB565
};

lv_image_dsc_t* makeImage(uint16_t* pixels, uint16_t width, uint16_t height);
void freeImage(lv_image_dsc_t*& image);

class Player {
 public:
  Player(uint16_t width, uint16_t height) : width_(width), height_(height) {}
  ~Player();
  Player(const Player&) = delete;
  Player& operator=(const Player&) = delete;

  // Another camera, or the tile left the screen: nothing of the video stays
  // but what the tile shows.
  void stop(const char* name);
  // A picture came; the one that still waited makes room. `rests`: none is
  // decoded for now (a finger, a page that moves), so the Bridge hears of the
  // one that made room only when the video goes on and sends nothing until then.
  void arrive(const char* topic, const uint8_t* jpeg, size_t length, bool rests);
  // A picture waits and it is its time.
  bool due(uint32_t now) const { return waiting_.length && now - started_ms_ >= every_ms_ && now >= retry_ms_; }
  uint32_t waitingSince() const { return waiting_since_; }
  // Hands it to the decoder, which must be free.
  void start(uint32_t now, const Window& window);
  // The picture the tile showed until now takes the next one.
  void giveBack(lv_image_dsc_t* image);
  // Now and then a line about how the video goes.
  void log(const char* name, uint32_t now);

 private:
  friend bool collect(Player*& player, lv_image_dsc_t*& fresh, Window& window);

  // A buffer that grows with the pictures.
  struct Bytes {
    uint8_t* data = nullptr;
    size_t capacity = 0;
    size_t length = 0;
  };
  static bool fill(Bytes& bytes, const uint8_t* data, size_t length);
  static void release(Bytes& bytes);
  void answer();
  void answerOwed();
  void report(const char* name, uint32_t now, bool last);

  uint16_t width_;
  uint16_t height_;
  String topic_;
  Bytes waiting_;
  Bytes spare_;
  lv_image_dsc_t* back_ = nullptr;
  uint32_t waiting_since_ = 0;
  uint32_t started_ms_ = 0;
  uint32_t every_ms_ = kEveryMs;
  uint32_t retry_ms_ = 0;
  uint32_t owed_ = 0;  // answers kept back while the video rested
  // For the log line, since it was last written.
  uint32_t report_ms_ = 0;
  uint32_t shown_ = 0;
  uint32_t skipped_ = 0;
  uint32_t failed_ = 0;
  uint32_t bytes_ = 0;
  uint32_t decode_us_ = 0;
};

// The decoder is free for another picture.
bool decoderFree();
// True once a picture is done: `fresh` is the tile's to show (null when it could
// not be decoded), `window` as it was started with. `player` is null when its
// tile is gone. The Bridge may send the next one.
bool collect(Player*& player, lv_image_dsc_t*& fresh, Window& window);
// No tile plays: the decoder gives back what it keeps.
void rest();

}  // namespace tile_video
