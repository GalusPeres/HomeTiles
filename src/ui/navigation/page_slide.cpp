#include "src/ui/navigation/page_slide.h"

#if defined(DEVICE_PAGE_SLIDE)

#include <Arduino.h>
#include <lvgl.h>
#include <lvgl_private.h>

#include "src/core/config/config_manager.h"
#include "src/core/display/display_manager.h"
#include "src/core/hardware/board_hal.h"
#include "src/core/hardware/touch_sample.h"
#include "src/devices/common/display_slide.h"
#include "src/tiles/config/grid_layout.h"
#include "src/tiles/config/tile_config.h"
#include "src/ui/navigation/page_slide_motion.h"
#include "src/ui/shared/list_glide.h"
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
constexpr uint32_t kSwitchArrivesMs = 400;
// At the end of the pages the last one gives way by less than the strip. After
// a flick it goes on for a moment before it springs back.
constexpr int32_t kGivesWay = 150;
constexpr uint32_t kFlickMs = 70;
constexpr int32_t kFlick = 300;

struct Slide {
  bool active = false;
  bool pulled = false;  // no page beyond: it only gives way
  uint32_t springs_ms = 0;
  bool drawn = false;
  bool released = false;
  bool forward = true;
  bool settling = false;
  void (*decided)(bool) = nullptr;  // until it was told
  PageWay way = PageWay::FromRight;
  // The finger's places along the way, growing towards the new page. The page
  // stands where the finger is from where it came down.
  int32_t down_at = 0;
  int32_t last_at = 0;
  // The page follows the chip's own points where the driver notes them.
  bool raw = false;
  bool direct = false;  // and they are the finger's own (touch_sample.h)
  int32_t speed = 0;
  bool held = false;
  int32_t length = 0;
  uint16_t from_folder = 0;
  uint32_t down_ms = 0, begin_ms = 0, drawn_ms = 0, released_ms = 0, polled_ms = 0;
};
Slide g_slide;
Speed g_speed;

#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
// Measurement, test builds only: how evenly the finger was read while the page
// went with it. `gap`: the longest time between two readings, until the new page
// was drawn and after that.
struct Reading {
  uint32_t readings = 0, places = 0, last_us = 0, gap_drawing_us = 0, gap_us = 0;
} g_reading;
void note_reading() {
  const uint32_t now_us = micros();
  uint32_t& gap_us = g_slide.drawn ? g_reading.gap_us : g_reading.gap_drawing_us;
  if (now_us - g_reading.last_us > gap_us) gap_us = now_us - g_reading.last_us;
  g_reading.last_us = now_us;
  ++g_reading.readings;
}
void report_reading() {
  Serial.printf("[Slide] Finger read %lu times, %lu new places, longest gap %lu us while the page was drawn, %lu us after\n",
                static_cast<unsigned long>(g_reading.readings), static_cast<unsigned long>(g_reading.places),
                static_cast<unsigned long>(g_reading.gap_drawing_us), static_cast<unsigned long>(g_reading.gap_us));
}
#endif

// The framebuffer the new page goes into holds an older picture: every pixel
// is drawn. Through the top layer, which always spans the screen
// (hidden_ui_frame.h).
void redraw_all() { lv_obj_invalidate(lv_layer_top()); }

// Where the panel shows the new page from copies of it (display_slide::still()),
// it stays as it was drawn until it stands: what changes meanwhile is drawn
// then. LVGL goes on otherwise. Its timer keeps running, since everything that
// changes something resumes it.
void hold_drawing(bool on) {
  static lv_timer_cb_t held = nullptr;  // what the timer does otherwise
  if (on == (held != nullptr)) return;
  lv_display_t* display = lv_display_get_default();
  lv_timer_t* refresh = display ? lv_display_get_refr_timer(display) : nullptr;
  if (!refresh) return;
  const lv_timer_cb_t usual = held;
  held = on ? refresh->timer_cb : nullptr;
  lv_timer_set_cb(refresh, on ? [](lv_timer_t*) {} : usual);
  if (!on) lv_timer_ready(refresh);
}

