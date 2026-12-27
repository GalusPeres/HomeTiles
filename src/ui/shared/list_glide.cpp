#include "src/ui/shared/list_glide.h"

#include <Arduino.h>
#include <lvgl_private.h>

#include "src/core/display/area_hook.h"
#include "src/core/display/display_flush_gate.h"
#include "src/core/display/frame_pace.h"
#include "src/core/display/panel_clock.h"
#include "src/core/firmware/firmware_version.h"
#include "src/devices/common/display_slide.h"
#include "src/ui/shared/drag_frames.h"

namespace list_glide {
namespace {

// Filling: this frame draws the whole window into the list's memory, the screen
// is still on show. Leaving: this one draws it into the screen again.
enum class State : uint8_t { Off, Filling, Gliding, Leaving };

// A list that came to rest is the screen's again after this long: before the
// next touch can become a swipe.
constexpr uint32_t kRestMs = 120;
constexpr uint32_t kNeverMs = 60000;
constexpr uint32_t kUsualPictureUs = 16000;
// Between the frame that is ready and the picture that shows it: the loop comes
// round every few milliseconds.
constexpr uint32_t kSpareUs = 2500;
constexpr uint32_t kWaitMs = 40;
constexpr int32_t kStep = 4;
constexpr int32_t kPixelsBeside = 2048;  // less is written faster than started (display_manager.cpp)

lv_display_t* g_display = nullptr;
lv_indev_t* g_input = nullptr;
bool g_allowed = false;

State g_state = State::Off;
lv_obj_t* g_list = nullptr;
lv_obj_t* g_asked = nullptr;    // in this touch already
uint32_t g_asked_at = 0;
lv_area_t g_seen;               // what shows of the list
lv_area_t g_window;             // what of it the panel moves
int32_t g_scroll = 0;
int32_t g_top = 0;              // the memory's row at the window's upper edge
int32_t g_sent = 0;             // on the panel, or with its next picture
int32_t g_before = 0;           // on it until then
bool g_wrote = false;           // into the memory, since the last show()
lv_area_t g_beside[8];          // drawn on the screen in this frame
uint32_t g_beside_count = 0;
uint32_t g_moved_ms = 0;
bool g_expects = false;         // the next area LVGL marks is the whole list's
lv_area_t g_strip;
const char* g_why = "";

struct Usual {
  uint32_t refresh_ms = 0, animation_ms = 0, reading_ms = 0;
} g_usual;
lv_timer_t* g_tick = nullptr;
bool g_paced = false;
uint32_t g_tick_us = 0;
uint32_t g_took_us = 0;

struct Count {
  uint32_t since_ms = 0, first_us = 0, frames = 0, whole = 0, missed = 0, waited = 0, drawn_us = 0, longest_us = 0;
} g_count;
uint32_t g_frame_us = 0;

lv_area_t* areas() { return g_display->inv_areas; }

// ---- May the panel move it? ------------------------------------------------

bool has_line(const lv_obj_t* obj) {
  return lv_obj_get_style_border_width(obj, LV_PART_MAIN) > 0 && lv_obj_get_style_border_opa(obj, LV_PART_MAIN) > LV_OPA_MIN &&
         lv_obj_get_style_border_side(obj, LV_PART_MAIN) != LV_BORDER_SIDE_NONE;
}

// Draws something itself there. `area` lies within what its parents let out.
bool draws(const lv_obj_t* obj, const lv_area_t& area) {
  if (obj->class_p != &lv_obj_class && obj->class_p != &lv_button_class) return true;
  if (lv_obj_get_style_bg_opa(obj, LV_PART_MAIN) > LV_OPA_MIN || lv_obj_get_style_bg_image_src(obj, LV_PART_MAIN) || has_line(obj)) return true;
  // An outline lies around it: the light theme's screen corners are one each,
  // and a list in a corner lies within its rounding (V2 b11: "something over
  // everything", and every list was drawn as before).
  if (lv_obj_get_style_outline_width(obj, LV_PART_MAIN) > 0 && lv_obj_get_style_outline_opa(obj, LV_PART_MAIN) > LV_OPA_MIN &&
      !lv_area_is_in(&area, &obj->coords, lv_obj_get_style_radius(obj, LV_PART_MAIN))) {
    return true;
  }
  if (lv_obj_get_style_shadow_width(obj, LV_PART_MAIN) > 0 && lv_obj_get_style_shadow_opa(obj, LV_PART_MAIN) > LV_OPA_MIN) return true;
  if (!obj->spec_attr) return false;
  // Or somebody draws for it. Not at the begin or the end of a drawing: that is
  // where the test builds' probes listen, on LVGL's own layers, too
  // (tile_frame_probe.cpp; V2 b11).
  const lv_array_t& list = obj->spec_attr->event_list.array;
  lv_event_dsc_t* const* at = reinterpret_cast<lv_event_dsc_t* const*>(list.data);
  for (uint32_t i = 0; i < list.size; ++i) {
    const uint32_t code = at[i]->filter & ~static_cast<uint32_t>(LV_EVENT_PREPROCESS);
    if (code == LV_EVENT_DRAW_MAIN || code == LV_EVENT_DRAW_MAIN_END || code == LV_EVENT_DRAW_POST) return true;
  }
  return false;
}

// What is in the way, for the log.
const lv_obj_t* g_in_the_way = nullptr;

// The object or something in it shows there.
bool shows(const lv_obj_t* obj, const lv_area_t& area) {
  if (lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) || lv_obj_get_style_opa(obj, LV_PART_MAIN) <= LV_OPA_MIN) return false;
  lv_area_t own = obj->coords;
  const int32_t beyond = lv_obj_get_ext_draw_size(obj);
  lv_area_increase(&own, beyond, beyond);
  if (lv_area_is_on(&own, &area) && draws(obj, area)) {
    g_in_the_way = obj;
    return true;
  }
  // What it holds shows inside it, unless it lets it out.
  lv_area_t inside = area;
  if (!lv_obj_has_flag(obj, LV_OBJ_FLAG_OVERFLOW_VISIBLE) && !lv_area_intersect(&inside, &area, &obj->coords)) return false;
  for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
    if (shows(lv_obj_get_child(obj, static_cast<int32_t>(i)), inside)) return true;
  }
  return false;
}

