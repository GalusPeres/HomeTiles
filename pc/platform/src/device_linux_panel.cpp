// The Linux panel behind the device interface of HomeTiles. LVGL delivers a
// frame in bands; they collect here and reach the output in one piece after
// the last one, so no half-drawn frame is ever shown.
#include "src/devices/linux_panel/device_linux_panel.h"

#include <LittleFS.h>
#include <esp_timer.h>
#include <lvgl.h>

#include <algorithm>
#include <chrono>
#include <mutex>
#include <thread>
#include <vector>

#include "ht_linux.h"
#include "ht_output.h"
#include "page_slide_picture.h"
#include "src/core/config/config_manager.h"
#include "src/devices/common/display_slide.h"

namespace DeviceLinuxPanel {
namespace {

// The UI draws from the loop task and the camera from its own.
std::mutex g_mutex;
std::vector<uint16_t> g_ui;      // as drawn, RGB565, already turned
std::vector<uint32_t> g_screen;  // as shown, XRGB8888, dimmed; unused when the screen takes g_ui itself
HtRect g_dirty;
HtOutput* g_output = nullptr;
bool g_flipped = false;
// The upright layout (grid_layout::turned()): LVGL draws a kHeight x kWidth
// picture, put() turns it a quarter into the panel's own.
bool g_turned = false;
bool g_asleep = false;
uint8_t g_brightness = 255;
bool g_own_backlight = false;
// The page that follows the finger. While it moves, the UI draws into one of
// its pages and g_ui holds the picture put together from both.
PageSlidePicture g_slide;
uint16_t* canvas() { return g_slide.active() ? g_slide.canvas() : g_ui.data(); }

// How long the pictures take, for the log and report.txt: one line at most
// every ten seconds, and only after large ones (another page, a popup).
struct Frames { uint32_t count = 0; uint64_t total = 0, screen = 0; } g_large, g_small;
uint64_t g_started_us = 0, g_screen_us = 0, g_told_us = 0;
int64_t g_drawn = 0;  // pixels of the running frame

void frame_started(lv_event_t*) { g_started_us = esp_timer_get_time(); g_screen_us = 0; g_drawn = 0; }

void frame_done(lv_event_t*) {
  if (!g_started_us || !g_drawn) return;
  const uint64_t now = esp_timer_get_time();
  Frames& f = g_drawn * 5 >= int64_t{kWidth} * kHeight * 2 ? g_large : g_small;
  ++f.count;
  f.total += now - g_started_us;
  f.screen += g_screen_us;
  if (!g_large.count || now - g_told_us < 10000000) return;
  const auto each = [](uint64_t us, const Frames& of) { return of.count ? us / 1000.0 / of.count : 0.0; };
  Serial.printf("[Linux] Frames: %u large, %.1f ms each (%.1f to the screen); %u small, %.1f ms each (%.1f to the screen)\n",
                static_cast<unsigned>(g_large.count), each(g_large.total, g_large), each(g_large.screen, g_large),
                static_cast<unsigned>(g_small.count), each(g_small.total, g_small), each(g_small.screen, g_small));
  g_large = g_small = Frames{};
  g_told_us = now;
}

void grow(HtRect& r, int x0, int y0, int x1, int y1) {
  if (r.empty()) { r.x0 = x0; r.y0 = y0; r.x1 = x1; r.y1 = y1; return; }
  r.x0 = std::min(r.x0, x0);
  r.y0 = std::min(r.y0, y0);
  r.x1 = std::max(r.x1, x1);
  r.y1 = std::max(r.y1, y1);
}

// 256 = full. Without a backlight the picture itself gets darker; the lowest
// step stays readable, and 0 (the dark boot phases) is black.
uint32_t level() {
  if (g_asleep || g_brightness == 0) return 0;
  if (g_own_backlight) return 256;
  return 32 + (224u * g_brightness + 127) / 255;
}

// With g_mutex held.
void show() {
  if (!g_output || g_dirty.empty()) return;
  const uint32_t k = level();
  if (g_output->direct()) g_output->show(g_dirty);
  else for (int y = g_dirty.y0; y < g_dirty.y1; ++y) {
    const uint16_t* from = g_ui.data() + static_cast<size_t>(y) * kWidth;
    uint32_t* to = g_screen.data() + static_cast<size_t>(y) * kWidth;
    for (int x = g_dirty.x0; x < g_dirty.x1; ++x) {
      const uint32_t c = from[x];
      uint32_t r = (c >> 11) & 31, g = (c >> 5) & 63, b = c & 31;
      r = (r << 3) | (r >> 2);
      g = (g << 2) | (g >> 4);
      b = (b << 3) | (b >> 2);
      to[x] = ((r * k) >> 8) << 16 | ((g * k) >> 8) << 8 | ((b * k) >> 8);
    }
  }
  if (!g_output->direct()) g_output->present(g_screen.data(), g_dirty);
  static bool first = true;
  if (first && k != 0 && lv_display_get_default()) { first = false; ht_linux_mark("first picture"); }
  g_dirty = HtRect{};
}

// After a change of the brightness.
void show_all() {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_output && g_output->direct()) { g_output->dim(static_cast<int>(level())); return; }
  g_dirty = HtRect{0, 0, kWidth, kHeight};
  show();
}

// The upright layout's area (x, y, w, h) of a kHeight x kWidth picture: the
// UI's point (ux, uy) goes to the panel's (uy, kHeight - 1 - ux), the turn
// display_manager.cpp's touch_cb undoes for every turned layout. With the
// panel at 180 degrees, both ends change places as in the landscape picture.
void put_turned(int32_t x, int32_t y, int32_t w, int32_t h, int32_t stride, const uint16_t* data, bool swap) {
  const int x0 = std::max<int>(x, 0), y0 = std::max<int>(y, 0);
  const int x1 = std::min<int>(x + w, kHeight), y1 = std::min<int>(y + h, kWidth);
  if (x1 <= x0 || y1 <= y0) return;
  for (int uy = y0; uy < y1; ++uy) {
    const uint16_t* from = data + static_cast<size_t>(uy - y) * stride + (x0 - x);
    const int n = x1 - x0;
    // One UI row is one panel column: upwards from (uy, kHeight - 1 - x0), or
    // flipped downwards from (kWidth - 1 - uy, x0).
    uint16_t* to = g_flipped ? canvas() + static_cast<size_t>(x0) * kWidth + (kWidth - 1 - uy)
                             : canvas() + static_cast<size_t>(kHeight - 1 - x0) * kWidth + uy;
    const ptrdiff_t step = g_flipped ? kWidth : -static_cast<ptrdiff_t>(kWidth);
    for (int i = 0; i < n; ++i, to += step) *to = swap ? __builtin_bswap16(from[i]) : from[i];
  }
  if (!g_flipped) grow(g_dirty, y0, kHeight - x1, y1, kHeight - x0);
  else grow(g_dirty, kWidth - y1, x0, kWidth - y0, x1);
}

void put(int32_t x, int32_t y, int32_t w, int32_t h, int32_t stride, const uint16_t* data, bool swap) {
  if (!data) return;
  if (g_turned) { put_turned(x, y, w, h, stride, data, swap); return; }
  const int x0 = std::max<int>(x, 0), y0 = std::max<int>(y, 0);
  const int x1 = std::min<int>(x + w, kWidth), y1 = std::min<int>(y + h, kHeight);
  if (x1 <= x0 || y1 <= y0) return;
  for (int row = y0; row < y1; ++row) {
    const uint16_t* from = data + static_cast<size_t>(row - y) * stride + (x0 - x);
    const int n = x1 - x0;
    if (!g_flipped) {
      uint16_t* to = canvas() + static_cast<size_t>(row) * kWidth + x0;
      if (swap) for (int i = 0; i < n; ++i) to[i] = __builtin_bswap16(from[i]);
      else memcpy(to, from, static_cast<size_t>(n) * 2);
    } else {
      uint16_t* to = canvas() + static_cast<size_t>(kHeight - 1 - row) * kWidth + (kWidth - 1 - x0);
      for (int i = 0; i < n; ++i) to[-i] = swap ? __builtin_bswap16(from[i]) : from[i];
    }
  }
  if (!g_flipped) grow(g_dirty, x0, y0, x1, y1);
  else grow(g_dirty, kWidth - x1, kHeight - y1, kWidth - x0, kHeight - y0);
}

// ---- The page that follows the finger (src/devices/common/display_slide.h) ----

// With g_mutex held. Whatever else wants the whole screen ends it first.
void end_slide(bool forward) {
  if (!g_slide.active()) return;
  g_slide.end(forward);
  g_dirty = HtRect{0, 0, kWidth, kHeight};
  show();
}

bool slide_ready(PageWay) {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_output && !g_slide.active() && !g_asleep;
}

bool slide_begin(PageWay way, int32_t head, int32_t strip, uint16_t background, uint16_t edge) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!g_output || g_slide.active()) return false;
  // Upright, the picture's rows are the UI's columns, the first one at the end
  // (put_turned): for the shared rows that is their flipped screen.
  if (!g_slide.begin(g_ui.data(), kWidth, kHeight, !g_turned, g_turned != g_flipped, way, head, strip, background, edge,
                     display_slide::only_pulled())) {
    return false;
  }
  if (g_output->pages_move()) return true;
  std::thread([] {
    auto due = std::chrono::steady_clock::now();
    while (ht_panel_picture_due()) std::this_thread::sleep_until(due += std::chrono::microseconds(16667));
  }).detach();
  return true;
}

