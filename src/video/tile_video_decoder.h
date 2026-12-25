#pragma once

#include <stddef.h>
#include <stdint.h>

// Decodes the pictures of a Camera tile's video (types/camera/tile_video.h)
// beside the display: one picture at a time in a small task on the other core,
// so the loop that draws and reads the touch never waits for one. The P4 and
// the S31 with their JPEG hardware, the S3 with esp_new_jpeg like its camera
// popup. A decoder of its own: the popup's and the full screen's stream
// (camera_stream.*) stays as it is.
namespace tile_video_decoder {

struct Job {
  const uint8_t* jpeg = nullptr;  // stays as it is until finished()
  size_t length = 0;
  uint16_t* pixels = nullptr;  // allocPixels(width, height)
  uint16_t width = 0;          // both a multiple of 16
  uint16_t height = 0;
  // Called in the decoder's task with the decoded pixels (the corners).
  void (*finish)(uint16_t* pixels, void* user) = nullptr;
  void* user = nullptr;
};

// Native RGB565 for one picture, in PSRAM as the decoder wants it; free() it.
uint16_t* allocPixels(uint16_t width, uint16_t height);

// Loop task. False: busy, or no memory for the task.
bool start(const Job& job);
// Whether a started picture is under way or waits to be taken.
bool busy();
// Loop task: true once the started picture is done; `ok`: its pixels are good.
bool finished(bool& ok, uint32_t& took_us);
// Loop task, while no video plays: gives back what the decoder keeps between
// two pictures. Nothing while busy().
void rest();

}  // namespace tile_video_decoder