// Its background there is one color.
bool flat(const lv_obj_t* obj, const lv_area_t& area) {
  return lv_obj_get_style_bg_grad_dir(obj, LV_PART_MAIN) == LV_GRAD_DIR_NONE && !lv_obj_get_style_bg_grad(obj, LV_PART_MAIN) &&
         !lv_obj_get_style_bg_image_src(obj, LV_PART_MAIN) &&
         lv_area_is_in(&area, &obj->coords, lv_obj_get_style_radius(obj, LV_PART_MAIN));
}

// Nothing of its edge lies there.
bool within_line(const lv_obj_t* obj, const lv_area_t& area) {
  if (!has_line(obj)) return true;
  lv_area_t inner = obj->coords;
  const int32_t line = lv_obj_get_style_border_width(obj, LV_PART_MAIN);
  lv_area_increase(&inner, -line, -line);
  return lv_area_is_in(&area, &inner, 0);
}

bool as_it_is(const lv_obj_t* obj) {
  return lv_obj_get_layer_type(obj) == LV_LAYER_TYPE_NONE && lv_obj_get_style_opa(obj, LV_PART_MAIN) >= LV_OPA_MAX;
}

bool because(const char* why) {
  g_why = why;
  return false;
}

// There shows the list alone, over one color: moved, the picture is the one
// LVGL would draw.
bool plain(lv_obj_t* list, const lv_area_t& area) {
  bool covered = false;
  // From the list out to the screen. What lies in front of it comes after it in
  // its parent, or after one of its parents.
  const lv_obj_t* inner = nullptr;
  for (const lv_obj_t* obj = list; obj; inner = obj, obj = lv_obj_get_parent(obj)) {
    if (!as_it_is(obj)) return because("see-through or turned");
    bool behind = true;
    for (uint32_t i = 0; i < lv_obj_get_child_count(obj); ++i) {
      const lv_obj_t* child = lv_obj_get_child(obj, static_cast<int32_t>(i));
      if (child == inner) {
        behind = false;
        continue;
      }
      if (!inner) {
        if (lv_obj_has_flag(child, LV_OBJ_FLAG_FLOATING) && shows(child, area)) return because("something stands still in it");
      } else if (!(behind && covered) && shows(child, area)) {
        return because(behind ? "something behind it" : "something over it");
      }
    }
    if (!covered && lv_obj_get_style_bg_opa(obj, LV_PART_MAIN) > LV_OPA_MIN) {
      if (!flat(obj, area)) return because("its background");
      covered = lv_obj_get_style_bg_opa(obj, LV_PART_MAIN) >= LV_OPA_MAX;
    }
    if (!within_line(obj, area)) return because("a line around it");
  }
  if (!covered) return because("nothing behind it");
  // `inner` is the screen, or one of LVGL's layers over it.
  const lv_obj_t* const top = lv_display_get_layer_top(g_display);
  const lv_obj_t* const system = lv_display_get_layer_sys(g_display);
  if (inner != top && inner != system && inner != lv_display_get_screen_active(g_display)) return because("another screen");
  if (inner != system && shows(system, area)) return because("something over everything");
  if (inner != system && inner != top && shows(top, area)) return because("something over the screen");
  return true;
}