uint32_t slide_now() { return static_cast<uint32_t>(esp_timer_get_time()); }

display_slide::Engine slide_engine() {
  display_slide::Engine engine;
  engine.ready = slide_ready;
  engine.begin = slide_begin;
  engine.follow = [](int32_t distance, uint32_t us, bool alone) { g_slide.follow(distance, us, alone); };
  engine.open = [] { g_slide.open(); };
  engine.settle = [](bool forward, int32_t speed) { g_slide.settle(forward, speed, slide_now()); };
  engine.settled = [] { return g_slide.settled(slide_now()); };
  engine.end = [](bool forward) { std::lock_guard<std::mutex> lock(g_mutex); end_slide(forward); };
  engine.active = [] { std::lock_guard<std::mutex> lock(g_mutex); return g_slide.active(); };
  engine.report = [](uint32_t& pictures, uint32_t& longest_us, uint32_t& late) { g_slide.report(pictures, longest_us); late = 0; };
  return engine;
}

}  // namespace

bool init() {
#ifndef __EMSCRIPTEN__
  // The operating system owns the network, so the panel is always in the wired
  // mode: no Wi-Fi driver, and the first-start setup shows "connected". The
  // browser build's panel is on Wi-Fi (platform/include/WiFi.h).
  if (!configManager.getConfig().ethernet_enabled) configManager.saveEthernetEnabled(true);
#endif
  g_ui.assign(static_cast<size_t>(kWidth) * kHeight, 0);
#ifdef HOMETILES_DESKTOP
  // The PC program: its window (platform/desktop/output_window.cpp).
  HtOutput* output = ht_output_window();
  if (!output->begin(kWidth, kHeight, g_ui.data(), &g_mutex)) return false;
#else
  // HOMETILES_DISPLAY: drm, vnc, or unset: the screen when there is one.
  const char* wanted = getenv("HOMETILES_DISPLAY");
  const bool vnc_only = wanted && !strcmp(wanted, "vnc");
  const bool drm_only = wanted && !strcmp(wanted, "drm");
  HtOutput* output = vnc_only ? nullptr : ht_output_drm();
  bool shown = output && output->begin(kWidth, kHeight, g_ui.data(), &g_mutex);
  // A panel of its own: the graphics driver may still be loading, or the
  // screen is switched on later.
  for (int waited = 0; drm_only && !shown; ++waited) {
    if (waited == 0) Serial.println("[Linux] Waiting for a screen");
    vTaskDelay(100);
    shown = output->begin(kWidth, kHeight, g_ui.data(), &g_mutex);
  }
  if (!shown) output = nullptr;
  else ht_linux_mark("the screen is on");
  if (!output && !drm_only) {
    output = ht_output_vnc();
    if (!output->begin(kWidth, kHeight, g_ui.data(), &g_mutex)) output = nullptr;
  }
  if (!output) return false;
#endif
  if (!output->direct()) g_screen.assign(static_cast<size_t>(kWidth) * kHeight, 0);
  g_output = output;
  show_all();
#ifdef HOMETILES_MEASURE
  // Test builds: one whole picture the way it went before the screen's
  // hardware took it (converted, copied twice), and the way it goes now.
  if (output->direct()) {
    const size_t n = static_cast<size_t>(kWidth) * kHeight;
    std::vector<uint32_t> a(n, 1), b(n, 1), c(n, 1);
    const uint64_t t0 = esp_timer_get_time();
    for (size_t i = 0; i < n; ++i) {
      const uint32_t v = g_ui[i], k = 256;
      a[i] = ((((v >> 11) << 3) * k) >> 8) << 16 | ((((v >> 5) & 63) << 2) * k >> 8) << 8 | (((v & 31) << 3) * k >> 8);
    }
    memcpy(b.data(), a.data(), n * 4);
    memcpy(c.data(), b.data(), n * 4);
    const uint64_t t1 = esp_timer_get_time();
    { std::lock_guard<std::mutex> lock(g_mutex); output->show(HtRect{0, 0, kWidth, kHeight}); }
    const uint64_t t2 = esp_timer_get_time();
    Serial.printf("[Linux] A whole picture to the screen: %.1f ms before, %.1f ms now (%u)\n", (t1 - t0) / 1000.0, (t2 - t1) / 1000.0, static_cast<unsigned>(c[n / 2] & 1));
  }
#endif
  display_slide::offer([] { display_slide::use(slide_engine()); return true; });
  Serial.printf("[Linux] %ux%u on %s\n", kWidth, kHeight, output->name());
  return true;
}

