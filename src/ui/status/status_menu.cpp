#include "src/ui/status/status_menu.h"

#include "src/ui/navigation/card_effect.h"

#include <Arduino.h>
#include <Preferences.h>
#include <stdio.h>
#include <string.h>

#include "src/audio/voice_timer_contract.h"
#include "src/core/config/config_manager.h"
#include "src/core/config/tile_radius.h"
#include "src/ui/shared/text_scroll.h"
#include "src/ui/status/head_stack_math.h"
#include "src/core/i18n/i18n.h"
#include "src/core/power/power_manager.h"
#include "src/tiles/config/grid_layout.h"
#include "src/tiles/config/tile_config.h"
#include "src/tiles/config/tile_layouts.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/ui/popups/popup_layout.h"
#include "src/ui/shared/icon_lock_mark.h"
#include "src/ui/shared/tabular_digits.h"
#include "src/ui/shared/ui_surface_style.h"
#include "src/ui/shared/card_cover.h"
#include "src/ui/shared/ui_theme.h"
#include "src/audio/speaker.h"
#include "src/ui/status/head_stack.h"
#include "src/video/local_camera/local_camera.h"
#include "src/ui/status/panel_messages.h"
#include "src/ui/status/status_order.h"
#include "src/ui/tabs/settings/settings_model.h"
#include "src/ui/tabs/settings/settings_parts.h"
#include "src/ui/tabs/settings/settings_style.h"
#include "src/ui/tabs/tiles/home_bar.h"
#include "src/ui/timers/timer_ui.h"
#include "src/ui/timers/voice_timers.h"
#include "src/ui/ui_manager.h"