// ---- Its areas -------------------------------------------------------------

bool visible_part(lv_obj_t* list, lv_area_t& part) {
  part = list->coords;
  return lv_obj_area_is_visible(list, &part);
}

void invalidate(const lv_area_t& area) {
  if (area.x1 <= area.x2 && area.y1 <= area.y2) lv_inv_area(g_display, &area);
}

// What shows of `area` beside the window: at most four parts.
template <typename Fn>
void beside_window(const lv_area_t& area, Fn fn) {
  lv_area_t in;
  if (!lv_area_intersect(&in, &area, &g_window)) {
    fn(area);
    return;
  }
  const lv_area_t parts[] = {{area.x1, area.y1, area.x2, in.y1 - 1},
                             {area.x1, in.y2 + 1, area.x2, area.y2},
                             {area.x1, in.y1, in.x1 - 1, in.y2},
                             {in.x2 + 1, in.y1, area.x2, in.y2}};
  for (const lv_area_t& part : parts) {
    if (part.x1 <= part.x2 && part.y1 <= part.y2) fn(part);
  }
}

// What LVGL marked before the list moved lies `by` rows further up now.
void move_marked(int32_t by) {
  lv_area_t again[4];
  uint32_t count = 0;
  bool all = false;
  for (uint32_t i = 0; i < g_display->inv_p;) {
    lv_area_t& area = areas()[i];
    lv_area_t in;
    if (!lv_area_intersect(&in, &area, &g_window)) {
      ++i;
      continue;
    }
    const bool inside = lv_area_is_in(&area, &g_window, 0);
    lv_area_move(&in, 0, -by);
    lv_area_t moved;
    const bool stays = lv_area_intersect(&moved, &in, &g_window);
    if (inside && stays) {
      area = moved;
    } else if (inside) {
      area = areas()[--g_display->inv_p];
      continue;
    } else if (stays) {
      if (count < sizeof(again) / sizeof(again[0])) again[count++] = moved;
      else all = true;
    }
    ++i;
  }
  if (all) invalidate(g_window);
  for (uint32_t i = 0; i < count; ++i) invalidate(again[i]);
}

// An area over the window's edge is drawn in parts: the list's memory and the
// screen are two places.
void part_areas() {
  const uint32_t marked = g_display->inv_p;
  for (uint32_t i = 0; i < marked; ++i) {
    const lv_area_t area = areas()[i];
    lv_area_t in;
    if (!lv_area_intersect(&in, &area, &g_window) || lv_area_is_in(&area, &g_window, 0)) continue;
    uint32_t parts = 0;
    beside_window(area, [&](const lv_area_t&) { ++parts; });
    if (g_display->inv_p + parts > LV_INV_BUF_SIZE) continue;  // flush() parts it then
    areas()[i] = in;
    beside_window(area, [&](const lv_area_t& part) {
      g_display->inv_area_joined[g_display->inv_p] = 0;
      areas()[g_display->inv_p++] = part;
    });
  }
}

