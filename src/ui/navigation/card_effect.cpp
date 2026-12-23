#include "src/ui/navigation/card_effect.h"

#if defined(DEVICE_PAGE_SLIDE)

#include <Arduino.h>
#include <lvgl_private.h>

#include "src/devices/active_device.h"
#include "src/tiles/config/grid_layout.h"
#include "src/ui/navigation/page_slide.h"

namespace card_effect {
namespace {

// A frame that never comes (the display went to sleep).
constexpr uint32_t kDrawnWithinMs = 600;

struct Effect {
  bool active = false;
  bool drawn = false;
  bool opening = false;
  bool moves = false;
  card_grow::Rect redraw;
  uint32_t begin_ms = 0;
  uint32_t drawn_ms = 0;
};
Effect g_effect;

// What the next frame shows: asked for when the card is shown or hidden,
// taken up when LVGL starts that frame. A card that was opened and closed
// again without a frame between them (popups that are prepared) moves nothing.
struct Request {
  bool open = false;
  bool closed = false;
  card_grow::Rect card;
  card_grow::Rect outer;
  card_grow::From from = card_grow::From::Middle;
  bool any() const { return open || closed; }
};
Request g_request;

void take_up();

// The rest of the screen is copied while the card is drawn: a tile there that
// changed in the same frame would lie under the copy.
void drawing_starts(lv_event_t* event) {
  if (!g_effect.active || g_effect.drawn) return;
  const auto* display = static_cast<const lv_display_t*>(lv_event_get_target(event));
  const card_grow::Rect& own = g_effect.redraw;
  for (uint32_t i = 0; i < display->inv_p; ++i) {
    const lv_area_t& area = display->inv_areas[i];
    if (display->inv_area_joined[i]) continue;
    if (area.x1 >= own.x && area.y1 >= own.y && area.x2 < own.x + own.w && area.y2 < own.y + own.h) continue;
    DeviceImpl::displayCardWait();
    return;
  }
}

void listen() {
  static bool listening = false;
  if (listening) return;
  lv_display_t* display = lv_display_get_default();
  if (!display) return;
  lv_display_add_event_cb(display, [](lv_event_t*) { take_up(); }, LV_EVENT_REFR_START, nullptr);
  lv_display_add_event_cb(display, drawing_starts, LV_EVENT_RENDER_START, nullptr);
  listening = true;
}

void ask(const lv_area_t& area, int32_t around, card_grow::From from, bool opening) {
  if (grid_layout::turned()) return;
  const int32_t screen_w = grid_layout::screen_w(), screen_h = grid_layout::screen_h();
  const auto cut = [&](int32_t more) {
    const int32_t x1 = card_grow::clamp(area.x1 - more, 0, screen_w), y1 = card_grow::clamp(area.y1 - more, 0, screen_h);
    const int32_t x2 = card_grow::clamp(area.x2 + 1 + more, 0, screen_w), y2 = card_grow::clamp(area.y2 + 1 + more, 0, screen_h);
    return card_grow::Rect{x1, y1, x2 - x1, y2 - y1};
  };
  const card_grow::Rect card = cut(0);
  if (card.w <= 0 || card.h <= 0) return;
  listen();
  const card_grow::Rect& last = g_request.card;
  const bool same = g_request.any() && g_request.from == from && last.x == card.x && last.y == card.y && last.w == card.w &&
                    last.h == card.h;
  if (same && (opening ? g_request.closed : g_request.open)) {
    g_request = Request{};
    return;
  }
  g_request.open = opening;
  g_request.closed = !opening;
  g_request.card = card;
  g_request.outer = cut(around);
  g_request.from = from;
}

void take_up() {
  if (!g_request.any()) return;
  const Request wanted = g_request;
  g_request = Request{};
  if (page_slide::active()) return;
  finish();
  if (!DeviceImpl::displayCardReady()) return;
  card_grow::Rect redraw;
  if (!DeviceImpl::displayCardBegin(wanted.card, wanted.outer, wanted.from, wanted.open, redraw)) return;
  g_effect = Effect{};
  g_effect.active = true;
  g_effect.opening = wanted.open;
  g_effect.redraw = redraw;
  g_effect.begin_ms = millis();
  // Through the top layer, which always spans the screen (hidden_ui_frame.h).
  const lv_area_t all = {redraw.x, redraw.y, redraw.x + redraw.w - 1, redraw.y + redraw.h - 1};
  lv_obj_invalidate_area(lv_layer_top(), &all);
}

}  // namespace

void opening(const lv_area_t& area, int32_t around, card_grow::From from) { ask(area, around, from, true); }
void closing(const lv_area_t& area, int32_t around, card_grow::From from) { ask(area, around, from, false); }

void drawn() {
  if (!g_effect.active || g_effect.drawn) return;
  g_effect.drawn = true;
  g_effect.drawn_ms = millis();
  g_effect.moves = DeviceImpl::displayCardRun(g_effect.opening ? card_grow::kOpenUs : card_grow::kCloseUs);
}

void finish() {
  g_request = Request{};
  if (!g_effect.active) return;
  g_effect.active = false;
  DeviceImpl::displaySlideEnd(true);
  uint32_t pictures = 0, longest_us = 0, late = 0;
  if (g_effect.moves) DeviceImpl::displaySlideReport(pictures, longest_us, late);
  Serial.printf("[Card] %s: drawn after %lu ms, there after %lu ms, %lu pictures, longest %lu us, late %lu%s\n",
                g_effect.opening ? "opened" : "closed",
                static_cast<unsigned long>(g_effect.drawn ? g_effect.drawn_ms - g_effect.begin_ms : 0),
                static_cast<unsigned long>(millis() - g_effect.begin_ms), static_cast<unsigned long>(pictures),
                static_cast<unsigned long>(longest_us), static_cast<unsigned long>(late),
                g_effect.moves ? "" : g_effect.drawn ? ", not moved" : ", given up");
}

void service() {
  if (!g_effect.active) return;
  // Something else ended it (a camera's full screen).
  if (!DeviceImpl::displaySlideActive()) {
    g_effect.active = false;
    return;
  }
  if (g_effect.drawn ? !g_effect.moves || DeviceImpl::displaySlideSettled() : millis() - g_effect.begin_ms > kDrawnWithinMs) finish();
}

}  // namespace card_effect

#endif  // DEVICE_PAGE_SLIDE
