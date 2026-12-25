#include "src/types/camera/tile_video.h"

#include <esp_heap_caps.h>
// lvgl.h no longer exports the image caches' drop calls (LVGL 9.5+).
#include <misc/cache/instance/lv_image_cache.h>
#include <misc/cache/instance/lv_image_header_cache.h>

#include "src/network/mqtt/mqtt_handlers.h"
#include "src/types/camera/picture_layout.h"
#include "src/ui/screensaver/wallpaper_cover.h"
#include "src/video/tile_video_decoder.h"

namespace tile_video {
namespace {

constexpr size_t kGrowBytes = 8 * 1024;
// PSRAM the video leaves to everything else, and the wait when there is none.
constexpr size_t kPsramReserve = 300 * 1024;
constexpr uint32_t kRetryMs = 3000;
constexpr uint32_t kReportMs = 10000;

// The picture in the decoder and what goes with it; the player's again (or
// freed, when that is gone) once it is done.
Player* g_player = nullptr;
bool g_running = false;
lv_image_dsc_t* g_image = nullptr;
uint8_t* g_jpeg = nullptr;
size_t g_jpeg_capacity = 0;
size_t g_jpeg_length = 0;
String g_topic;
Window g_window;

// In the decoder's task: the picture carries its card's corners.
void roundCorners(uint16_t* pixels, void* user) {
  const uint32_t stride = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(user));
  camera_picture_layout::round_corners(pixels + g_window.top * stride + g_window.left, g_window.width,
                                       g_window.height, g_window.radius, g_window.under,
                                       wallpaper_cover::rounded_pixel_coverage, stride);
}

}  // namespace

lv_image_dsc_t* makeImage(uint16_t* pixels, uint16_t width, uint16_t height) {
  lv_image_dsc_t* image = static_cast<lv_image_dsc_t*>(calloc(1, sizeof(lv_image_dsc_t)));
  if (!image) return nullptr;
  image->header.magic = LV_IMAGE_HEADER_MAGIC;
  image->header.cf = LV_COLOR_FORMAT_RGB565;
  image->header.w = width;
  image->header.h = height;
  image->header.stride = static_cast<uint32_t>(width) * 2;
  image->data_size = static_cast<uint32_t>(width) * height * 2;
  image->data = reinterpret_cast<const uint8_t*>(pixels);
  return image;
}

void freeImage(lv_image_dsc_t*& image) {
  if (!image) return;
  // LVGL caches decoded images by address (free_media_cover_dsc).
  lv_image_cache_drop(image);
  free(const_cast<uint8_t*>(image->data));
  free(image);
  image = nullptr;
}