// LVGL is about to mark an area (lv_inv_area): after a step the whole list.
void narrow(lv_area_t* area) {
  if (!g_expects) return;
  g_expects = false;
  if (lv_area_is_equal(area, &g_seen)) *area = g_strip;
}

// ---- On its way -------------------------------------------------------------

void on_scroll(lv_event_t* event) {
  if (lv_event_get_target(event) != g_list || g_state == State::Off) return;
  const int32_t scroll = lv_obj_get_scroll_y(g_list);
  const int32_t by = scroll - g_scroll;
  g_scroll = scroll;
  g_moved_ms = lv_tick_get();
  // Until the window's first frame is drawn, all of it is marked.
  if (g_state != State::Gliding || !by) return;
  g_top += by;
  const int32_t height = lv_area_get_height(&g_window);
  if (LV_ABS(by) >= height || !plain(g_list, g_window)) {
    ++g_count.whole;
    invalidate(g_window);
    return;
  }
  move_marked(by);
  beside_window(g_seen, invalidate);
  g_strip = g_window;
  if (by > 0) g_strip.y1 = g_window.y2 - by + 1;
  else g_strip.y2 = g_window.y1 - by - 1;
  if (lv_display_is_invalidation_enabled(g_display)) g_expects = true;
}

void on_deleted(lv_event_t* event) {
  if (lv_event_get_target(event) == g_list) g_list = nullptr;
}

void unpace();

void forget() {
  g_expects = false;
  if (g_list) {
    lv_obj_remove_event_cb(g_list, on_scroll);
    lv_obj_remove_event_cb(g_list, on_deleted);
  }
  g_list = nullptr;
  g_state = State::Off;
  unpace();
}

void report() {
#if defined(HOMETILES_BETA_BUILD) || defined(HOMETILES_TEST_BUILD)
  if (g_count.frames < 8) return;
  Serial.printf("[List] %ldx%ld for %lu ms: first %lu us, then %lu frames, avg %lu max %lu us, %lu drawn whole, %lu late, waited %lu times\n",
                static_cast<long>(lv_area_get_width(&g_window)), static_cast<long>(lv_area_get_height(&g_window)),
                static_cast<unsigned long>(lv_tick_elaps(g_count.since_ms)), static_cast<unsigned long>(g_count.first_us),
                static_cast<unsigned long>(g_count.frames), static_cast<unsigned long>(g_count.drawn_us / g_count.frames),
                static_cast<unsigned long>(g_count.longest_us), static_cast<unsigned long>(g_count.whole),
                static_cast<unsigned long>(g_count.missed), static_cast<unsigned long>(g_count.waited));
#endif
}

// ---- Its own time ------------------------------------------------------------
// One frame for every picture of the panel, ready shortly before it begins: the
// finger is read, what glides goes on, the rows that came in are drawn. LVGL's
// timers for the three rest meanwhile.

void plan() {
  uint32_t since_us = 0, period_us = 0;
  const uint32_t gone_us = micros() - g_tick_us;
  uint32_t wait_us = 0;
  if (panel_clock::read(since_us, period_us)) {
    const display_slide::ListRing* ring = display_slide::list();
    const uint32_t lead_us = g_took_us + kSpareUs + (ring && ring->early_us ? ring->early_us() : 0);
    // Not twice for the same picture.
    const uint32_t least_us = gone_us + 500 > period_us * 3 / 4 ? 500 : period_us * 3 / 4 - gone_us;
    wait_us = frame_pace::until_start_us(since_us, period_us, lead_us, least_us);
  } else {
    wait_us = gone_us < kUsualPictureUs ? kUsualPictureUs - gone_us : 1000;
  }
  const uint32_t ms = (gone_us + wait_us) / 1000;
  lv_timer_set_period(g_tick, ms ? ms : 1);
}