void update() {}

void displayPushPixels(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  const uint64_t started = esp_timer_get_time();
  std::lock_guard<std::mutex> lock(g_mutex);
  put(x, y, w, h, w, data, false);
  // Only LVGL's flush callback knows the last band of a frame.
  lv_display_t* display = lv_display_get_default();
  // Under a moving page it is part of the next picture (ht_panel_picture_due).
  if (g_slide.active()) { g_slide.drawn(); g_dirty = HtRect{}; }
  else if (!display || lv_display_flush_is_last(display)) show();
  static bool listening = false;
  if (display && !listening) {
    listening = true;
    lv_display_add_event_cb(display, frame_started, LV_EVENT_REFR_START, nullptr);
    lv_display_add_event_cb(display, frame_done, LV_EVENT_REFR_READY, nullptr);
  }
  g_screen_us += esp_timer_get_time() - started;
  g_drawn += int64_t{w} * h;
}

void displayPushPixelsDMA(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t* data) {
  displayPushPixels(x, y, w, h, data);
}

bool displayTryFullFramePreview(int32_t x, int32_t y, int32_t w, int32_t h, int32_t source_stride,
                                const uint16_t* data, size_t data_size, bool byte_swap) {
  if (!data || w <= 0 || h <= 0 || source_stride < w) return false;
  if ((static_cast<size_t>(h - 1) * source_stride + w) * 2 > data_size) return false;
  std::lock_guard<std::mutex> lock(g_mutex);
  end_slide(true);
  put(x, y, w, h, source_stride, data, byte_swap);
  show();
  return true;
}