// The page stands where the finger is, or gives way to it.
int32_t place_of(int32_t distance) { return g_slide.pulled ? gives_way(distance, kGivesWay) : distance; }

// The finger goes against the side the new page comes from.
int32_t along(PageWay way, int32_t x, int32_t y) {
  if (way_is_upright(way)) return way == PageWay::FromBelow ? -y : y;
  return way_goes_left(way) ? -x : x;
}

void settle_if_ready() {
  if (!g_slide.released || !g_slide.drawn || g_slide.settling) return;
  g_slide.settling = true;
  display_slide::settle(g_slide.forward, g_slide.forward ? g_slide.speed : -g_slide.speed);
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
  release.direct = g_slide.direct;
  g_slide.speed = release_speed(release);
  g_slide.held = release.held;
  if (g_slide.pulled) {
    g_slide.forward = false;
    g_slide.springs_ms = g_slide.released_ms;
    if (g_slide.speed > kFlick) {
      g_slide.springs_ms += kFlickMs;
      display_slide::follow(place_of(release.moved + g_slide.speed / 8), micros(), true);
    }
    return;
  }
  g_slide.forward = turns(release, touch_rules::kSwipeDistance);
  // A flick is over before the new page is drawn: it goes on by itself as far
  // as it may.
  if (!g_slide.drawn) display_slide::follow(g_slide.forward ? kStrip : 0, micros(), true);
  settle_if_ready();
}

void tell(bool new_page_stays) {
  const auto decided = g_slide.decided;
  g_slide.decided = nullptr;
  if (decided) decided(new_page_stays);
}

// The page is back where it was. LVGL has drawn into it all the time.
void finish_pull() {
  g_slide.active = false;
  if (display_slide::active()) display_slide::end(false);
  uint32_t pictures = 0, longest_us = 0, late = 0;
  display_slide::report(pictures, longest_us, late);
  Serial.printf("[Slide] No page there: gave way %ld of %ld px, let go at %ld px/s, back after %lu ms, %lu pictures, longest %lu us, late %lu\n",
                static_cast<long>(place_of(g_slide.last_at - g_slide.down_at)), static_cast<long>(g_slide.last_at - g_slide.down_at),
                static_cast<long>(g_slide.speed), static_cast<unsigned long>(millis() - g_slide.begin_ms),
                static_cast<unsigned long>(pictures), static_cast<unsigned long>(longest_us), static_cast<unsigned long>(late));
}

void finish() {
  hold_drawing(false);
  if (g_slide.pulled) {
    finish_pull();
    return;
  }
  const bool forward = g_slide.forward;
  const uint32_t now = millis();
  g_slide.active = false;
  display_slide::end(forward);
  uint32_t pictures = 0;
  uint32_t longest_us = 0;
  uint32_t late = 0;
  display_slide::report(pictures, longest_us, late);
  Serial.printf("[Slide] %s: drawn after %lu ms, let go after %lu ms at %ld px/s%s and %ld of %ld px, there after %lu ms, %lu pictures, longest %lu us, late %lu\n",
                forward ? "turned" : "back", static_cast<unsigned long>(g_slide.drawn_ms - g_slide.begin_ms),
                static_cast<unsigned long>(g_slide.released_ms - g_slide.begin_ms), static_cast<long>(g_slide.speed), g_slide.held ? ", held," : "",
                static_cast<long>(g_slide.last_at - g_slide.down_at), static_cast<long>(g_slide.length),
                static_cast<unsigned long>(now - g_slide.begin_ms), static_cast<unsigned long>(pictures),
                static_cast<unsigned long>(longest_us), static_cast<unsigned long>(late));
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  report_reading();
#endif
  if (forward) {
    tell(true);
    return;
  }
  // The panel shows the old page again, LVGL still the new one: it draws the
  // old one out of sight and shows it at the frame's end, the same picture.
  tiles_switch_to_folder(g_slide.from_folder);
  tell(false);
  redraw_all();
}

}  // namespace

