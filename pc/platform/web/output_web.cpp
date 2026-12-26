// The panel in a web page. HomeTiles runs in worker threads; the page's script
// (web/panel.js) runs on the browser's main thread, asks for the changed part
// of the picture once per animation frame (ht_web_take) and reports every
// mouse or touch event (ht_web_pointer). With the upright layout the page gets
// the picture upright: its size swaps, take() turns the panel's picture back
// a quarter and the pointer is turned into it again.
#include <emscripten.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include <algorithm>
#include <mutex>
#include <vector>

#include "ht_output.h"

namespace {

class WebOutput : public HtOutput {
 public:
  const char* name() const override { return "a web page"; }

  bool begin(int width, int height, const uint16_t*, std::mutex*) override {
    std::lock_guard<std::mutex> lock(mutex_);
    width_ = width;
    height_ = height;
    drawn_.assign(static_cast<size_t>(width) * height, 0);
    taken_.assign(static_cast<size_t>(width) * height, 0);
    dirty_ = HtRect{0, 0, width, height};
    return true;
  }

  void present(const uint32_t* frame, HtRect r) override {
    std::lock_guard<std::mutex> lock(mutex_);
    for (int y = r.y0; y < r.y1; ++y) {
      const size_t at = static_cast<size_t>(y) * width_ + r.x0;
      memcpy(drawn_.data() + at, frame + at, static_cast<size_t>(r.x1 - r.x0) * 4);
    }
    if (dirty_.empty()) { dirty_ = r; return; }
    dirty_.x0 = std::min(dirty_.x0, r.x0);
    dirty_.y0 = std::min(dirty_.y0, r.y0);
    dirty_.x1 = std::max(dirty_.x1, r.x1);
    dirty_.y1 = std::max(dirty_.y1, r.y1);
  }

  bool touch(int& x, int& y) override { return pointer_.read(x, y); }

  void turned(bool upright) override {
    std::lock_guard<std::mutex> lock(mutex_);
    upright_ = upright;
    dirty_ = HtRect{0, 0, width_, height_};
  }

  // The page asks for a picture with every animation frame.
  bool pages_move() override { return true; }

  // The changed rectangle as tightly packed canvas pixels (red, green, blue,
  // 255), or null when nothing changed. rect: x, y, width, height, in the
  // picture as the page shows it.
  const uint32_t* take(int* rect) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (dirty_.empty()) return nullptr;
    const HtRect r = dirty_;
    dirty_ = HtRect{};
    uint32_t* to = taken_.data();
    const auto canvas = [](uint32_t c) { return 0xff000000u | (c & 0x0000ff00u) | ((c & 0xffu) << 16) | ((c >> 16) & 0xffu); };
    if (!upright_) {
      for (int y = r.y0; y < r.y1; ++y) {
        const uint32_t* from = drawn_.data() + static_cast<size_t>(y) * width_ + r.x0;
        for (int x = r.x0; x < r.x1; ++x) *to++ = canvas(*from++);
      }
      rect[0] = r.x0;
      rect[1] = r.y0;
      rect[2] = r.x1 - r.x0;
      rect[3] = r.y1 - r.y0;
      return taken_.data();
    }
    // Upright: the page's point (x, y) is the panel's (y, height - 1 - x)
    // (platform/src/device_linux_panel.cpp, put_turned).
    for (int x = r.x0; x < r.x1; ++x) {
      for (int y = r.y1 - 1; y >= r.y0; --y) *to++ = canvas(drawn_[static_cast<size_t>(y) * width_ + x]);
    }
    rect[0] = height_ - r.y1;
    rect[1] = r.x0;
    rect[2] = r.y1 - r.y0;
    rect[3] = r.x1 - r.x0;
    return taken_.data();
  }

  void pointer(int x, int y, bool down) {
    bool upright;
    { std::lock_guard<std::mutex> lock(mutex_); upright = upright_; }
    if (upright) pointer_.set(y, height_ - 1 - x, down);
    else pointer_.set(x, y, down);
  }
  // The picture as the page shows it.
  int width() { std::lock_guard<std::mutex> lock(mutex_); return upright_ ? height_ : width_; }
  int height() { std::lock_guard<std::mutex> lock(mutex_); return upright_ ? width_ : height_; }

 private:
  int width_ = 0, height_ = 0;
  bool upright_ = false;
  std::mutex mutex_;             // drawn_, taken_ and dirty_
  std::vector<uint32_t> drawn_;  // XRGB8888, written by the UI
  std::vector<uint32_t> taken_;  // what the page copies to its canvas
  HtRect dirty_;
  HtPointer pointer_;
};

WebOutput& output() { static WebOutput o; return o; }

}  // namespace

// The device asks for the screen first and for VNC second.
HtOutput* ht_output_drm() { return nullptr; }
HtOutput* ht_output_vnc() { return &output(); }

extern "C" {
EMSCRIPTEN_KEEPALIVE int ht_web_width() { return output().width(); }
EMSCRIPTEN_KEEPALIVE int ht_web_height() { return output().height(); }
EMSCRIPTEN_KEEPALIVE const uint32_t* ht_web_take(int* rect) {
  ht_panel_picture_due();
  return output().take(rect);
}
EMSCRIPTEN_KEEPALIVE void ht_web_pointer(int x, int y, int down) { output().pointer(x, y, down != 0); }
// The highest address the program's memory has reached, in bytes.
EMSCRIPTEN_KEEPALIVE unsigned ht_web_memory_used() { return static_cast<unsigned>(reinterpret_cast<uintptr_t>(sbrk(0))); }
}