bool Player::fill(Bytes& bytes, const uint8_t* data, size_t length) {
  if (bytes.capacity < length) {
    release(bytes);
    const size_t capacity = (length + kGrowBytes - 1) / kGrowBytes * kGrowBytes;
    bytes.data = static_cast<uint8_t*>(heap_caps_aligned_alloc(64, capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!bytes.data) return false;
    bytes.capacity = capacity;
  }
  memcpy(bytes.data, data, length);
  bytes.length = length;
  return true;
}

void Player::release(Bytes& bytes) {
  heap_caps_free(bytes.data);
  bytes = Bytes();
}

Player::~Player() { stop(nullptr); }

void Player::stop(const char* name) {
  if (name && shown_) report(name, millis(), true);
  // Its picture in the decoder is freed once that is done with it.
  if (g_player == this) g_player = nullptr;
  if (waiting_.length) answer();
  answerOwed();
  release(waiting_);
  release(spare_);
  freeImage(back_);
  topic_ = "";
  retry_ms_ = 0;
  report_ms_ = 0;
  shown_ = skipped_ = failed_ = bytes_ = decode_us_ = 0;
}

void Player::answer() {
  if (topic_.length()) mqttPublishTileVideoShown(topic_.c_str());
}

void Player::answerOwed() {
  for (; owed_; --owed_) answer();
}

void Player::arrive(const char* topic, const uint8_t* jpeg, size_t length, bool rests) {
  if (topic_ != topic) topic_ = topic;
  if (waiting_.length) {
    ++skipped_;
    waiting_.length = 0;
    if (rests) ++owed_;
    else answer();
  }
  if (!fill(waiting_, jpeg, length)) {
    ++failed_;
    answer();
    return;
  }
  waiting_since_ = millis();
}

void Player::start(uint32_t now, const Window& window) {
  answerOwed();
  if (!back_) {
    const size_t need = static_cast<size_t>(width_) * height_ * 2;
    uint16_t* pixels = heap_caps_get_free_size(MALLOC_CAP_SPIRAM) >= need + kPsramReserve
                           ? tile_video_decoder::allocPixels(width_, height_)
                           : nullptr;
    back_ = pixels ? makeImage(pixels, width_, height_) : nullptr;
    if (!back_) {
      free(pixels);
      Serial.printf("[CameraTile] No memory for the video: %u KB needed, %u KB of PSRAM free\n",
                    static_cast<unsigned>(need / 1024),
                    static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
      retry_ms_ = now + kRetryMs;
      waiting_.length = 0;
      answer();
      return;
    }
  }
  g_window = window;
  tile_video_decoder::Job job;
  job.jpeg = waiting_.data;
  job.length = waiting_.length;
  job.pixels = reinterpret_cast<uint16_t*>(const_cast<uint8_t*>(back_->data));
  job.width = width_;
  job.height = height_;
  job.finish = roundCorners;
  job.user = reinterpret_cast<void*>(static_cast<uintptr_t>(width_));
  if (!tile_video_decoder::start(job)) {
    // No task for it: the picture is given up, the next one tries again.
    ++failed_;
    retry_ms_ = now + kRetryMs;
    waiting_.length = 0;
    answer();
    return;
  }
  started_ms_ = now;
  g_player = this;
  g_running = true;
  g_topic = topic_;
  g_image = back_;
  back_ = nullptr;
  g_jpeg = waiting_.data;
  g_jpeg_capacity = waiting_.capacity;
  g_jpeg_length = waiting_.length;
  waiting_ = spare_;
  waiting_.length = 0;
  spare_ = Bytes();
}

void Player::report(const char* name, uint32_t now, bool last) {
  const uint32_t ms = now - report_ms_;
  if (ms && shown_) {
    Serial.printf("[CameraTile] Video %s%s: %u.%u pictures/s, %u KB and %u ms each, %u skipped, %u failed\n", name,
                  last ? " ends" : "", static_cast<unsigned>(shown_ * 1000 / ms),
                  static_cast<unsigned>(shown_ * 10000 / ms % 10), static_cast<unsigned>(bytes_ / shown_ / 1024),
                  static_cast<unsigned>(decode_us_ / shown_ / 1000), static_cast<unsigned>(skipped_),
                  static_cast<unsigned>(failed_));
  }
  report_ms_ = now;
  shown_ = skipped_ = failed_ = bytes_ = decode_us_ = 0;
}

bool decoderFree() { return !g_running; }

void Player::giveBack(lv_image_dsc_t* image) {
  if (!back_ && image && image->header.w == width_ && image->header.h == height_) back_ = image;
  else freeImage(image);
}

void Player::log(const char* name, uint32_t now) {
  if (report_ms_ && now - report_ms_ >= kReportMs) report(name, now, false);
}

bool collect(Player*& player, lv_image_dsc_t*& fresh, Window& window) {
  bool ok = false;
  uint32_t took_us = 0;
  if (!g_running || !tile_video_decoder::finished(ok, took_us)) return false;
  g_running = false;
  player = g_player;
  fresh = nullptr;
  window = g_window;
  g_player = nullptr;
  lv_image_dsc_t* image = g_image;
  Player::Bytes jpeg;
  jpeg.data = g_jpeg;
  jpeg.capacity = g_jpeg_capacity;
  const size_t length = g_jpeg_length;
  g_image = nullptr;
  g_jpeg = nullptr;
  // Also for a tile that is gone: a card built anew keeps its topic, and the
  // Bridge counts what is on its way.
  mqttPublishTileVideoShown(g_topic.c_str());
  if (!player) {
    freeImage(image);
    Player::release(jpeg);
    return true;
  }
  if (player->waiting_.capacity) player->spare_ = jpeg;
  else player->waiting_ = jpeg;
  if (ok) {
    // Its pixels changed under the address LVGL knows.
    lv_image_cache_drop(image);
    lv_image_header_cache_drop(image);
    fresh = image;
    if (!player->report_ms_) player->report_ms_ = player->started_ms_;
    ++player->shown_;
    player->bytes_ += length;
    player->decode_us_ += took_us;
    player->every_ms_ = everyMs(took_us);
  } else {
    ++player->failed_;
    player->giveBack(image);
  }
  return true;
}

void rest() {
  if (!g_running) tile_video_decoder::rest();
}

}  // namespace tile_video