void tick(lv_timer_t*) {
  uint32_t since_us = 0, period_us = 0;
  if (!panel_clock::read(since_us, period_us)) period_us = kUsualPictureUs;
  const uint32_t now_us = micros();
  if (g_state == State::Gliding && now_us - g_tick_us > period_us * 3 / 2) ++g_count.missed;
  g_tick_us = now_us;
  drag_frames::list_frame(period_us);
  lv_indev_read(g_input);
  if (g_state == State::Off) return;  // a swipe took the panel
  lv_refr_now(g_display);
  if (g_state == State::Off) return;
  const uint32_t took_us = micros() - g_tick_us;
  g_took_us = took_us > g_took_us ? took_us : (g_took_us * 15 + took_us) / 16;
  if (g_took_us > 2 * period_us) g_took_us = 2 * period_us;
  plan();
}

void pace() {
  if (g_paced) return;
  lv_timer_t* const refresh = lv_display_get_refr_timer(g_display);
  lv_timer_t* const animation = lv_anim_get_timer();
  lv_timer_t* const reading = lv_indev_get_read_timer(g_input);
  if (!g_tick) g_tick = lv_timer_create(tick, 1, nullptr);
  if (!refresh || !animation || !reading || !g_tick) return;
  g_paced = true;
  g_usual = {refresh->period, animation->period, reading->period};
  lv_timer_set_period(refresh, kNeverMs);
  lv_timer_set_period(animation, kNeverMs);
  lv_timer_set_period(reading, kNeverMs);
  g_tick_us = micros();
  g_took_us = 6000;
  plan();
  lv_timer_reset(g_tick);
  lv_timer_resume(g_tick);
}

void unpace() {
  if (!g_paced) return;
  g_paced = false;
  lv_timer_pause(g_tick);
  if (lv_timer_t* refresh = lv_display_get_refr_timer(g_display)) {
    lv_timer_set_period(refresh, g_usual.refresh_ms);
    lv_timer_ready(refresh);
  }
  if (lv_timer_t* animation = lv_anim_get_timer()) lv_timer_set_period(animation, g_usual.animation_ms);
  if (lv_timer_t* reading = lv_indev_get_read_timer(g_input)) lv_timer_set_period(reading, g_usual.reading_ms);
}

// ---- Begin and end ----------------------------------------------------------

// A list that goes up or down under a finger.
lv_obj_t* scrolled() {
  lv_obj_t* const list = g_input ? lv_indev_get_scroll_obj(g_input) : nullptr;
  if (!list || lv_indev_get_scroll_dir(g_input) != LV_DIR_VER) return nullptr;
  return list == g_asked && g_asked_at == g_input->pr_timestamp ? nullptr : list;
}

