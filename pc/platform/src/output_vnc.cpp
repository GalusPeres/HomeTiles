// The panel as a VNC server, for development and for machines without a
// screen. libvncserver also speaks WebSocket on the same port, so noVNC in a
// browser connects directly.
//   HOMETILES_VNC_PORT    default 5900
//   HOMETILES_VNC_LISTEN  default 127.0.0.1: there is no password, so other
//                         machines get in only when somebody asks for it.
// Only this file's thread calls libvncserver. Its own threaded mode frees a
// WebSocket client twice when the browser goes away (tests/vnc_stress.py).
#include <arpa/inet.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <mutex>
#include <thread>
#include <vector>

#include <rfb/rfb.h>

#include "ht_output.h"

namespace {

class VncOutput : public HtOutput {
 public:
  const char* name() const override { return "VNC"; }

  bool begin(int width, int height, const uint16_t*, std::mutex*) override {
    width_ = width;
    height_ = height;
    pixels_.assign(static_cast<size_t>(width) * height, 0);
    drawn_ = pixels_;
    rfbLogEnable(0);
    screen_ = rfbGetScreen(nullptr, nullptr, width, height, 8, 3, 4);
    if (!screen_) return false;
    screen_->desktopName = "HomeTiles";
    screen_->frameBuffer = reinterpret_cast<char*>(pixels_.data());
    screen_->serverFormat.redShift = 16;
    screen_->serverFormat.greenShift = 8;
    screen_->serverFormat.blueShift = 0;
    screen_->alwaysShared = TRUE;
    screen_->deferUpdateTime = 5;
    screen_->screenData = this;
    screen_->ptrAddEvent = on_pointer;
    const char* port = getenv("HOMETILES_VNC_PORT");
    screen_->autoPort = FALSE;
    screen_->port = port && *port ? atoi(port) : 5900;
    screen_->ipv6port = 0;
    const char* listen = getenv("HOMETILES_VNC_LISTEN");
    in_addr addr{};
    if (inet_pton(AF_INET, listen && *listen ? listen : "127.0.0.1", &addr) != 1) {
      fprintf(stderr, "[Linux] HOMETILES_VNC_LISTEN is not an IPv4 address\n");
      return false;
    }
    screen_->listenInterface = addr.s_addr;
    rfbInitServer(screen_);
    if (screen_->listenSock == RFB_INVALID_SOCKET) {
      fprintf(stderr, "[Linux] VNC port %d is not free\n", screen_->port);
      return false;
    }
    std::thread([this] { serve(); }).detach();
    printf("[Linux] VNC on port %d\n", screen_->port);
    return true;
  }

  void present(const uint32_t* frame, HtRect r) override {
    std::lock_guard<std::mutex> lock(mutex_);
    copy(drawn_.data(), frame, r);
    if (dirty_.empty()) { dirty_ = r; return; }
    dirty_.x0 = std::min(dirty_.x0, r.x0);
    dirty_.y0 = std::min(dirty_.y0, r.y0);
    dirty_.x1 = std::max(dirty_.x1, r.x1);
    dirty_.y1 = std::max(dirty_.y1, r.y1);
  }

  bool touch(int& x, int& y) override { return pointer_.read(x, y); }

 private:
  void copy(uint32_t* to, const uint32_t* from, HtRect r) const {
    for (int y = r.y0; y < r.y1; ++y) {
      const size_t at = static_cast<size_t>(y) * width_ + r.x0;
      memcpy(to + at, from + at, static_cast<size_t>(r.x1 - r.x0) * 4);
    }
  }

  void serve() {
    pthread_setname_np(pthread_self(), "vnc");
    for (;;) {
      HtRect r;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        r = dirty_;
        dirty_ = HtRect{};
        if (!r.empty()) copy(pixels_.data(), drawn_.data(), r);
      }
      if (!r.empty()) rfbMarkRectAsModified(screen_, r.x0, r.y0, r.x1, r.y1);
      rfbProcessEvents(screen_, 8000);
    }
  }

  static void on_pointer(int buttons, int x, int y, rfbClientPtr client) {
    auto* self = static_cast<VncOutput*>(client->screen->screenData);
    self->pointer_.set(x, y, (buttons & 1) != 0);
    rfbDefaultPtrAddEvent(buttons, x, y, client);
  }

  int width_ = 0, height_ = 0;
  std::mutex mutex_;             // drawn_ and dirty_
  std::vector<uint32_t> drawn_;  // written by the UI
  HtRect dirty_;
  std::vector<uint32_t> pixels_;  // what the clients are sent
  rfbScreenInfoPtr screen_ = nullptr;
  HtPointer pointer_;
};

}  // namespace

HtOutput* ht_output_vnc() { static VncOutput output; return &output; }