bool possible(PageWay way, uint16_t to_folder) {
  return tiles_folder_ready(to_folder) && display_slide::ready(way);
}

bool active() { return g_slide.active; }

bool holds_touch() {
  // One that gave way shows what LVGL holds: the next touch meets it at once.
  if (g_slide.pulled) return g_slide.active && !g_slide.released;
  return g_slide.active && (g_slide.decided || !(g_slide.settling && g_slide.forward));
}

namespace {

bool start(PageWay way, Point down, uint32_t down_ms, Point now, const Pull& pull, uint16_t from_folder, bool head_goes,
           void (*decided)(bool), bool pulled) {
  // A quick second swipe: the page before arrives at once.
  if (g_slide.active) {
    if (g_slide.pulled ? !g_slide.released : !g_slide.settling || !g_slide.forward) return false;
    finish();
  }
  const lv_color_t background = lv_obj_get_style_bg_color(lv_screen_active(), LV_PART_MAIN);
  // The pages share their head, a folder and Settings have another one.
  const int32_t head = grid_layout::head_bar() && !head_goes ? GRID_PAD_TOP : 0;
  // The rim of a page that is pushed off Home: on black nothing else shows it.
  const lv_color_t edge = ui_surface_style::frame_line_for(ui_theme::card());
  if (!display_slide::begin(way, head, kStrip, lv_color_to_u16(background), lv_color_to_u16(edge), pulled)) return false;
  g_slide = Slide{};
  g_slide.active = true;
  g_slide.pulled = pulled;
  g_slide.way = way;
  g_slide.decided = decided;
  g_slide.down_at = along(way, down.x, down.y);
  g_slide.last_at = along(way, now.x, now.y);
  // With the way it came, the page's first picture is at the finger already
  // and goes on at its speed; from its place now alone, both took three more
  // points of the chip.
  touch_sample::Sample sample;
  g_slide.raw = touch_sample::recent(sample, micros(), kRecentUs);
  g_slide.direct = g_slide.raw && sample.direct;
  if (g_slide.raw && pull.places()) {
    for (uint32_t i = 0; i < pull.places(); ++i) {
      const Pull::Place place = pull.place(i);
      display_slide::follow(place_of(along(way, place.dx, place.dy)), place.us);
    }
    touch_sample::take(sample);
  } else {
    display_slide::follow(place_of(g_slide.last_at - g_slide.down_at), micros());
  }
  g_slide.from_folder = from_folder;
  g_slide.begin_ms = g_slide.polled_ms = millis();
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  g_reading = {};
  g_reading.last_us = micros();
#endif
  g_slide.down_ms = g_slide.begin_ms - down_ms;
  g_slide.length = way_is_upright(way) ? grid_layout::screen_h() - head : grid_layout::screen_w();
  // A flick may be over with the next reading: its start counts too.
  g_speed.clear();
  g_speed.add(g_slide.down_at, g_slide.down_ms);
  g_speed.add(g_slide.last_at, g_slide.begin_ms);
  return true;
}

}  // namespace

bool begin(PageWay way, Point down, uint32_t down_ms, Point now, const Pull& pull, uint16_t from_folder, bool head_goes,
           void (*decided)(bool)) {
  return start(way, down, down_ms, now, pull, from_folder, head_goes, decided, false);
}

bool give_way(PageWay way, Point down, uint32_t down_ms, Point now, const Pull& pull) {
  return start(way, down, down_ms, now, pull, tileConfig.getActiveFolderId(), false, nullptr, true);
}