namespace status_menu {
namespace {

using voice_timer::Timer;

// Untouched this long it closes by itself: as long as the pages card on the
// left (page_preview.cpp; user 2026-12-07, it was 30 s).
constexpr uint32_t kIdleCloseMs = 10000;
constexpr uint32_t kTickMs = 250;
// The Timer tab's presets, two rows of three.
constexpr uint32_t kPresetMinutes[] = {1, 3, 5, 10, 15, 30};
constexpr int kPresetColumns = 3;
// The length to set: hours, minutes, seconds, and where each wraps.
constexpr int kFieldCount = 3;
constexpr int kFieldLimit[kFieldCount] = {24, 60, 60};

// The mockup's 1280x800 pixels on this panel.
constexpr int s(int value) { return popup_layout::scale(value); }

const i18n::Strings& tr() { return i18n::strings(configManager.getConfig().language); }

struct TimerRow {
  // Its place in voice_timers (the list's order is status_order.h's).
  uint8_t source = 0;
  lv_obj_t* left = nullptr;
  char id[voice_timer::kMaxIdChars + 1] = {};
  bool active = true;
};

struct MessageRow {
  lv_obj_t* age = nullptr;
  // Its place in panel_messages (the list's order is status_order.h's).
  uint8_t source = 0;
  char id[panel_message::kMaxIdChars + 1] = {};
};

struct State {
  // The whole screen under the card: a tap there closes it. It draws nothing
  // (page_preview.cpp: it comes and goes without a whole-screen redraw).
  lv_obj_t* catcher = nullptr;
  lv_obj_t* card = nullptr;
  Tab tab = Tab::Status;
  lv_timer_t* tick = nullptr;
  lv_obj_t* brightness_value = nullptr;
  lv_obj_t* volume_value = nullptr;
  TimerRow rows[voice_timer::kMaxTimers];
  uint8_t row_count = 0;
  MessageRow messages[panel_message::kMaxMessages];
  uint8_t message_count = 0;
  // What the built card shows of the timers and the messages; anything else
  // builds it again.
  uint32_t generation = 0;
  uint32_t message_generation = 0;
  bool hours = false;
  // The rows of what records (live_rows()).
  uint8_t live = 0;
  // The Status tab stays built while the card is closed (user 2026-12-09:
  // the card opened slowly; V2 log: 30 to 40 ms of each opening went into
  // building it): hidden, an opening only shows it. `shown` tells the two
  // apart.
  bool shown = false;
  // What the kept card was built for (kept_fresh()); anything else builds it
  // again, in the background (on_keep) or at the opening.
  uint32_t kept_card = 0;
  uint32_t kept_text = 0;
  const i18n::Strings* kept_strings = nullptr;
  int kept_brightness = 0;
  int kept_volume = 0;
  // The gear's lock mark follows the Settings PIN (user 2026-12-13: after the
  // PIN was removed the kept card kept the lock until a restart).
  bool kept_pin = false;
  int kept_place[4] = {};
  lv_obj_t* list = nullptr;
  // The list's place, its rows' width and its "nothing going on" line.
  int list_x = 0;
  int list_y = 0;
  int list_w = 0;
  lv_obj_t* empty = nullptr;
  lv_timer_t* keeper = nullptr;
};
State g_state;
// The length the Timer tab starts, kept between openings and restarts (user
// 2026-12-13: after a restart it was back at 5 min). Stored in seconds when
// the Timer tab goes and the length changed: one flash write per change.
int g_length[kFieldCount] = {0, 5, 0};
constexpr const char* kLengthPrefsNamespace = "status_card";
constexpr const char* kLengthPrefsKey = "timer_len";
bool g_length_loaded = false;
uint32_t g_length_stored = 0;  // seconds as stored, 0 = none

uint32_t length_seconds() {
  return static_cast<uint32_t>(g_length[0]) * 3600u + static_cast<uint32_t>(g_length[1]) * 60u +
         static_cast<uint32_t>(g_length[2]);
}

// The stored length, read once before the Timer tab first shows it; none
// or an invalid one keeps 5 min.
void load_length() {
  if (g_length_loaded) return;
  g_length_loaded = true;
  Preferences prefs;
  if (!prefs.begin(kLengthPrefsNamespace, true)) return;
  const uint32_t seconds = prefs.getUInt(kLengthPrefsKey, 0);
  prefs.end();
  if (!seconds || seconds > voice_timer::kMaxSeconds ||
      seconds / 3600u >= static_cast<uint32_t>(kFieldLimit[0])) {
    return;
  }
  g_length[0] = static_cast<int>(seconds / 3600u);
  g_length[1] = static_cast<int>(seconds / 60u % 60u);
  g_length[2] = static_cast<int>(seconds % 60u);
  g_length_stored = seconds;
}

void save_length() {
  if (!g_length_loaded) return;
  const uint32_t seconds = length_seconds();
  if (!seconds || seconds == g_length_stored) return;
  Preferences prefs;
  if (!prefs.begin(kLengthPrefsNamespace, false)) return;
  prefs.putUInt(kLengthPrefsKey, seconds);
  prefs.end();
  g_length_stored = seconds;
  Serial.printf("[Status] Timer length kept: %lu s\n", static_cast<unsigned long>(seconds));
}

// Where everything sits, in card pixels unless noted.
struct Places {
  int card_x;  // screen
  int card_y;  // screen
  int card_w;
  int card_h;
  int band;   // the head: the X's box
  int frame;  // around the head's circle
  int pad;    // the body's side margin
  int body_y;
  int nav_y;
  bool timers;
  bool volume;
};

Places places() {
  const home_bar::Geometry head = home_bar::geometry();
  const home_bar::NavPlaces nav = home_bar::nav_places();
  const int screen_w = grid_layout::screen_w();
  Places p{};
  p.frame = nav.frame;
  p.band = head.disc + 2 * nav.frame;
  p.pad = s(11);
  p.timers = voice_timers::supported();
  p.volume = settings_model::sound_values().speaker;
  // Beside the tiles on a landscape screen; otherwise the mockup's 600 of
  // 720 pixels (user 2026-12-07: the screen's whole width was too wide on
  // the 480 panel).
  p.card_w = screen_w > grid_layout::screen_h() ? s(624) : screen_w * 5 / 6;
  if (p.card_w > screen_w - 2 * GRID_GAP) p.card_w = screen_w - 2 * GRID_GAP;
  p.card_x = screen_w - GRID_GAP - p.card_w;
  p.card_y = head.center_y - head.disc / 2 - nav.frame;
  p.body_y = p.band + s(4);
  // The sliders, a line, the list (three rows and the fourth peeking out),
  // the bottom row. Always room for both sliders: without the volume slider
  // (no speaker of its own) the list takes its place, so the card is as tall
  // as on every other board (user 2026-12-12: the S3's was a row shorter).
  p.nav_y = p.body_y + 2 * s(72) + s(13) + s(264) + s(16);
  p.card_h = p.nav_y + s(68) + s(19);
  return p;
}

lv_obj_t* plain(lv_obj_t* parent) {
  lv_obj_t* obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_remove_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  return obj;
}

lv_obj_t* icon_label(lv_obj_t* parent, const char* icon, uint32_t color) {
  lv_obj_t* label = lv_label_create(parent);
  lv_label_set_text(label, getMdiChar(icon).c_str());
  if (FONT_MDI_ICONS) lv_obj_set_style_text_font(label, FONT_MDI_ICONS, 0);
  lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
  return label;
}

lv_obj_t* text_label(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const char* text) {
  lv_obj_t* label = lv_label_create(parent);
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
  lv_label_set_text(label, text ? text : "");
  return label;
}

// The status card's color (home_bar::head_card: between the tile's card and
// the popups').
uint32_t card_color() { return home_bar::head_card(); }
settings_style::Colors colors() { return settings_style::colors(card_color()); }

// A row of the list is the head's pill (head_stack.cpp): the tile's card, its
// frame line, the same circle and fill (user 2026-12-09: a message was a
// different grey here than in the head).
settings_style::Colors pill_colors() { return settings_style::colors(tileDefaultBgColor()); }

// A row's inner corner: the row's own, moved in by `inset`, so a disc or a
// pressed X stays concentric with it.
int pill_inner_radius(int inset) {
  return tile_radius::inset(ui_surface_style::radius(tile_radius::kMinimum), inset);
}

// A row's surface. Not press-locked, so a drag scrolls the list. Its corner
// is the tiles'.
void pill_surface(lv_obj_t* box, uint32_t rest) {
  lv_obj_set_style_radius(box, ui_surface_style::radius(tile_radius::kMinimum), 0);
  lv_obj_set_style_bg_color(box, lv_color_hex(rest), 0);
  lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
  // No pressed color: a row does nothing under a finger (user 2026-12-10; it
  // also tinted only the row, not its circle).
  ui_surface_style::apply_global_tile_border(box);
  lv_obj_add_flag(box, LV_OBJ_FLAG_CLICKABLE);
}

// A round or pill-shaped control without a fill at rest (user: a circle only
// while pressed), `pressed` under the finger.
lv_obj_t* press_area(lv_obj_t* parent, int w, int h, uint32_t pressed, lv_event_cb_t on_click, void* data) {
  lv_obj_t* obj = plain(parent);
  lv_obj_set_size(obj, w, h);
  lv_obj_set_style_radius(obj, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(obj, lv_color_hex(pressed), LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(obj, LV_OPA_COVER, LV_STATE_PRESSED);
  lv_obj_add_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK));
  lv_obj_add_event_cb(obj, on_click, LV_EVENT_CLICKED, data);
  return obj;
}

// A hairline across the card.
void hairline(lv_obj_t* card, int x, int y, int w) {
  lv_obj_t* line = plain(card);
  lv_obj_set_pos(line, x, y);
  lv_obj_set_size(line, w, 1);
  lv_obj_set_style_bg_color(line, lv_color_hex(ui_theme::text()), 0);
  lv_obj_set_style_bg_opa(line, settings_style::kSeparatorOpa, 0);
}

void set_percent(lv_obj_t* label, int percent) {
  if (!label) return;
  char text[16];
  snprintf(text, sizeof(text), "%d %%", percent);
  lv_label_set_text(label, text);
}

bool finger_down() {
  for (lv_indev_t* input = lv_indev_get_next(nullptr); input; input = lv_indev_get_next(input)) {
    if (lv_indev_get_type(input) == LV_INDEV_TYPE_POINTER && lv_indev_get_state(input) == LV_INDEV_STATE_PRESSED) {
      return true;
    }
  }
  return false;
}

void build(Tab tab, bool hidden = false);
void teardown();

// ---------------------------------------------------------------------------
// Touches
// ---------------------------------------------------------------------------

void on_outside(lv_event_t*) { close(); }

void on_brightness(lv_obj_t*, int32_t value, bool final) {
  g_state.kept_brightness = value;
  set_percent(g_state.brightness_value, value);
  settings_model::brightness_changed(value, final);
}

void on_volume(lv_obj_t*, int32_t value, bool final) {
  g_state.kept_volume = value;
  set_percent(g_state.volume_value, value);
  settings_model::volume_changed(value, final);
}

void on_sleep(lv_event_t*) {
  // The sleep stops the drawing at once: the screen without the card goes
  // out first, else the card's last picture is what the wake shows (b698
  // HW: the card seemed to stay open).
  lv_display_t* display = g_state.catcher ? lv_obj_get_display(g_state.catcher) : nullptr;
  close();
  if (display) lv_refr_now(display);
  powerManager.enterDisplaySleep();
}

void on_settings(lv_event_t*) {
  close();
  uiManager.requestSettingsAccess();
}

// A Settings PIN: the gear shows the lock like the Settings tile
// (icon_lock_mark.h), its rim in the card's color, under a finger the
// pressed fill's.
void gear_lock_event(lv_event_t* event) {
  lv_obj_t* icon = static_cast<lv_obj_t*>(lv_event_get_current_target(event));
  if (lv_event_get_code(event) == LV_EVENT_REFR_EXT_DRAW_SIZE) {
    icon_lock_mark::ext_draw_size(event, icon);
    return;
  }
  if (lv_event_get_code(event) != LV_EVENT_DRAW_POST) return;
  icon_lock_mark::draw(lv_event_get_layer(event), icon,
                       icon_lock_mark::behind(lv_obj_get_parent(icon), lv_color_hex(card_color())));
}

void on_tab(lv_event_t* event) {
  open(static_cast<Tab>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event))));
}