void start(lv_obj_t* list) {
  g_asked = list;
  g_asked_at = g_input->pr_timestamp;
  if (display_slide::active()) return;
  g_why = "the panel";
  g_in_the_way = nullptr;
  lv_area_t seen;
  if (!visible_part(list, seen) || lv_obj_get_ext_draw_size(list) || lv_obj_has_flag(list, LV_OBJ_FLAG_OVERFLOW_VISIBLE)) return;
  // Its scrollbar stays with the screen, and so do up to three pixels at every
  // side: the panel reads its picture in whole fours.
  lv_area_t across, bar;
  lv_obj_get_scrollbar_area(list, &across, &bar);
  lv_area_t window = seen;
  const bool has_bar = bar.x1 <= bar.x2 && bar.y1 <= bar.y2 && lv_area_is_on(&bar, &window);
  if (has_bar) {
    if (bar.x1 + bar.x2 > seen.x1 + seen.x2) window.x2 = bar.x1 - 1;
    else window.x1 = bar.x2 + 1;
  }
  window.x1 = (window.x1 + kStep - 1) / kStep * kStep;
  window.y1 = (window.y1 + kStep - 1) / kStep * kStep;
  window.x2 = (window.x2 + 1) / kStep * kStep - 1;
  window.y2 = (window.y2 + 1) / kStep * kStep - 1;
  if (window.x2 - window.x1 < 100 || window.y2 - window.y1 < 100) return;
  bool begun = plain(list, window);
  if (begun) {
    const char* const why = g_why;
    display_slide::ListWindow wanted{window.x1, window.y1, lv_area_get_width(&window), lv_area_get_height(&window)};
    const lv_area_t whole = {0, window.y1, lv_display_get_horizontal_resolution(g_display) - 1, window.y2};
    wanted.alone = !has_bar && plain(list, whole);
    g_why = why;
    begun = display_slide::begin_list(wanted);
  }
  const display_slide::ListRing* const ring = display_slide::list();
  if (!begun || !ring) {
    if (begun) display_slide::end_list();
#if defined(HOMETILES_BETA_BUILD) || defined(HOMETILES_TEST_BUILD)
    Serial.printf("[List] %ldx%ld drawn as before: %s", static_cast<long>(lv_area_get_width(&seen)), static_cast<long>(lv_area_get_height(&seen)), g_why);
    if (const lv_obj_t* const other = g_in_the_way) {
      Serial.printf(" (%s %ldx%ld@%ld,%ld, child %ld of %lu)", other->class_p->name ? other->class_p->name : "?",
                    static_cast<long>(lv_area_get_width(&other->coords)), static_cast<long>(lv_area_get_height(&other->coords)),
                    static_cast<long>(other->coords.x1), static_cast<long>(other->coords.y1), static_cast<long>(lv_obj_get_index(other)),
                    static_cast<unsigned long>(lv_obj_get_parent(other) ? lv_obj_get_child_count(lv_obj_get_parent(other)) : 0));
    }
    Serial.println("");
#endif
    return;
  }
  g_list = list;
  g_seen = seen;
  g_window = {ring->window.x, ring->window.y, ring->window.x + ring->window.w - 1, ring->window.y + ring->window.h - 1};
  g_scroll = lv_obj_get_scroll_y(list);
  g_top = g_sent = g_before = 0;
  g_wrote = false;
  g_beside_count = 0;
  g_moved_ms = lv_tick_get();
  g_count = Count();
  g_count.since_ms = g_moved_ms;
  g_frame_us = micros();
  lv_obj_add_event_cb(list, on_scroll, LV_EVENT_SCROLL, nullptr);
  lv_obj_add_event_cb(list, on_deleted, LV_EVENT_DELETE, nullptr);
  g_state = State::Filling;
  invalidate(g_window);
  drag_frames::list_begins();
}

void leave() {
  g_state = State::Leaving;
  g_expects = false;
  invalidate(g_window);
}

// Something else took the panel (the camera's full screen, a picture drawn out
// of sight): it shows the screen, where the list still stands as it began.
void lost() {
  const lv_area_t window = g_window;
  report();
  forget();
  // Unless a page has the panel already.
  if (display_slide::list()) display_slide::end_list();
  invalidate(window);
}

// Rows the panel still reads are not written over: a very quick flick waits for
// the picture.
void hold_back() {
  const display_slide::ListRing* ring = display_slide::list();
  const int32_t spare = ring->rows - lv_area_get_height(&g_window) - kStep;
  const auto free = [&] { return LV_ABS(g_top - g_sent) <= spare && LV_ABS(g_top - g_before) <= spare; };
  if (ring->taken()) g_before = g_sent;
  if (free()) return;
  ++g_count.waited;
  for (const uint32_t since = millis(); !ring->taken() && millis() - since < kWaitMs;) delay(1);
  g_before = g_sent;
}

void on_refresh(lv_event_t*) {
  g_frame_us = micros();
  if (g_state == State::Off) {
    lv_obj_t* const list = scrolled();
    if (!list || !g_allowed || !display_slide::lists()) return;
    start(list);
    if (g_state == State::Off) return;
  } else if (g_state != State::Leaving) {
    const display_slide::ListRing* const ring = display_slide::list();
    if (!display_slide::active() || !ring || (ring->alive && !ring->alive())) {
      lost();
      return;
    }
    // What the layout still moves belongs to this frame, too.
    lv_obj_update_layout(lv_display_get_screen_active(g_display));
    lv_obj_update_layout(lv_display_get_layer_top(g_display));
    lv_area_t seen;
    const bool there = g_list && visible_part(g_list, seen) && lv_area_is_equal(&seen, &g_seen);
    if (!there || !g_allowed || (!lv_obj_is_scrolling(g_list) && lv_tick_elaps(g_moved_ms) >= kRestMs)) leave();
  }
  if (g_state == State::Gliding) hold_back();
  if (g_state == State::Filling || g_state == State::Gliding) part_areas();
}