void displayWaitDMA() {}

void displayFillScreen(uint16_t color) {
  std::lock_guard<std::mutex> lock(g_mutex);
  end_slide(true);
  std::fill(g_ui.begin(), g_ui.end(), color);
  g_dirty = HtRect{0, 0, kWidth, kHeight};
  show();
}

void displaySetRotation(uint8_t rotation) {
  std::lock_guard<std::mutex> lock(g_mutex);
  end_slide(true);
  g_flipped = (rotation & 2) != 0;
}

// DisplayManager::applyShownScreen: before LVGL's screen changes its size, so
// the next frame (a whole one) is drawn turned. A screen that can stand
// upright itself (the PC window, the browser's canvas) shows it upright.
void displaySetUpright(bool upright) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_turned == upright) return;
  end_slide(true);
  g_turned = upright;
  if (g_output) g_output->turned(upright);
}

void setBrightness(uint8_t value) {
  if (value == g_brightness) return;
  g_brightness = value;
  if (g_output) g_own_backlight = g_output->backlight(value * 100 / 255);
  show_all();
}

uint8_t getBrightness() { return g_brightness; }

// The point on the screen as it is: HomeTiles turns it by the saved rotation
// itself (display_manager.cpp touch_cb, every device not on its list there).
// Turned here too, a panel at 180 degrees took every tap at the opposite place.
bool getTouch(int16_t& x, int16_t& y) {
  int px = 0, py = 0;
  if (!g_output || !g_output->touch(px, py)) return false;
  x = static_cast<int16_t>(std::clamp<int>(px, 0, kWidth - 1));
  y = static_cast<int16_t>(std::clamp<int>(py, 0, kHeight - 1));
  return true;
}

void displaySleep() { g_asleep = true; show_all(); }
void displayWake() { g_asleep = false; show_all(); }
void displayPowerSaveOn() {}
void displayPowerSaveOff() {}
void displayWaitDisplay() {}
void prepareForRestart() { displayFillScreen(0); }

// The flash is the folder <data>/files, the microSD card <data>/sd
// (platform/src/sd_card.cpp). The browser build keeps one storage, no card.
bool storageReady() { return true; }
fs::FS& storageFS() { return LittleFS; }
#ifdef __EMSCRIPTEN__
bool initSDCard() { return false; }
bool sdReady() { return false; }
fs::FS& sdFS() { return LittleFS; }
bool resumeSDCardAfterNetworkTransition() { return false; }
#else
bool initSDCard() { return ht_linux_sd_ready(); }
bool sdReady() { return ht_linux_sd_ready(); }
fs::FS& sdFS() { return ht_linux_sd(); }
// A folder is never unmounted for the network: it stays as it was.
bool resumeSDCardAfterNetworkTransition() { return ht_linux_sd_ready(); }
#endif
bool suspendSDCardForNetworkTransition() { return false; }
bool initLittleFS() { return LittleFS.begin(); }
void migrateStorageFromSD() {}

}  // namespace DeviceLinuxPanel

bool ht_panel_picture_due() {
  using namespace DeviceLinuxPanel;
  std::lock_guard<std::mutex> lock(g_mutex);
  if (!g_slide.active()) return false;
  if (g_slide.picture(slide_now())) {
    g_dirty = HtRect{0, 0, kWidth, kHeight};
    show();
  }
  return true;
}