TimerRow* row_of(lv_event_t* event) {
  const uintptr_t index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
  if (index < g_state.row_count && g_state.rows[index].id[0]) return &g_state.rows[index];
  // A finger's tap, never a stream: say why nothing went out.
  Serial.printf("[Status] Timer button without a timer: row %u of %u\n", static_cast<unsigned>(index),
                static_cast<unsigned>(g_state.row_count));
  return nullptr;
}

void on_row_pause(lv_event_t* event) {
  if (const TimerRow* row = row_of(event)) voice_timers::requestAction(row->active ? "pause" : "resume", row->id);
}

void on_row_add(lv_event_t* event) {
  if (const TimerRow* row = row_of(event)) voice_timers::requestAdd(row->id, 60);
}

void on_row_cancel(lv_event_t* event) {
  if (const TimerRow* row = row_of(event)) voice_timers::requestAction("cancel", row->id);
}

// The X of a message's row: gone here at once, and Home Assistant hears it.
void list_changed();

// After the event that asked for it: a row cannot go inside its own click.
void on_list_changed(void*) { list_changed(); }

void on_message_dismiss(lv_event_t* event) {
  const uintptr_t index = reinterpret_cast<uintptr_t>(lv_event_get_user_data(event));
  if (index < g_state.message_count && g_state.messages[index].id[0]) {
    panel_messages::dismiss(g_state.messages[index].id);
    // At once, not at the next tick (user 2026-12-09: it went late).
    lv_async_call(on_list_changed, nullptr);
  }
}

// A started timer shows on the Status tab once the Bridge lists it.
void start_timer(uint32_t seconds) {
  if (!seconds) return;
  if (seconds > voice_timer::kMaxSeconds) seconds = voice_timer::kMaxSeconds;
  if (voice_timers::requestStart(seconds)) open(Tab::Status);
}

void on_preset(lv_event_t* event) {
  start_timer(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event))) * 60u);
}

void on_start(lv_event_t*) {
  start_timer(length_seconds());
}

// A field of the length is the Date/Time popup's clock roller
// (value_control.cpp): one number in sight, it follows the finger, runs on
// and locks in, and goes round past its last one (user 2026-12-08, mockup
// build/design-mockups/notifications/interactive-wheel.html).
void on_field(lv_event_t* event) {
  const int index = static_cast<int>(reinterpret_cast<intptr_t>(lv_event_get_user_data(event)));
  lv_obj_t* roller = static_cast<lv_obj_t*>(lv_event_get_current_target(event));
  const int value = static_cast<int>(lv_roller_get_selected(roller));
  if (index >= 0 && index < kFieldCount && value >= 0 && value < kFieldLimit[index]) g_length[index] = value;
}

lv_obj_t* length_roller(lv_obj_t* parent, int index, const lv_font_t* font, int width) {
  lv_obj_t* roller = lv_roller_create(parent);
  lv_obj_remove_style_all(roller);
  lv_obj_set_style_bg_opa(roller, LV_OPA_TRANSP, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(roller, LV_OPA_TRANSP, LV_PART_SELECTED);
  lv_obj_set_style_text_font(roller, font, LV_PART_MAIN);
  lv_obj_set_style_text_font(roller, font, LV_PART_SELECTED);
  lv_obj_set_style_text_color(roller, lv_color_hex(ui_theme::text()), LV_PART_MAIN);
  lv_obj_set_style_text_color(roller, lv_color_hex(ui_theme::text()), LV_PART_SELECTED);
  lv_obj_set_style_text_align(roller, LV_TEXT_ALIGN_CENTER, LV_PART_MAIN);
  // The font's leading is large: a smaller pitch brings the next number in
  // promptly while only one rests in sight.
  lv_obj_set_style_text_line_space(roller, s(-8), LV_PART_MAIN);
  lv_obj_set_style_anim_duration(roller, 120, 0);
  // Its drag is its own: no page swipe, no pull from the head.
  lv_obj_remove_flag(roller, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_SCROLL_CHAIN));
  char options[kFieldLimit[1] * 3 + 1];
  size_t used = 0;
  for (int value = 0; value < kFieldLimit[index]; ++value) {
    used += static_cast<size_t>(snprintf(options + used, sizeof(options) - used, value ? "\n%02d" : "%02d", value));
  }
  lv_roller_set_options(roller, options, LV_ROLLER_MODE_INFINITE);
  lv_roller_set_visible_row_count(roller, 1);
  lv_obj_set_size(roller, width, lv_font_get_line_height(font));
  lv_roller_set_selected(roller, static_cast<uint32_t>(g_length[index]), LV_ANIM_OFF);
  lv_obj_add_event_cb(roller, on_field, LV_EVENT_VALUE_CHANGED,
                      reinterpret_cast<void*>(static_cast<intptr_t>(index)));
  return roller;
}

// ---------------------------------------------------------------------------
// Parts
// ---------------------------------------------------------------------------

// The card's head: its circle and name on the left; on the right the head's
// time, exactly where the head under it has it, and on the Status tab a
// running timer's pill before the time.
uint8_t live_rows();
void on_camera_end(lv_event_t*);