void on_ready(lv_event_t*) {
  if (g_state == State::Off) return;
  const uint32_t took_us = micros() - g_frame_us;
  if (g_state == State::Leaving) {
    report();
    forget();
    display_slide::end_list();
    return;
  }
  const display_slide::ListRing* const ring = display_slide::list();
  if (!ring) return;  // on_refresh() finds it lost
  bool wrote = g_wrote;
  g_wrote = false;
  if (ring->beside && g_beside_count) {
    wrote = true;
    for (uint32_t i = 0; i < g_beside_count; ++i) {
      const lv_area_t& area = g_beside[i];
      ring->beside(area.x1, area.y1, lv_area_get_width(&area), lv_area_get_height(&area));
    }
  }
  g_beside_count = 0;
  if (g_state == State::Filling) {
    g_state = State::Gliding;
    g_count.first_us = took_us;
    ring->show(g_top);
    pace();
    return;
  }
  if (g_top == g_sent) {
    // A value in it changed: the same place, another content.
    if (wrote) ring->show(g_top);
    return;
  }
  if (ring->taken()) g_before = g_sent;
  g_sent = g_top;
  ring->show(g_top);
  ++g_count.frames;
  g_count.drawn_us += took_us;
  if (took_us > g_count.longest_us) g_count.longest_us = took_us;
}

}  // namespace

void init(lv_display_t* display, lv_indev_t* input) {
  if (!display || !input || g_display) return;
  g_display = display;
  g_input = input;
  area_hook::g_narrow = narrow;
  lv_display_add_event_cb(display, on_refresh, LV_EVENT_REFR_START, nullptr);
  lv_display_add_event_cb(display, on_ready, LV_EVENT_REFR_READY, nullptr);
  display_slide::let_go_with(let_go);
}

void allow(bool on) { g_allowed = on; }

bool active() { return g_state != State::Off; }

bool flush(const lv_area_t& area, const uint8_t* pixels, bool last) {
  if (g_state != State::Filling && g_state != State::Gliding) return false;
  const display_slide::ListRing* const ring = display_slide::list();
  lv_area_t in;
  if (!ring) return false;
  if (!lv_area_is_in(&area, &g_window, 0)) {
    // The screen gets it, and some panels a copy of that.
    lv_area_t* const last = &g_beside[sizeof(g_beside) / sizeof(g_beside[0]) - 1];
    if (g_beside_count < sizeof(g_beside) / sizeof(g_beside[0])) g_beside[g_beside_count++] = area;
    else lv_area_join(last, last, &area);
  }
  if (!lv_area_intersect(&in, &area, &g_window)) return false;
  const uint16_t* const data = reinterpret_cast<const uint16_t*>(pixels);
  const int32_t width = lv_area_get_width(&area);
  const int32_t height = lv_area_get_height(&area);
  g_wrote = true;
  if (lv_area_is_in(&area, &g_window, 0)) {
    const int32_t x = area.x1 - g_window.x1, row = g_top + area.y1 - g_window.y1;
    if (!last && ring->write_beside && width * height >= kPixelsBeside &&
        display_flush_gate::begin_on({ring->write_beside, ring->written, ring->finish}, x, row, width, height, data)) {
      return true;
    }
    ring->write(x, row, width, height, data);
    return true;
  }
  // Too many areas to part them (part_areas()): the list's rows of it one by
  // one, and the screen gets all of it.
  for (int32_t y = in.y1; y <= in.y2; ++y) {
    ring->write(in.x1 - g_window.x1, g_top + y - g_window.y1, lv_area_get_width(&in), 1,
                data + static_cast<size_t>(y - area.y1) * width + (in.x1 - area.x1));
  }
  return false;
}

void let_go() {
  if (g_state == State::Off) return;
  if (g_state != State::Leaving) leave();
  lv_refr_now(g_display);
}

}  // namespace list_glide
