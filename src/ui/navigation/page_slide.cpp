#include "src/ui/navigation/page_slide.h"

#if defined(DEVICE_PAGE_SLIDE)

#include <Arduino.h>
#include <lvgl.h>

#include "src/core/hardware/board_hal.h"
#include "src/devices/active_device.h"
#include "src/tiles/config/grid_layout.h"
#include "src/tiles/config/tile_config.h"
#include "src/ui/navigation/page_slide_motion.h"
#include "src/ui/shared/touch_rules.h"
#include "src/ui/tabs/tiles/tab_tiles_unified.h"

namespace page_slide {
namespace {

// Until the new page is drawn, it may come in this far: a finger moves about
// so much in the 60 ms that takes. The strip is cleared to the page's
// background first, the framebuffer still holds an older page.
constexpr int32_t kStrip = 160;
constexpr uint32_t kPollMs = 9;

struct Slide {
  bool active = false;
  bool drawn = false;
  bool released = false;
  bool forward = true;
  bool settling = false;
  int step = 1;
  int32_t down_x = 0;
  int32_t begin_x = 0;
  int32_t last_x = 0;
  int32_t speed = 0;
  uint16_t from_folder = 0;
  uint32_t begin_ms = 0, drawn_ms = 0, released_ms = 0, polled_ms = 0;
};
Slide g_slide;
Speed g_speed;

// The framebuffer the new page goes into holds an older picture: every pixel
// is drawn. Through the top layer, which always spans the screen
// (hidden_ui_frame.h).
void redraw_all() { lv_obj_invalidate(lv_layer_top()); }

// Towards the new page: a finger to the left brings the next one.
int32_t towards(int32_t from, int32_t to) { return g_slide.step > 0 ? from - to : to - from; }

void settle_if_ready() {
  if (!g_slide.released || !g_slide.drawn || g_slide.settling) return;
  g_slide.settling = true;
  DeviceImpl::displaySlideSettle(g_slide.forward, g_slide.forward ? g_slide.speed : -g_slide.speed);
}

void release() {
  if (g_slide.released) return;
  g_slide.released = true;
  g_slide.released_ms = millis();
  const int32_t speed = g_speed.at(g_slide.released_ms);
  g_slide.speed = g_slide.step > 0 ? -speed : speed;
  g_slide.forward = turns(towards(g_slide.down_x, g_slide.last_x), g_slide.speed, touch_rules::kSwipeDistance);
  // A flick is over before the new page is drawn: it goes on by itself as far
  // as it may.
  if (!g_slide.drawn) DeviceImpl::displaySlideFollow(g_slide.forward ? kStrip : 0);
  settle_if_ready();
}

void finish() {
  const bool forward = g_slide.forward;
  const uint32_t now = millis();
  g_slide.active = false;
  DeviceImpl::displaySlideEnd(forward);
  uint32_t pictures = 0;
  uint32_t longest_us = 0;
  DeviceImpl::displaySlideReport(pictures, longest_us);
  Serial.printf("[Slide] %s: drawn after %lu ms, let go after %lu ms at %ld px/s, there after %lu ms, %lu pictures, longest %lu us\n",
                forward ? "turned" : "back", static_cast<unsigned long>(g_slide.drawn_ms - g_slide.begin_ms),
                static_cast<unsigned long>(g_slide.released_ms - g_slide.begin_ms), static_cast<long>(g_slide.speed),
                static_cast<unsigned long>(now - g_slide.begin_ms), static_cast<unsigned long>(pictures),
                static_cast<unsigned long>(longest_us));
  if (forward) return;
  // The panel shows the old page again, LVGL still the new one: it draws the
  // old one out of sight and shows it at the frame's end, the same picture.
  tiles_switch_to_folder(g_slide.from_folder);
  redraw_all();
}

}  // namespace

bool possible(uint16_t to_folder) {
  return !grid_layout::turned() && tiles_folder_ready(to_folder) && DeviceImpl::displaySlideReady();
}

bool active() { return g_slide.active; }

bool holds_touch() { return g_slide.active && !(g_slide.settling && g_slide.forward); }

bool begin(int step, int32_t down_x, uint32_t down_ms, int32_t x, uint16_t from_folder) {
  // A quick second swipe: the page before arrives at once.
  if (g_slide.active) {
    if (!g_slide.settling || !g_slide.forward) return false;
    finish();
  }
  const lv_color_t background = lv_obj_get_style_bg_color(lv_screen_active(), LV_PART_MAIN);
  if (!DeviceImpl::displaySlideBegin(step > 0, grid_layout::screen_w(), kStrip, lv_color_to_u16(background))) return false;
  g_slide = Slide{};
  g_slide.active = true;
  g_slide.step = step;
  g_slide.down_x = down_x;
  g_slide.begin_x = g_slide.last_x = x;
  g_slide.from_folder = from_folder;
  g_slide.begin_ms = g_slide.polled_ms = millis();
  // A flick may be over with the next reading: its start counts too.
  g_speed.clear();
  g_speed.add(down_x, g_slide.begin_ms - down_ms);
  g_speed.add(x, g_slide.begin_ms);
  return true;
}

void touch(bool pressed, int32_t x) {
  if (!g_slide.active || g_slide.released) return;
  g_slide.polled_ms = millis();
  if (!pressed) {
    release();
    return;
  }
  g_slide.last_x = x;
  g_speed.add(x, g_slide.polled_ms);
  DeviceImpl::displaySlideFollow(towards(g_slide.begin_x, x));
}

void poll() {
  if (!g_slide.active || g_slide.released || millis() - g_slide.polled_ms < kPollMs) return;
  BoardHAL::TouchPoint point;
  const bool pressed = BoardHAL::getTouch(&point);
  touch(pressed, pressed ? point.x : 0);
}

void before_draw() {
  if (g_slide.active && !g_slide.drawn) redraw_all();
}

void drawn() {
  if (!g_slide.active || g_slide.drawn) return;
  g_slide.drawn = true;
  g_slide.drawn_ms = millis();
  DeviceImpl::displaySlideOpen();
  settle_if_ready();
}

void service() {
  if (!g_slide.active) return;
  // Something else ended it (a camera's full screen).
  if (!DeviceImpl::displaySlideActive()) {
    g_slide.active = false;
    return;
  }
  // The switch did not come about: back to the page that is shown.
  if (!g_slide.drawn && !tiles_folder_switch_pending() && millis() - g_slide.begin_ms > 1000) {
    g_slide.drawn = g_slide.released = true;
    g_slide.drawn_ms = g_slide.released_ms = millis();
    g_slide.forward = tileConfig.getActiveFolderId() != g_slide.from_folder;
    settle_if_ready();
  }
  if (g_slide.settling && DeviceImpl::displaySlideSettled()) finish();
}

}  // namespace page_slide

#endif  // DEVICE_PAGE_SLIDE