void build_head(lv_obj_t* card, const Places& p, Tab tab) {
  const home_bar::Geometry head = home_bar::geometry();
  const settings_style::Colors c = colors();
  // The Timer tab's circle in the timer family, like a timer's row (user
  // 2026-12-10, mockup build/design-mockups/timer/index.html).
  const settings_style::Tone tone =
      settings_style::tone(c.card, tab == Tab::Timer ? timer_ui::kAmber : settings_style::kGearColor);
  const int mid = p.band / 2;

  lv_obj_t* circle = plain(card);
  lv_obj_set_pos(circle, p.frame, p.frame);
  lv_obj_set_size(circle, head.disc, head.disc);
  lv_obj_set_style_radius(circle, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(circle, lv_color_hex(tone.disc), 0);
  lv_obj_set_style_bg_opa(circle, LV_OPA_COVER, 0);
  lv_obj_center(icon_label(circle, tab == Tab::Timer ? "timer-outline" : "tune-variant", tone.icon));

  int right = p.card_w - p.frame;
  if (grid_layout::head_bar()) {
    const DeviceConfig& config = configManager.getConfig();
    const int time_left = home_bar::time_x() - p.card_x;
    if (config.head_clock) home_bar::create_time(card, time_left, mid);
    right = config.head_clock ? time_left - head.disc / 5 : time_left + head.time_w;
    // The head's right side under the card opened it; the same place closes
    // it again (user 2026-12-07): one touch area over the time and what
    // stands before it, as high as the X's box. It shows no press: the
    // card closes under the finger (user 2026-12-08).
    {
      const int area_right = p.card_w;
      int area_left = right - p.frame;
      if (area_right - area_left < head.close) area_left = area_right - head.close;
      lv_obj_t* area = plain(card);
      lv_obj_set_pos(area, area_left, mid - head.close / 2);
      lv_obj_set_size(area, area_right - area_left, head.close);
      lv_obj_add_flag(area, LV_OBJ_FLAG_CLICKABLE);
      lv_obj_add_event_cb(area, on_outside, LV_EVENT_CLICKED, nullptr);
    }
    right -= head.disc / 5;
  }

  // What records now, before the time (user 2026-12-09: as rows they took
  // the list's first places all the time): the icon in the head dot's color,
  // a circle only under a finger like the card's other buttons, in the head
  // dots' order (camera, then microphone; user 2026-12-10). The microphone's
  // leads to Settings, the camera's ends its stream.
  if (tab == Tab::Status) {
    const uint8_t live = live_rows();
    const int size = s(60);
    const auto mark = [&](uint32_t color, const char* icon, lv_event_cb_t on_click) {
      const settings_style::Tone live_tone = settings_style::tone(c.card, color);
      lv_obj_t* disc = press_area(card, size, size, live_tone.control, on_click, nullptr);
      lv_obj_set_pos(disc, right - size, mid - size / 2);
      lv_obj_center(icon_label(disc, icon, color));
      right -= size;
    };
    // Placed from the time leftwards: the microphone next to it.
    if (live & 1) mark(home_bar::kMicDot, "microphone", on_settings);
    if (live & 2) mark(home_bar::kCameraDot, "webcam", on_camera_end);
  }

  const int title_x = p.frame + head.disc + popup_layout::kHeaderIconDiscGap;
  const lv_font_t* font = home_bar::head_font();
  lv_obj_t* title = text_label(card, font, ui_theme::text(), tab == Tab::Timer ? tr().timers_title : tr().status_title);
  lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
  lv_obj_set_size(title, right > title_x ? right - title_x : 1, lv_font_get_line_height(font));
  lv_obj_set_pos(title, title_x, mid - lv_font_get_line_height(font) / 2);

  hairline(card, s(8), p.band, p.card_w - 2 * s(8));
}

// How far the slider rows' icons and the list's rows stand in from the
// body's margin (user 2026-12-09: the icon as far from its slider as the
// value is, the rows' circles under the icons, the rows as far in on the
// right).
int row_inset() { return s(4); }

// A slider row: the grey icon, the Settings' slider, the value.
lv_obj_t* slider_row(lv_obj_t* card, const Places& p, int y, const char* icon_name, int32_t min, int32_t max,
                     int32_t value, settings_parts::SliderCallback on_change, lv_obj_t** value_out) {
  const settings_style::Colors c = colors();
  const settings_style::Tone tone = settings_style::tone(c.card, settings_style::kDisplayColor);
  const int row_h = s(72);
  const int side = p.pad + s(10);
  // The light theme's icon grey, opaque; the dark theme's 60 % white.
  lv_obj_t* icon = icon_label(card, icon_name, ui_theme::light() ? ui_theme::icon() : ui_theme::text());
  if (!ui_theme::light()) lv_obj_set_style_text_opa(icon, 153, 0);
  lv_obj_update_layout(icon);
  const int icon_w = settings_parts::icon_width();
  lv_obj_set_pos(icon, side + row_inset(), y + (row_h - lv_obj_get_height(icon)) / 2);

  const lv_font_t* font = popup_layout::font24();
  const int value_w = s(76);
  lv_obj_t* label = text_label(card, font, ui_theme::text(), "");
  lv_label_set_long_mode(label, LV_LABEL_LONG_CLIP);
  lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_RIGHT, 0);
  lv_obj_set_size(label, value_w, lv_font_get_line_height(font));
  lv_obj_set_pos(label, p.card_w - side - value_w, y + (row_h - lv_font_get_line_height(font)) / 2);
  *value_out = label;

  const int slider_x = side + icon_w + s(20);
  const int slider_w = p.card_w - side - value_w - s(12) - slider_x;
  lv_obj_t* slider = settings_parts::slider(card, slider_w, min, max, value, settings_style::kDisplayColor,
                                            tone.control, c.card, on_change);
  if (slider) lv_obj_set_pos(slider, slider_x, y + (row_h - settings_style::kSliderHeight) / 2);
  set_percent(label, value);
  return slider;
}

// A timer's row in `list`: its amber circle, its name over the time left,
// then pause, +1 min and cancel.
void timer_row(lv_obj_t* list, int width, const Timer& timer, uint32_t left_s, bool with_pause) {
  if (g_state.row_count >= voice_timer::kMaxTimers) return;
  const uintptr_t index = g_state.row_count;
  TimerRow& row = g_state.rows[g_state.row_count++];
  memcpy(row.id, timer.id, sizeof(row.id));
  row.active = timer.active;
  void* data = reinterpret_cast<void*>(index);

  const settings_style::Colors c = pill_colors();
  const settings_style::Tone tone = settings_style::tone(c.card, timer_ui::kAmber);
  // As tall as the head's pill (user 2026-12-16: only the 1280x800 panels
  // matched the fixed 68).
  const int height = head_stack::row_px();
  const int inset = s(4);
  const int button = height - 2 * inset;
  lv_obj_t* box = plain(list);
  lv_obj_set_size(box, width, height);
  pill_surface(box, settings_style::from_icon_card(c.card, timer_ui::kAmber));

  lv_obj_t* disc = plain(box);
  lv_obj_set_size(disc, button, button);
  lv_obj_set_pos(disc, inset, inset);
  lv_obj_set_style_radius(disc, pill_inner_radius(inset), 0);
  lv_obj_set_style_bg_color(disc, lv_color_hex(tone.disc), 0);
  lv_obj_set_style_bg_opa(disc, LV_OPA_COVER, 0);
  lv_obj_center(icon_label(disc, "timer-outline", tone.icon));

  const lv_font_t* font = popup_layout::font20();
  const int line = lv_font_get_line_height(font);
  int right = width - inset;
  lv_obj_t* cancel = press_area(box, button, button, tone.control, on_row_cancel, data);
  lv_obj_set_pos(cancel, right - button, inset);
  lv_obj_set_style_radius(cancel, pill_inner_radius(inset), 0);
  lv_obj_center(icon_label(cancel, "close", ui_theme::text()));
  right -= button;
  const int add_w = settings_parts::text_width(font, tr().timer_add_minute) + 2 * s(18);
  lv_obj_t* add = press_area(box, add_w, button, tone.control, on_row_add, data);
  lv_obj_set_pos(add, right - add_w, inset);
  lv_obj_center(text_label(add, font, ui_theme::text(), tr().timer_add_minute));
  right -= add_w;
  if (with_pause) {
    lv_obj_t* pause = press_area(box, button, button, tone.control, on_row_pause, data);
    lv_obj_set_pos(pause, right - button, inset);
    lv_obj_center(icon_label(pause, timer.active ? "pause" : "play", ui_theme::text()));
    right -= button;
  }

  const int text_x = inset + button + s(12);
  const int text_w = right - s(8) - text_x;
  char name[voice_timer::kMaxNameBytes + 32];
  timer_ui::timer_label(timer, name, sizeof(name));
  lv_obj_t* name_label = text_label(box, font, ui_theme::text(), "");
  lv_label_set_long_mode(name_label, LV_LABEL_LONG_DOT);
  lv_obj_set_size(name_label, text_w > 1 ? text_w : 1, line);
  lv_obj_set_pos(name_label, text_x, height / 2 - line);
  if (timer.active) lv_label_set_text(name_label, name);
  else lv_label_set_text_fmt(name_label, tr().timer_paused_name, name);
  char clock[12];
  voice_timer::formatClock(left_s, clock, sizeof(clock));
  row.left = text_label(box, tabular_digits::font(font), ui_theme::text(), clock);
  lv_obj_set_pos(row.left, text_x, height / 2);
}

