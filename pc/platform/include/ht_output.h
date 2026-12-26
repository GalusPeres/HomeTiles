#pragma once
// Where the finished picture goes and where touches come from. The device
// (platform/src/device_linux_panel.cpp) picks one output at the start.
#include <stdint.h>

#include <deque>
#include <mutex>

struct HtRect {
  int x0 = 0, y0 = 0, x1 = 0, y1 = 0;  // x1, y1 are outside
  bool empty() const { return x1 <= x0 || y1 <= y0; }
};

class HtOutput {
 public:
  virtual ~HtOutput() = default;
  virtual const char* name() const = 0;
  // `picture` is the panel's own RGB565 picture, guarded by `guard`; both stay.
  virtual bool begin(int width, int height, const uint16_t* picture, std::mutex* guard) = 0;
  // True: the screen's hardware takes that picture as it is and dims it, so
  // show() and dim() are used. False: present() gets a converted, dimmed one.
  virtual bool direct() const { return false; }
  // Called with the guard held.
  virtual void show(HtRect /*dirty*/) {}
  virtual void dim(int /*level, 0 to 256*/) {}
  // XRGB8888, the whole frame; only `dirty` changed since the last call.
  virtual void present(const uint32_t* frame, HtRect dirty) = 0;
  // True while pressed. A tap shorter than one poll is still reported once.
  virtual bool touch(int& x, int& y) = 0;
  // True when the screen has its own backlight; else the picture is dimmed.
  virtual bool backlight(int /*percent*/) { return false; }
  // The upright layout: the picture holds it a quarter turned (the UI's top
  // at the left edge). A screen that can stand upright itself shows it turned
  // a quarter clockwise and turns its touches back into the picture; the
  // others show the picture as it is, like a panel mounted upright.
  // Called with the guard held.
  virtual void turned(bool /*upright*/) {}
  // A page begins to follow the finger. True: until it stands, this output
  // calls ht_panel_picture_due() before every picture it shows, in step with
  // the screen. False: the panel moves the page 60 times a second by itself.
  // Called with the guard held.
  virtual bool pages_move() { return false; }
};

// Puts the next picture of a moving page together, for an output that shows it
// right after (platform/src/device_linux_panel.cpp). False: no page moves.
// Not with the guard held.
bool ht_panel_picture_due();

HtOutput* ht_output_vnc();
HtOutput* ht_output_drm();
// The PC program's window (platform/desktop/output_window.cpp).
HtOutput* ht_output_window();

// Pointer events from another thread, read by the UI's touch poll. Every press
// and release is delivered on its own, so a tap or a swipe that is over before
// the next poll still arrives as one; movement in between is merged.
class HtPointer {
 public:
  void set(int x, int y, bool down);
  bool read(int& x, int& y);

 private:
  struct State { int x, y; bool down; };
  std::mutex mutex_;
  std::deque<State> waiting_;
  State shown_{0, 0, false};
};
