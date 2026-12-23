#include "src/ui/navigation/page_slide.h"

#if defined(DEVICE_PAGE_SLIDE)

#include <Arduino.h>
#include <lvgl.h>

#include "src/core/hardware/board_hal.h"
#include "src/core/hardware/touch_sample.h"
#include "src/devices/active_device.h"
#include "src/tiles/config/grid_layout.h"
#include "src/tiles/config/tile_config.h"
#include "src/ui/navigation/page_slide_motion.h"
#include "src/ui/navigation/view_navigation.h"
#include "src/ui/popups/popup_shell.h"
#include "src/ui/shared/touch_rules.h"
#include "src/ui/shared/ui_surface_style.h"
#include "src/ui/shared/ui_theme.h"
#include "src/ui/tabs/tiles/tab_tiles_unified.h"

namespace page_slide {
namespace {

// Until the new page is drawn, it may come in this far: a finger moves about
// so much in the 60 ms that takes. The strip is cleared to the page's
// background first, the framebuffer still holds an older page.
constexpr int32_t kStrip = 160;
constexpr uint32_t kPollMs = 9;
constexpr uint32_t kRecentUs = 60000;

struct Slide {
  bool active = false;
  bool drawn = false;
  bool released = false;
  bool forward = true;
  bool settling = false;
  bool popup = false;  // an open popup is out of sight
  PageWay way = PageWay::FromRight;
  // The finger's places along the way, growing towards the new page. The page
  // stands where the finger is from where it came down.
  int32_t down_at = 0;
  int32_t last_at = 0;
  // The page follows the chip's own points where the driver notes them.
  bool raw = false;
  int32_t speed = 0;
  bool held = false;
  int32_t length = 0;
  uint16_t from_folder = 0;
  uint32_t down_ms = 0, begin_ms = 0, drawn_ms = 0, released_ms = 0, polled_ms = 0;
};
Slide g_slide;
Speed g_speed;

// The framebuffer the new page goes into holds an older picture: every pixel
// is drawn. Through the top layer, which always spans the screen
// (hidden_ui_frame.h).
void redraw_all() { lv_obj_invalidate(lv_layer_top()); }

// The finger goes against the side the new page comes from.
int32_t along(PageWay way, int32_t x, int32_t y) {
  switch (way) {
    case PageWay::FromRight: return -x;
    case PageWay::FromLeft: return x;
    case PageWay::FromBelow: return -y;
    default: return y;
  }
}

void settle_if_ready() {
  if (!g_slide.released || !g_slide.drawn || g_slide.settling) return;
  g_slide.settling = true;
  DeviceImpl::displaySlideSettle(g_slide.forward, g_slide.forward ? g_slide.speed : -g_slide.speed);
}

void release() {
  if (g_slide.released) return;
  g_slide.released = true;
  g_slide.released_ms = millis();
  Release release;
  release.moved = g_slide.last_at - g_slide.down_at;
  release.place = g_slide.last_at - g_slide.down_at;
  release.length = g_slide.length;
  release.speed = g_speed.at(g_slide.released_ms);
  release.held_ms = g_slide.released_ms - g_slide.down_ms;
  release.rested = g_speed.rested(g_slide.released_ms);
  release.held = g_speed.held(g_slide.released_ms);
  g_slide.speed = release_speed(release);
  g_slide.held = release.held;
  g_slide.forward = turns(release, touch_rules::kSwipeDistance);
  // A flick is over before the new page is drawn: it goes on by itself as far
  // as it may.
  if (!g_slide.drawn) DeviceImpl::displaySlideFollow(g_slide.forward ? kStrip : 0, micros(), true);
  settle_if_ready();
}

// The new page stays: the popup of the old one closes, like by its X, and in
// any case (one that only goes a step back inside).
void close_popup() {
  if (!g_slide.popup) return;
  g_slide.popup = false;
  popup_shell_request_close();
  if (popup_shell_active()) viewNavigationClosePopups();
}

void finish() {
  const bool forward = g_slide.forward;
  const uint32_t now = millis();
  g_slide.active = false;
  DeviceImpl::displaySlideEnd(forward);
  uint32_t pictures = 0;
  uint32_t longest_us = 0;
  uint32_t late = 0;
  DeviceImpl::displaySlideReport(pictures, longest_us, late);
  Serial.printf("[Slide] %s: drawn after %lu ms, let go after %lu ms at %ld px/s%s and %ld of %ld px, there after %lu ms, %lu pictures, longest %lu us, late %lu\n",
                forward ? "turned" : "back", static_cast<unsigned long>(g_slide.drawn_ms - g_slide.begin_ms),
                static_cast<unsigned long>(g_slide.released_ms - g_slide.begin_ms), static_cast<long>(g_slide.speed), g_slide.held ? ", held," : "",
                static_cast<long>(g_slide.last_at - g_slide.down_at), static_cast<long>(g_slide.length),
                static_cast<unsigned long>(now - g_slide.begin_ms), static_cast<unsigned long>(pictures),
                static_cast<unsigned long>(longest_us), static_cast<unsigned long>(late));
  if (forward) {
    close_popup();
    return;
  }
  // The panel shows the old page again, LVGL still the new one: it draws the
  // old one out of sight and shows it at the frame's end, the same picture.
  tiles_switch_to_folder(g_slide.from_folder, g_slide.popup);
  if (g_slide.popup) popup_shell_out_of_sight(false);
  g_slide.popup = false;
  redraw_all();
}

}  // namespace

bool possible(PageWay way, uint16_t to_folder) {
  return !grid_layout::turned() && tiles_folder_ready(to_folder) && DeviceImpl::displaySlideReady(way);
}

bool active() { return g_slide.active; }

bool holds_touch() { return g_slide.active && (g_slide.popup || !(g_slide.settling && g_slide.forward)); }

bool begin(PageWay way, Point down, uint32_t down_ms, Point now, const Pull& pull, uint16_t from_folder, bool with_popup) {
  // A quick second swipe: the page before arrives at once.
  if (g_slide.active) {
    if (!g_slide.settling || !g_slide.forward) return false;
    finish();
  }
  const lv_color_t background = lv_obj_get_style_bg_color(lv_screen_active(), LV_PART_MAIN);
  // A popup lies over the head too, or beside it: then everything moves.
  const int32_t head = grid_layout::head_bar() && !with_popup ? GRID_PAD_TOP : 0;
  // The rim of a page that is pushed off Home: on black nothing else shows it.
  const lv_color_t edge = ui_surface_style::frame_line_for(ui_theme::card());
  if (!DeviceImpl::displaySlideBegin(way, head, kStrip, lv_color_to_u16(background), lv_color_to_u16(edge))) return false;
  g_slide = Slide{};
  g_slide.active = true;
  g_slide.way = way;
  g_slide.popup = with_popup;
  g_slide.down_at = along(way, down.x, down.y);
  g_slide.last_at = along(way, now.x, now.y);
  // With the way it came, the page's first picture is at the finger already
  // and goes on at its speed; from its place now alone, both took three more
  // points of the chip.
  touch_sample::Sample sample;
  g_slide.raw = touch_sample::recent(sample, micros(), kRecentUs);
  if (g_slide.raw && pull.places()) {
    for (uint32_t i = 0; i < pull.places(); ++i) {
      const Pull::Place place = pull.place(i);
      DeviceImpl::displaySlideFollow(along(way, place.dx, place.dy), place.us);
    }
    touch_sample::take(sample);
  } else {
    DeviceImpl::displaySlideFollow(g_slide.last_at - g_slide.down_at, micros());
  }
  g_slide.from_folder = from_folder;
  g_slide.begin_ms = g_slide.polled_ms = millis();
  g_slide.down_ms = g_slide.begin_ms - down_ms;
  g_slide.length = way_is_upright(way) ? grid_layout::screen_h() - head : grid_layout::screen_w();
  // A flick may be over with the next reading: its start counts too.
  g_speed.clear();
  g_speed.add(g_slide.down_at, g_slide.down_ms);
  g_speed.add(g_slide.last_at, g_slide.begin_ms);
  return true;
}

void touch(bool pressed, int32_t x, int32_t y) {
  if (!g_slide.active || g_slide.released) return;
  const uint32_t gone_ms = millis() - g_slide.polled_ms;
  g_slide.polled_ms = millis();
  if (!pressed || another_touch(g_slide.last_at, along(g_slide.way, x, y), gone_ms, g_slide.length)) {
    release();
    return;
  }
  g_slide.last_at = along(g_slide.way, x, y);
  g_speed.add(g_slide.last_at, g_slide.polled_ms);
  if (!g_slide.raw) {
    DeviceImpl::displaySlideFollow(g_slide.last_at - g_slide.down_at, micros());
    return;
  }
  touch_sample::Sample sample;
  if (touch_sample::take(sample)) DeviceImpl::displaySlideFollow(along(g_slide.way, sample.x, sample.y) - g_slide.down_at, sample.us);
}

void poll() {
  if (!g_slide.active || g_slide.released || millis() - g_slide.polled_ms < kPollMs) return;
  BoardHAL::TouchPoint point;
  const bool pressed = BoardHAL::getTouch(&point);
  touch(pressed, pressed ? point.x : 0, pressed ? point.y : 0);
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
    close_popup();
    return;
  }
  // As soon as it is clear, so a touch on the new page meets no old popup.
  if (g_slide.settling && g_slide.forward) close_popup();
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