// What records now: bit 0 the microphone, bit 1 the built-in camera.
uint8_t live_rows() {
  return (speaker::micListening() ? 1 : 0) | (local_camera::indicatorActive() ? 2 : 0);
}

void on_camera_end(lv_event_t*) { local_camera::endStream(); }

void message_age(const panel_message::Message& message, char* out, size_t size) {
  panel_message::formatAge(message.age_s, tr().message_age_now, tr().message_age_minutes, tr().message_age_hours,
                           tr().message_age_days, out, size);
}

// A message's row in `list`: its circle in its own color (the bell without
// an icon, the row's grey without a color), its text over its age, and the X
// that dismisses it.
void message_row(lv_obj_t* list, int width, const panel_message::Message& message) {
  if (g_state.message_count >= panel_message::kMaxMessages) return;
  const uintptr_t index = g_state.message_count;
  MessageRow& row = g_state.messages[g_state.message_count++];
  memcpy(row.id, message.id, sizeof(row.id));

  // A message without Fill takes the status card's own group color, a step
  // lighter than the card (user 2026-12-09: the tile's card was darker than
  // the status card and looked wrong on it).
  const settings_style::Colors c = colors();
  const settings_style::Tone tone = settings_style::tone(c.card, message.color);
  // As tall as the head's pill (user 2026-12-16: only the 1280x800 panels
  // matched the fixed 68).
  const int height = head_stack::row_px();
  const int inset = s(4);
  const int button = height - 2 * inset;
  lv_obj_t* box = plain(list);
  lv_obj_set_size(box, width, height);
  // Filled like the timer's row.
  const bool filled = message.fill && message.has_color;
  pill_surface(box, filled ? settings_style::from_icon_card(c.card, message.color) : c.group);

  lv_obj_t* disc = plain(box);
  lv_obj_set_size(disc, button, button);
  lv_obj_set_pos(disc, inset, inset);
  lv_obj_set_style_radius(disc, pill_inner_radius(inset), 0);
  lv_obj_set_style_bg_color(disc, lv_color_hex(message.has_color ? tone.disc : c.button), 0);
  lv_obj_set_style_bg_opa(disc, LV_OPA_COVER, 0);
  // An icon this panel does not know: the bell.
  const char* icon = message.icon[0] && getMdiChar(message.icon).length() ? message.icon : "bell";
  lv_obj_center(icon_label(disc, icon, message.has_color ? tone.icon : ui_theme::text()));

  lv_obj_t* dismiss = press_area(box, button, button, filled ? tone.control : c.button, on_message_dismiss,
                                 reinterpret_cast<void*>(index));
  lv_obj_set_pos(dismiss, width - inset - button, inset);
  lv_obj_set_style_radius(dismiss, pill_inner_radius(inset), 0);
  lv_obj_center(icon_label(dismiss, "close", ui_theme::text()));

  const lv_font_t* font = popup_layout::font20();
  const int line = lv_font_get_line_height(font);
  const int text_x = inset + button + s(12);
  const int text_w = width - inset - button - s(8) - text_x;
  lv_obj_t* text = text_label(box, font, ui_theme::text(), message.text);
  ui_text_scroll::apply_paced(text, message.text, font, text_w > 1 ? text_w : 1);
  lv_obj_set_size(text, text_w > 1 ? text_w : 1, line);
  lv_obj_set_pos(text, text_x, height / 2 - line);
  char age[32];
  message_age(message, age, sizeof(age));
  row.age = text_label(box, font, ui_theme::text_soft(), age);
  lv_label_set_long_mode(row.age, LV_LABEL_LONG_CLIP);
  lv_obj_set_size(row.age, text_w > 1 ? text_w : 1, line);
  lv_obj_set_pos(row.age, text_x, height / 2);
}

// The list's scrollbar: the Media popup's library list's (media_popup.cpp),
// thin and round, in the margin right of the rows.
int list_bar_width() { return s(5); }
int list_bar_gap() { return s(5); }

