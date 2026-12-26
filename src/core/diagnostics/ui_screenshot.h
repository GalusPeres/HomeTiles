#pragma once

#include <stddef.h>
#include <stdint.h>

// A picture of what the panel shows, as a JPEG in PSRAM. It needs no microSD
// card: until v0.9.13 the finished JPEG was written to the card only to be read
// back for the download, and a panel without a card had no screenshot at all.
namespace ui_screenshot {

// Owns the JPEG.
class Picture {
 public:
  Picture() = default;
  ~Picture() { reset(); }
  Picture(const Picture&) = delete;
  Picture& operator=(const Picture&) = delete;

  const uint8_t* data() const { return data_; }
  size_t size() const { return size_; }
  void reset();
  // Takes over a heap block.
  void own(uint8_t* data, size_t size);

 private:
  uint8_t* data_ = nullptr;
  size_t size_ = 0;
};

// The loop's task only (it draws the page once more). False: `error` says why,
// in English.
bool take(Picture& out, const char*& error);

}  // namespace ui_screenshot