void touch(bool pressed, int32_t x, int32_t y) {
  if (!g_slide.active || g_slide.released) return;
  const uint32_t gone_ms = millis() - g_slide.polled_ms;
  g_slide.polled_ms = millis();
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  note_reading();
#endif
  if (!pressed || another_touch(g_slide.last_at, along(g_slide.way, x, y), gone_ms, g_slide.length)) {
    release();
    return;
  }
  g_slide.last_at = along(g_slide.way, x, y);
  g_speed.add(g_slide.last_at, g_slide.polled_ms);
  if (!g_slide.raw) {
    display_slide::follow(place_of(g_slide.last_at - g_slide.down_at), micros());
    return;
  }
  touch_sample::Sample sample;
  if (!touch_sample::take(sample) || sample.again) return;
#if defined(HOMETILES_ISSUE38_BETA) || defined(HOMETILES_TEST_BETA)
  ++g_reading.places;
#endif
  display_slide::follow(place_of(along(g_slide.way, sample.x, sample.y) - g_slide.down_at), sample.us);
}

void poll() {
  if (!g_slide.active || g_slide.released || millis() - g_slide.polled_ms < kPollMs) return;
  int16_t x = 0, y = 0;
  const bool pressed = DisplayManager::readTouch(x, y);
  touch(pressed, x, y);
}

void before_draw() {
  // Another page is about to be drawn (Home Assistant): it comes up in its place.
  if (g_slide.active && g_slide.pulled) finish();
  if (g_slide.active && !g_slide.drawn) redraw_all();
}

void drawn() {
  if (!g_slide.active || g_slide.drawn) return;
  g_slide.drawn = true;
  g_slide.drawn_ms = millis();
  display_slide::open();
  hold_drawing(display_slide::still());
  settle_if_ready();
}

void prepare() { display_slide::want(configManager.getConfig().page_slide); }

void service() {
  // Switched on in Settings: a panel that has to try it out first keeps its
  // picture meanwhile, or goes dark for that moment where it does not keep up.
  // At the start it is dark anyway (prepare()).
  display_slide::hide_trials([](bool on) {
    static uint8_t brightness = 0;
    if (on) brightness = BoardHAL::getBrightness();
    BoardHAL::setBrightness(on ? 0 : brightness);
    if (on) delay(20);
  });
  // The panel stands still while it tries: the switch arrives first.
  static uint32_t wanted_ms = 0;
  list_glide::allow(configManager.getConfig().page_slide);
  if (!configManager.getConfig().page_slide) wanted_ms = 0;
  else if (!wanted_ms) wanted_ms = millis() | 1U;
  if (wanted_ms && millis() - wanted_ms >= kSwitchArrivesMs) prepare();
  display_slide::service();
  hold_drawing(g_slide.active && g_slide.drawn && !g_slide.pulled && display_slide::active() && display_slide::still());
  if (!g_slide.active) return;
  if (g_slide.pulled) {
    if (g_slide.released && !g_slide.settling && static_cast<int32_t>(millis() - g_slide.springs_ms) >= 0) {
      g_slide.settling = true;
      display_slide::settle(false, 0);
    }
    if (!display_slide::active() || (g_slide.settling && display_slide::settled())) finish();
    return;
  }
  // Something else ended it (a camera's full screen).
  if (!display_slide::active()) {
    g_slide.active = false;
    tell(true);
    return;
  }
  // As soon as it is clear, so a touch meets the new page alone. Here, not
  // where the finger is read: that can be in the middle of a flush.
  if (g_slide.settling && g_slide.forward) tell(true);
  // The switch did not come about: back to the page that is shown.
  if (!g_slide.drawn && !tiles_folder_switch_pending() && millis() - g_slide.begin_ms > 1000) {
    g_slide.drawn = g_slide.released = true;
    g_slide.drawn_ms = g_slide.released_ms = millis();
    g_slide.forward = tileConfig.getActiveFolderId() != g_slide.from_folder;
    settle_if_ready();
  }
  if (g_slide.settling && display_slide::settled()) finish();
}

}  // namespace page_slide

#endif  // DEVICE_PAGE_SLIDE