// A column of rows that scrolls in itself, cut hard at its end (user
// 2026-12-07: no fade, no rounding). It scrolls like the Media popup's
// library list (user 2026-12-09): a thin scrollbar while it is longer than
// its box, past its ends like a rubber band, with momentum. `w` is the rows'
// width; the scrollbar stands right of them.
lv_obj_t* row_list(lv_obj_t* card, int x, int y, int w, int h) {
  lv_obj_t* list = plain(card);
  lv_obj_set_pos(list, x, y);
  lv_obj_set_size(list, w + list_bar_gap() + list_bar_width(), h);
  lv_obj_set_style_width(list, list_bar_width(), LV_PART_SCROLLBAR);
  lv_obj_set_style_pad_right(list, 0, LV_PART_SCROLLBAR);
  lv_obj_set_style_radius(list, LV_RADIUS_CIRCLE, LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_color(list, lv_color_hex(ui_theme::text()), LV_PART_SCROLLBAR);
  lv_obj_set_style_bg_opa(list, LV_OPA_50, LV_PART_SCROLLBAR);
  // Clickable: LVGL finds only clickable objects under a finger, and a
  // message's row is none, so a drag on it reached the card behind and the
  // list never scrolled (user 2026-12-09).
  lv_obj_add_flag(list, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  lv_obj_set_scroll_dir(list, LV_DIR_VER);
  lv_obj_set_scrollbar_mode(list, LV_SCROLLBAR_MODE_AUTO);
  lv_obj_remove_flag(list, LV_OBJ_FLAG_SCROLL_CHAIN);
  lv_obj_add_flag(list, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLL_ELASTIC | LV_OBJ_FLAG_SCROLL_MOMENTUM));
  lv_obj_set_flex_flow(list, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_row(list, s(12), 0);
  return list;
}

// The list's rows again, in place (user 2026-12-09: a dismissed message went
// late, with the whole card built again, and every new list threw the scroll
// back to the top): the card stays, the list keeps its scroll position.
void fill_list() {
  lv_obj_t* list = g_state.list;
  if (!list) return;
  const int32_t scrolled = lv_obj_get_scroll_y(list);
  lv_obj_clean(list);
  if (g_state.empty) lv_obj_delete(g_state.empty);
  g_state.empty = nullptr;
  for (TimerRow& row : g_state.rows) row = TimerRow{};
  g_state.row_count = 0;
  for (MessageRow& row : g_state.messages) row = MessageRow{};
  g_state.message_count = 0;
  g_state.generation = voice_timers::generation();
  g_state.message_generation = panel_messages::generation();
  const bool timers = voice_timers::supported();
  Timer next;
  uint32_t next_left = 0;
  g_state.hours = timers && voice_timers::nextTimer(&next, &next_left) && next_left >= 3600;
  const int list_w = g_state.list_w;
  status_order::Item items[status_order::kMaxItems];
  const uint8_t count = status_order::collect(items, status_order::kMaxItems, true, timers);
  for (uint8_t i = 0; i < count; ++i) {
    if (items[i].timer) {
      Timer timer;
      uint32_t left = 0;
      const uint8_t before = g_state.row_count;
      if (voice_timers::timerAt(items[i].index, &timer, &left)) timer_row(list, list_w, timer, left, true);
      if (g_state.row_count > before) g_state.rows[before].source = items[i].index;
    } else {
      panel_message::Message message;
      const uint8_t before = g_state.message_count;
      if (panel_messages::at(items[i].index, &message)) message_row(list, list_w, message);
      if (g_state.message_count > before) g_state.messages[before].source = items[i].index;
    }
  }
  if (!g_state.row_count && !g_state.message_count) {
    const lv_font_t* font = popup_layout::font20();
    lv_obj_t* empty = text_label(lv_obj_get_parent(list), font, ui_theme::text(), tr().status_empty);
    lv_obj_set_style_text_align(empty, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(empty, list_w);
    lv_obj_set_pos(empty, g_state.list_x, g_state.list_y + s(70));
    g_state.empty = empty;
  }
  // Where it stood, as far as the rows still reach.
  lv_obj_scroll_to_y(list, 0, LV_ANIM_OFF);
  lv_obj_update_layout(list);
  const int32_t reach = lv_obj_get_scroll_bottom(list);
  if (scrolled > 0 && reach > 0) lv_obj_scroll_to_y(list, scrolled < reach ? scrolled : reach, LV_ANIM_OFF);
}

// The timers or the messages changed: on the Status tab only the list's
// rows, else the card.
void list_changed() {
  if (!g_state.card) return;
  if (g_state.tab == Tab::Status && g_state.list && live_rows() == g_state.live) fill_list();
  else build(g_state.tab);
}

void build_status(lv_obj_t* card, const Places& p) {
  int y = p.body_y;
  const settings_model::DisplayValues display = settings_model::display_values();
  slider_row(card, p, y, "brightness-6", display.brightness_min, display.brightness_max, display.brightness,
             on_brightness, &g_state.brightness_value);
  y += s(72);
  // One line only, under the head: two more of other lengths between and
  // under the sliders looked odd (user 2026-12-08).
  if (p.volume) {
    slider_row(card, p, y, "volume-high", 0, 100, settings_model::sound_values().volume, on_volume,
               &g_state.volume_value);
    y += s(72);
  }
  y += s(13);

  // What goes on: timers and messages in the one order of status_order.h,
  // the newest first; from the fourth row on the list scrolls. What records
  // stands in the head (live_marks()).
  const int list_x = p.pad + row_inset();
  const int list_w = p.card_w - 2 * list_x;
  // Without the volume slider the list reaches one slider row further.
  lv_obj_t* list = row_list(card, list_x, y, list_w, s(264) + (p.volume ? 0 : s(72)));
  g_state.list = list;
  g_state.list_x = list_x;
  g_state.list_y = y;
  g_state.list_w = list_w;
  fill_list();
}

void build_timer(lv_obj_t* card, const Places& p) {
  const settings_style::Colors c = colors();
  // In the timers' colors (user 2026-12-10, mockup
  // build/design-mockups/timer/index.html): the length and the presets on a
  // timer row's surface with its frame line, Start filled in the amber.
  const uint32_t surface = settings_style::from_icon_card(c.card, timer_ui::kAmber);
  const uint32_t surface_pressed = settings_style::from_icon_card(c.card, timer_ui::kAmber, true);
  // Only a new timer's length and the presets; the running ones are on the
  // Status tab.
  load_length();
  int y = p.band + s(64);

  // The length to set and its start.
  const int box_h = s(102);
  const int field_w = s(92);
  const lv_font_t* small = popup_layout::font20();
  const lv_font_t* big = tabular_digits::font(popup_layout::font40());
  const lv_font_t* colon_font = popup_layout::font28();
  const int colon_w = settings_parts::text_width(colon_font, ":");
  const int box_w = 2 * s(12) + kFieldCount * field_w + (kFieldCount - 1) * colon_w;
  const int start = s(92);
  const int set_x = (p.card_w - (box_w + s(24) + start)) / 2;
  lv_obj_t* box = plain(card);
  lv_obj_set_pos(box, set_x, y);
  lv_obj_set_size(box, box_w, box_h);
  lv_obj_set_style_radius(box, s(28), 0);
  lv_obj_set_style_bg_color(box, lv_color_hex(surface), 0);
  lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
  ui_surface_style::apply_global_tile_border(box);
  const char* const units[kFieldCount] = {tr().timer_field_hours, tr().timer_field_minutes, tr().timer_field_seconds};
  const int small_line = lv_font_get_line_height(small);
  const int big_line = lv_font_get_line_height(big);
  const int top = (box_h - small_line - big_line) / 2;
  for (int i = 0; i < kFieldCount; ++i) {
    const int x = s(12) + i * (field_w + colon_w);
    lv_obj_t* field = plain(box);
    lv_obj_set_pos(field, x, 0);
    lv_obj_set_size(field, field_w, box_h);
    lv_obj_t* unit = text_label(field, small, ui_theme::text_soft(), units[i]);
    lv_obj_set_style_text_align(unit, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_width(unit, field_w);
    lv_obj_set_pos(unit, 0, top);
    // The roller takes the touch on the whole field, the unit over it too.
    lv_obj_t* roller = length_roller(field, i, big, field_w);
    lv_obj_set_pos(roller, 0, top + small_line);
    lv_obj_set_ext_click_area(roller, top + small_line);
    if (i + 1 < kFieldCount) {
      lv_obj_t* colon = text_label(box, colon_font, ui_theme::text(), ":");
      lv_obj_set_pos(colon, x + field_w, top + small_line + (big_line - lv_font_get_line_height(colon_font)) / 2);
    }
  }
  // Start: the one filled control, in the amber with the surface's color on
  // it (the alert card's Stop).
  lv_obj_t* go = plain(card);
  lv_obj_set_pos(go, set_x + box_w + s(24), y + (box_h - start) / 2);
  lv_obj_set_size(go, start, start);
  lv_obj_set_style_radius(go, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(go, lv_color_hex(timer_ui::kAmber), 0);
  lv_obj_set_style_bg_opa(go, LV_OPA_COVER, 0);
  lv_obj_set_style_bg_opa(go, LV_OPA_80, LV_STATE_PRESSED);
  lv_obj_add_flag(go, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK));
  lv_obj_add_event_cb(go, on_start, LV_EVENT_CLICKED, nullptr);
  lv_obj_center(icon_label(go, "play", surface));
  y += box_h + s(56);

  // The presets as pills like half tiles, 28 px in from the card's edges
  // (user 2026-12-10: they sat too close to the edge), 16 apart.
  const int edge = s(28);
  const int gap = s(16);
  const int row_gap = s(12);
  const int pill_h = s(68);
  const int pill_w = (p.card_w - 2 * edge - (kPresetColumns - 1) * gap) / kPresetColumns;
  int index = 0;
  for (const uint32_t minutes : kPresetMinutes) {
    lv_obj_t* pill = press_area(card, pill_w, pill_h, surface_pressed, on_preset,
                                reinterpret_cast<void*>(static_cast<uintptr_t>(minutes)));
    lv_obj_set_style_bg_color(pill, lv_color_hex(surface), 0);
    lv_obj_set_style_bg_opa(pill, LV_OPA_COVER, 0);
    ui_surface_style::apply_global_tile_border(pill);
    lv_obj_set_pos(pill, edge + (index % kPresetColumns) * (pill_w + gap),
                   y + (index / kPresetColumns) * (pill_h + row_gap));
    lv_obj_t* label = text_label(pill, small, ui_theme::text(), "");
    lv_label_set_text_fmt(label, tr().timer_minutes, static_cast<int>(minutes));
    lv_obj_center(label);
    ++index;
  }
}

// Along the bottom: sleep on the left, the tabs in the middle (speaker
// boards), Settings on the right.
void build_bottom(lv_obj_t* card, const Places& p, Tab tab) {
  const settings_style::Colors c = colors();
  const int side = s(78);
  const int side_y = p.card_h - s(14) - side;
  lv_obj_t* sleep = press_area(card, side, side, c.group, on_sleep, nullptr);
  lv_obj_set_pos(sleep, s(9), side_y);
  lv_obj_center(icon_label(sleep, "moon-waning-crescent", ui_theme::text()));
  lv_obj_t* cog = press_area(card, side, side, c.group, on_settings, nullptr);
  lv_obj_set_pos(cog, p.card_w - s(9) - side, side_y);
  lv_obj_t* gear = icon_label(cog, "cog", ui_theme::text());
  lv_obj_center(gear);
  if (configManager.getConfig().settings_pin_enabled) {
    lv_obj_add_event_cb(gear, gear_lock_event, LV_EVENT_DRAW_POST, nullptr);
    lv_obj_add_event_cb(gear, gear_lock_event, LV_EVENT_REFR_EXT_DRAW_SIZE, nullptr);
    lv_obj_refresh_ext_draw_size(gear);
  }
  if (!p.timers) return;

  const int inset = s(4);
  const int tab_w = s(104);
  const int tab_h = s(60);
  lv_obj_t* nav = plain(card);
  lv_obj_set_size(nav, 2 * tab_w + 2 * inset, tab_h + 2 * inset);
  lv_obj_set_pos(nav, (p.card_w - (2 * tab_w + 2 * inset)) / 2, p.nav_y);
  lv_obj_set_style_radius(nav, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(nav, lv_color_hex(c.group), 0);
  lv_obj_set_style_bg_opa(nav, LV_OPA_COVER, 0);
  const Tab tabs[] = {Tab::Status, Tab::Timer};
  const char* const icons[] = {"tune-variant", "timer-outline"};
  for (int i = 0; i < 2; ++i) {
    const bool on = tabs[i] == tab;
    lv_obj_t* button = press_area(nav, tab_w, tab_h, c.button, on_tab,
                                  reinterpret_cast<void*>(static_cast<uintptr_t>(tabs[i])));
    lv_obj_set_pos(button, inset + i * tab_w, inset);
    if (on) {
      // The shown tab: the text color with the card's on it.
      lv_obj_set_style_bg_color(button, lv_color_hex(ui_theme::text()), 0);
      lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
      lv_obj_set_style_bg_color(button, lv_color_hex(ui_theme::text()), LV_STATE_PRESSED);
    }
    lv_obj_center(icon_label(button, icons[i], on ? c.card : ui_theme::text()));
  }
}

// The countdowns and the messages' ages every tick; a changed timer or
// message list builds the card again once no finger is down.
void refresh() {
  if (live_rows() != g_state.live) {
    if (!finger_down()) build(g_state.tab);
    return;
  }
  if (panel_messages::generation() != g_state.message_generation) {
    if (!finger_down()) list_changed();
    return;
  }
  for (uint8_t i = 0; i < g_state.message_count; ++i) {
    panel_message::Message message;
    if (!g_state.messages[i].age || !panel_messages::at(g_state.messages[i].source, &message)) continue;
    char age[32];
    message_age(message, age, sizeof(age));
    if (strcmp(lv_label_get_text(g_state.messages[i].age), age) != 0) lv_label_set_text(g_state.messages[i].age, age);
  }
  if (!voice_timers::supported()) return;
  Timer next;
  uint32_t next_left = 0;
  const bool hours = voice_timers::nextTimer(&next, &next_left) && next_left >= 3600;
  if (voice_timers::generation() != g_state.generation || hours != g_state.hours) {
    if (!finger_down()) list_changed();
    return;
  }
  for (uint8_t i = 0; i < g_state.row_count; ++i) {
    const TimerRow& row = g_state.rows[i];
    Timer timer;
    uint32_t left = 0;
    const bool found = voice_timers::timerAt(row.source, &timer, &left);
    if (!found || !row.left) continue;
    char clock[12];
    voice_timer::formatClock(left, clock, sizeof(clock));
    if (strcmp(lv_label_get_text(row.left), clock) != 0) lv_label_set_text(row.left, clock);
  }
}

void on_tick(lv_timer_t*) {
  if (lv_display_get_inactive_time(nullptr) >= kIdleCloseMs) {
    close();
    return;
  }
  refresh();
}

// The card goes; its area is redrawn, the catcher goes without marking the
// rest of the screen.
void teardown() {
  if (g_state.catcher) {
    card_cover::gone(g_state.card);
    if (g_state.card) lv_obj_invalidate(g_state.card);
    lv_display_t* display = lv_obj_get_display(g_state.catcher);
    if (display) lv_display_enable_invalidation(display, false);
    lv_obj_delete(g_state.catcher);
    if (display) lv_display_enable_invalidation(display, true);
  }
  g_state.catcher = nullptr;
  g_state.card = nullptr;
  g_state.list = nullptr;
  g_state.empty = nullptr;
  g_state.shown = false;
  g_state.brightness_value = nullptr;
  g_state.volume_value = nullptr;
  for (TimerRow& row : g_state.rows) row = TimerRow{};
  g_state.row_count = 0;
  for (MessageRow& row : g_state.messages) row = MessageRow{};
  g_state.message_count = 0;
  // The Timer tab went (closed, changed to Status, sleep): its length stays.
  save_length();
}

// The brightness and the volume the sliders start at.
int brightness_now() { return settings_model::display_values().brightness; }
int volume_now(const Places& p) { return p.volume ? settings_model::sound_values().volume : 0; }

// True while the kept card still shows what an opening would build.
bool kept_fresh() {
  if (!g_state.catcher || g_state.tab != Tab::Status) return false;
  const Places p = places();
  Timer next;
  uint32_t next_left = 0;
  const bool hours = p.timers && voice_timers::nextTimer(&next, &next_left) && next_left >= 3600;
  return g_state.generation == voice_timers::generation() &&
         g_state.message_generation == panel_messages::generation() && g_state.live == live_rows() &&
         g_state.hours == hours && g_state.kept_card == card_color() &&
         g_state.kept_text == ui_theme::text() && g_state.kept_strings == &tr() &&
         g_state.kept_brightness == brightness_now() && g_state.kept_volume == volume_now(p) &&
         g_state.kept_pin == configManager.getConfig().settings_pin_enabled &&
         g_state.kept_place[0] == p.card_x && g_state.kept_place[1] == p.card_y &&
         g_state.kept_place[2] == p.card_w && g_state.kept_place[3] == p.card_h;
}

void build(Tab tab, bool hidden) {
  teardown();
  const Places p = places();
  if (tab == Tab::Timer && !p.timers) tab = Tab::Status;
  g_state.tab = tab;
  g_state.generation = voice_timers::generation();
  g_state.message_generation = panel_messages::generation();
  g_state.live = live_rows();
  Timer next;
  uint32_t next_left = 0;
  g_state.hours = p.timers && voice_timers::nextTimer(&next, &next_left) && next_left >= 3600;
  g_state.kept_card = card_color();
  g_state.kept_text = ui_theme::text();
  g_state.kept_strings = &tr();
  g_state.kept_brightness = brightness_now();
  g_state.kept_volume = volume_now(p);
  g_state.kept_pin = configManager.getConfig().settings_pin_enabled;
  g_state.kept_place[0] = p.card_x;
  g_state.kept_place[1] = p.card_y;
  g_state.kept_place[2] = p.card_w;
  g_state.kept_place[3] = p.card_h;

  // Built without marking anything; the card marks its own area at the end.
  lv_display_t* display = lv_obj_get_display(lv_layer_top());
  if (display) lv_display_enable_invalidation(display, false);
  g_state.catcher = plain(lv_layer_top());
  lv_obj_set_size(g_state.catcher, grid_layout::screen_w(), grid_layout::screen_h());
  lv_obj_add_flag(g_state.catcher, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(g_state.catcher, on_outside, LV_EVENT_RELEASED, nullptr);

  // The popups' frame: their card color, hairline and shadow; its corner the
  // head circle's plus the frame around it, like the pages' overview.
  const home_bar::Geometry head = home_bar::geometry();
  lv_obj_t* card = plain(g_state.catcher);
  lv_obj_add_flag(card, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_set_pos(card, p.card_x, p.card_y);
  lv_obj_set_size(card, p.card_w, p.card_h);
  lv_obj_set_style_bg_color(card, lv_color_hex(card_color()), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, head.disc / 2 + p.frame, 0);
  home_bar::apply_head_card_frame(card);
  popup_layout::apply_card_shadow(card);
  g_state.card = card;

  build_head(card, p, tab);
  if (tab == Tab::Timer) build_timer(card, p);
  else build_status(card, p);
  build_bottom(card, p, tab);

  // Placed now, while nothing is marked (page_preview.cpp).
  lv_obj_update_layout(g_state.catcher);
  if (hidden) lv_obj_add_flag(g_state.catcher, LV_OBJ_FLAG_HIDDEN);
  if (display) lv_display_enable_invalidation(display, true);
  g_state.shown = !hidden;
  // Marked in pieces, the tiles under it left out (card_cover.h).
  if (!hidden) card_cover::shown(card);
}

// The kept card comes and goes like the built one: only its own area is
// drawn again, never the whole screen under the catcher.
void set_kept_shown(bool shown) {
  if (!g_state.catcher || g_state.shown == shown) return;
  if (!shown) {
    card_cover::gone(g_state.card);
    lv_obj_invalidate(g_state.card);
  }
  lv_display_t* display = lv_obj_get_display(g_state.catcher);
  if (display) lv_display_enable_invalidation(display, false);
  if (shown) {
    lv_obj_remove_flag(g_state.catcher, LV_OBJ_FLAG_HIDDEN);
    if (g_state.list) lv_obj_scroll_to_y(g_state.list, 0, LV_ANIM_OFF);
  } else {
    lv_obj_add_flag(g_state.catcher, LV_OBJ_FLAG_HIDDEN);
  }
  if (display) lv_display_enable_invalidation(display, true);
  g_state.shown = shown;
  if (shown) card_cover::shown(g_state.card);
}

// Once a second while the card is closed: a kept card that went stale (a
// timer, a message, a setting) is built again, hidden, but never under a
// finger or right after a touch.
constexpr uint32_t kKeepEveryMs = 1000;
constexpr uint32_t kKeepQuietMs = 2000;
void on_keep(lv_timer_t*) {
  if (g_state.shown || finger_down() || lv_display_get_inactive_time(nullptr) < kKeepQuietMs) return;
  if (!kept_fresh()) build(Tab::Status, true);
}

}  // namespace

bool is_open() { return g_state.catcher != nullptr && g_state.shown; }

bool timer_tab_open() { return is_open() && g_state.tab == Tab::Timer; }

bool contains(lv_obj_t* obj) {
  for (; obj && is_open(); obj = lv_obj_get_parent(obj)) {
    if (obj == g_state.catcher) return true;
  }
  return false;
}

void close() {
  if (!is_open()) return;
  const bool listed = g_state.tab == Tab::Status;
  if (g_state.tick) lv_timer_delete(g_state.tick);
  g_state.tick = nullptr;
  card_effect::closing(g_state.card, card_grow::From::TopRight);
  // The Status tab stays, hidden; the Timer tab goes.
  if (listed) set_kept_shown(false);
  else teardown();
  // Its messages were seen: their shake ends (head_stack.h).
  if (listed) head_stack::card_closed();
}

void open(Tab tab) {
  if (is_open() && g_state.tab == tab) return;
  const bool was_open = is_open();
  const bool kept = !was_open && tab == Tab::Status && kept_fresh();
  if (kept) {
    set_kept_shown(true);
    // Its countdowns and ages as they are now.
    refresh();
  } else {
    build(tab);
  }
  if (!g_state.tick) g_state.tick = lv_timer_create(on_tick, kTickMs, nullptr);
  if (!g_state.keeper) g_state.keeper = lv_timer_create(on_keep, kKeepEveryMs, nullptr);
  if (!was_open) {
    card_effect::opening(g_state.card, card_grow::From::TopRight);
    Serial.printf("[Status] Card opened on tab %u (%s)\n", static_cast<unsigned>(g_state.tab),
                  kept ? "kept" : "built");
  }
}

}  // namespace status_menu
