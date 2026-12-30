#include "src/ui/tabs/tiles/home_bar.h"

#include <Arduino.h>
#include <math.h>
#include <string.h>
#include <time.h>

#include "src/core/config/config_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/fonts/ui_fonts.h"
#include "src/tiles/config/grid_layout.h"
#include "src/tiles/config/tile_config.h"
#include "src/tiles/config/tile_layouts.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/types/clock/clock_format.h"
#include "src/ui/popups/popup_layout.h"
#include "src/ui/tabs/tiles/page_preview.h"
#include "src/ui/tabs/settings/settings_style.h"
#include "src/ui/ui_manager.h"
#include "src/ui/shared/place_head.h"
#include "src/ui/shared/ui_theme.h"
#include "src/ui/shared/tabular_digits.h"
#include "src/ui/shared/touch_rules.h"
#include "src/audio/speaker.h"
#include "src/ui/status/head_stack.h"
#include "src/ui/status/status_menu.h"
#include "src/video/local_camera/local_camera.h"

// grid_layout.h sizes the bar's grid with the head's frame; it must be the
// popups' (and the Settings head's).
static_assert(grid_layout::kHeadMargin == popup_layout::kCardMargin, "head bar margin");
static_assert(grid_layout::kHeadClose == popup_layout::kCloseButtonSize, "head bar X box");

namespace home_bar {
namespace {

// Its address marks the bar among a grid's children (lv_obj user data).
int g_marker = 0;
// And the page dots' row inside a bar, the left side that opens the pages'
// overview, and the right side that opens the status card.
int g_dots_marker = 0;
int g_nav_marker = 0;
int g_status_marker = 0;

// The time labels of every built bar (one per cached grid); the timer keeps
// them current, a deleted bar takes its label out.
constexpr size_t kMaxTimeLabels = 12;
lv_obj_t* g_time_labels[kMaxTimeLabels] = {};
lv_timer_t* g_time_timer = nullptr;
char g_time_text[8] = "";

void refresh_time(bool force) {
  char text[sizeof(g_time_text)];
  format_time(text, sizeof(text));
  if (!force && strcmp(text, g_time_text) == 0) return;
  memcpy(g_time_text, text, sizeof(g_time_text));
  for (lv_obj_t* label : g_time_labels) {
    if (label) lv_label_set_text(label, g_time_text);
  }
}

void time_tick(lv_timer_t*) { refresh_time(false); }

void forget_time_label(lv_event_t* event) {
  lv_obj_t* label = static_cast<lv_obj_t*>(lv_event_get_target(event));
  for (lv_obj_t*& slot : g_time_labels) {
    if (slot == label) slot = nullptr;
  }
}

void remember_time_label(lv_obj_t* label) {
  for (lv_obj_t*& slot : g_time_labels) {
    if (slot) continue;
    slot = label;
    lv_obj_add_event_cb(label, forget_time_label, LV_EVENT_DELETE, nullptr);
    return;
  }
  // More bars than slots: this one keeps the time it was built with.
  Serial.println("[HomeBar] No free time label slot");
}

int text_width(const lv_font_t* font, const char* text) {
  lv_point_t size{};
  lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  return size.x;
}

// The largest of the head fonts that fits the name in one line (like the
// Settings head title); 14 and 12 exist only on the 480x480 panels.
const lv_font_t* title_font(const char* text, int width) {
  const lv_font_t* const fonts[] = {place_head::name_font(), popup_layout::font24(), settings_style::small_font(),
#if defined(DEVICE_LAYOUT_480X480)
                                    &ui_font_14, &ui_font_12,
#else
                                    &ui_font_16,
#endif
  };
  for (const lv_font_t* candidate : fonts) {
    if (text_width(candidate, text) <= width) return candidate;
  }
  return fonts[sizeof(fonts) / sizeof(fonts[0]) - 1];
}

void on_status(lv_event_t*) { status_menu::open(status_menu::Tab::Status); }

void on_back(lv_event_t* event) {
  const uint16_t folder_id = static_cast<uint16_t>(reinterpret_cast<uintptr_t>(lv_event_get_user_data(event)));
  uiManager.switchToFolder(tileConfig.getFolderParent(folder_id));
}

lv_obj_t* plain(lv_obj_t* parent) {
  lv_obj_t* obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_remove_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  return obj;
}

// The head's base: the screen in the light theme (the head sits on it, not
// on a card), the tile card in the dark one.
uint32_t head_base() { return ui_theme::light() ? ui_theme::screen() : tileDefaultBgColor(); }

// The page circle's colors (the head's Home or folder circle, and the camera
// circle beside it): the gear's grey one step from the head's base.
settings_style::Tone page_circle_tone() { return settings_style::tone(head_base(), settings_style::kGearColor); }

lv_obj_t* find_dots(lv_obj_t* grid) {
  if (!grid) return nullptr;
  const uint32_t count = lv_obj_get_child_count(grid);
  for (uint32_t i = 0; i < count; ++i) {
    lv_obj_t* bar = lv_obj_get_child(grid, static_cast<int32_t>(i));
    if (!is_bar(bar)) continue;
    const uint32_t parts = lv_obj_get_child_count(bar);
    for (uint32_t j = 0; j < parts; ++j) {
      lv_obj_t* part = lv_obj_get_child(bar, static_cast<int32_t>(j));
      if (lv_obj_get_user_data(part) == &g_dots_marker) return part;
    }
  }
  return nullptr;
}

// The line over the dots (user 2026-10-12: it follows the finger and joins
// the dots fluidly; mockup build/design-mockups/pages/dots-swipe.html). The
// grey dots stand still; the line in the text color goes from page i's
// place to page j's, its leading edge ahead, the trailing one following,
// and fades the dots it covers out and the ones it leaves in (no grey
// slivers at its round ends). The row's last child is the line.
int rest_x(int k, int active) {
  const DotSizes d = dot_sizes();
  return k * (d.dot + d.gap) + (k > active ? d.active - d.dot : 0);
}
float ease_in(float t) { return t * t; }
float ease_out(float t) { return 1.0f - (1.0f - t) * (1.0f - t); }
float clamp01(float v) { return v < 0 ? 0 : (v > 1 ? 1 : v); }

void lay_out_line(lv_obj_t* dots, int i, int j, float p, int stretch) {
  if (!dots) return;
  const uint32_t children = lv_obj_get_child_count(dots);
  if (children < 2) return;
  const int count = static_cast<int>(children) - 1;
  if (i < 0 || j < 0 || i >= count || j >= count) return;
  const DotSizes d = dot_sizes();
  const float l0 = static_cast<float>(rest_x(i, i));
  const float l1 = static_cast<float>(rest_x(j, j));
  float left = l0;
  float right = l0 + d.active;
  if (j > i) {
    left = l0 + (l1 - l0) * ease_in(p);
    right = l0 + d.active + (l1 - l0) * ease_out(p);
  } else if (j < i) {
    left = l0 + (l1 - l0) * ease_out(p);
    right = l0 + d.active + (l1 - l0) * ease_in(p);
  }
  if (stretch > 0) right += stretch;
  if (stretch < 0) left += stretch;
  for (int k = 0; k < count; ++k) {
    const float from_x = static_cast<float>(rest_x(k, i));
    const float to_x = static_cast<float>(rest_x(k, j));
    // Page i's dot where it ends up, page j's where it was, the others on
    // their way (only a jump over several pages moves them).
    const float x = k == i ? to_x : k == j ? from_x : from_x + (to_x - from_x) * p;
    float shown = 1;
    if (k == i && j == i) shown = 0;
    else if (k == i) shown = j > i ? clamp01((left - x) / d.dot) : clamp01((x + d.dot - right) / d.dot);
    else if (k == j) shown = j > i ? clamp01((x + d.dot - right) / d.dot) : clamp01((left - x) / d.dot);
    lv_obj_t* dot = lv_obj_get_child(dots, k);
    lv_obj_set_x(dot, static_cast<int32_t>(lroundf(x)));
    lv_obj_set_style_bg_opa(dot, static_cast<lv_opa_t>(lroundf(shown * LV_OPA_COVER)), 0);
  }
  lv_obj_t* line = lv_obj_get_child(dots, count);
  const int32_t l = static_cast<int32_t>(lroundf(left));
  lv_obj_set_x(line, l);
  lv_obj_set_width(line, static_cast<int32_t>(lroundf(right)) - l);
}

// The line's own way after the finger (180 ms): on to the new page, back to
// the old one, or back from a pull past the first or last page.
struct Motion {
  lv_obj_t* dots;
  int from;
  int to;
  float p0;
  float p1;
  int stretch;
};
Motion g_motion{};
void motion_step(void*, int32_t value) {
  const float t = static_cast<float>(value) / 1024.0f;
  lay_out_line(g_motion.dots, g_motion.from, g_motion.to, g_motion.p0 + (g_motion.p1 - g_motion.p0) * t,
               static_cast<int>(lroundf(static_cast<float>(g_motion.stretch) * (1.0f - t))));
}
void motion_done(lv_anim_t*) {
  const int page = g_motion.p1 >= 1.0f ? g_motion.to : g_motion.from;
  lay_out_line(g_motion.dots, page, page, 0, 0);
  g_motion = {};
}
void stop_motion() {
  lv_anim_delete(&g_motion, motion_step);
  g_motion = {};
}
void move_line(lv_obj_t* dots, int from, int to, float p0, float p1, int stretch, uint32_t duration) {
  stop_motion();
  g_motion = {dots, from, to, p0, p1, stretch};
  motion_step(nullptr, 0);
  lv_anim_t anim;
  lv_anim_init(&anim);
  lv_anim_set_var(&anim, &g_motion);
  lv_anim_set_exec_cb(&anim, motion_step);
  lv_anim_set_values(&anim, 0, 1024);
  lv_anim_set_duration(&anim, duration);
  lv_anim_set_path_cb(&anim, lv_anim_path_ease_out);
  lv_anim_set_completed_cb(&anim, motion_done);
  lv_anim_start(&anim);
}

// The head's left side, circle, name and dots (user 2026-12-07; the dots
// alone before, user 2026-10-13: one touch, one meaning, like the iPhone's
// page dots; `dots` below is that pressed area): while the finger stays
// within a tap's distance (touch_rules.h) it is a press; the pill shows once it rested
// there 100 ms (at once it showed at the start of every swipe). The pages'
// overview opens when the finger lifts, however long it rested, like the
// status card on the right (b698 HW: a hold of 400 ms opened it under the
// finger, before the lift). A finger that went further is a swipe: no pill,
// no overview; sideways it turns the page, down from the head it pulls the
// overview open (ui_manager.cpp; cancel_press: the input then waits for
// the release, the row never hears it).
lv_obj_t* g_press_dots = nullptr;
lv_point_t g_press_at{};
uint32_t g_press_ms = 0;
void release_press(lv_obj_t* dots) {
  if (dots) lv_obj_remove_state(dots, LV_STATE_USER_1);
  if (g_press_dots == dots) g_press_dots = nullptr;
}
void dots_event(lv_event_t* event) {
  lv_obj_t* dots = static_cast<lv_obj_t*>(lv_event_get_current_target(event));
  const lv_event_code_t code = lv_event_get_code(event);
  lv_indev_t* input = lv_indev_active();
  lv_point_t now{};
  if (input) lv_indev_get_point(input, &now);
  if (code == LV_EVENT_PRESSED) {
    g_press_dots = dots;
    g_press_ms = lv_tick_get();
    g_press_at = now;
    return;
  }
  if (g_press_dots != dots) return;
  if (code == LV_EVENT_PRESSING) {
    if (!input) return;
    const int32_t dx = now.x - g_press_at.x;
    const int32_t dy = now.y - g_press_at.y;
    const int32_t limit = touch_rules::kTapSlop;
    if (dx * dx + dy * dy > limit * limit) {
      // A swipe: the page turns when it goes sideways, nothing else.
      release_press(dots);
      return;
    }
    if (lv_tick_elaps(g_press_ms) >= touch_rules::kPressDelayMs && !lv_obj_has_state(dots, LV_STATE_USER_1)) {
      lv_obj_add_state(dots, LV_STATE_USER_1);
    }
    return;
  }
  if (code == LV_EVENT_RELEASED) {
    // The lift decides: the overview opens now.
    release_press(dots);
    if (!page_preview::is_open()) page_preview::open(dots);
    return;
  }
  // Lost (a swipe took over).
  release_press(dots);
}
// The press pill is the cards' color, which is the circle's own at rest: the
// circle goes a step above the pill while it shows, as it stands on that card
// in the pages' overview (set_nav_base; user 2026-12-10: the circle vanished
// in the pill).
void press_circle_event(lv_event_t* event) {
  lv_obj_t* press = static_cast<lv_obj_t*>(lv_event_get_current_target(event));
  lv_obj_t* circle = static_cast<lv_obj_t*>(lv_event_get_user_data(event));
  if (!press || !circle) return;
  // Only while the pill itself shows: Home's comes after the press delay
  // (USER_1), a folder's with the press. b781-b783 took the bare press too
  // and changed the circle before its pill was there.
  const bool shown = lv_obj_get_style_bg_opa(press, LV_PART_MAIN) > LV_OPA_TRANSP;
  const settings_style::Tone tone =
      shown ? settings_style::tone(head_card(), settings_style::kGearColor) : page_circle_tone();
  lv_obj_set_style_bg_color(circle, lv_color_hex(tone.disc), 0);
}

// The row is gone: nothing may reach it any more.
void forget_dots(lv_event_t* event) {
  lv_obj_t* dots = static_cast<lv_obj_t*>(lv_event_get_target(event));
  if (g_motion.dots == dots) stop_motion();
  if (g_press_dots == dots) g_press_dots = nullptr;
}

}  // namespace

// Sized by the screen's short side like the mockup (12, the active one 34,
// on an 800 px side).
DotSizes dot_sizes() {
  const int side = grid_layout::screen_w() < grid_layout::screen_h() ? grid_layout::screen_w() : grid_layout::screen_h();
  const int dot = (12 * side + 400) / 800;
  return {dot, (34 * side + 400) / 800, dot};
}

uint32_t dot_color(bool active) {
  if (active) return ui_theme::text();
  return ui_theme::light() ? ui_theme::kLight.icon_unavailable : 0x5C5C5C;
}

const char* home_title(const char* fallback) {
  const char* own = configManager.getConfig().head_title;
  return own[0] ? own : fallback;
}

const char* home_icon() {
  const char* own = configManager.getConfig().head_icon;
  return own[0] ? own : "home";
}

// HH:MM in the panel's time format (12 hours without AM/PM, like a clock
// face); dashes until the clock is set.
void format_time(char* out, size_t size) {
  const time_t now = time(nullptr);
  struct tm local {};
  if (now < 1704067200 || !localtime_r(&now, &local)) {
    snprintf(out, size, "--:--");
    return;
  }
  const DeviceConfig& config = configManager.getConfig();
  const uint8_t format = clock_tile::resolve_time_format(clock_tile::TIME_FORMAT_AUTO, config.global_time_format,
                                                          config.language);
  int hour = local.tm_hour;
  if (format == clock_tile::TIME_FORMAT_12H) {
    hour %= 12;
    if (hour == 0) hour = 12;
  }
  snprintf(out, size, "%02d:%02d", hour, local.tm_min);
}

const lv_font_t* head_font() { return popup_layout::headerTitleFont(); }

// Fixed-width digits like the clock tile (tabular_digits). A size larger than
// the name on every layout (1024x600 28 over 24, user 2026-12-18: 20 was too
// small there); at two thirds, 480x480, both are 20.
const lv_font_t* time_font() { return tabular_digits::font(popup_layout::font32()); }

Geometry geometry() {
  // The Settings head's places: the X in the top right corner one grid gap
  // inside the card margin, the circle mirroring it on the left, everything
  // on the X's centre line; the time right before the X, as wide as the
  // widest time in its font (its digits are not all equally wide), the
  // title between the circle and the time.
  Geometry g{};
  g.disc = popup_layout::kHeaderIconDiscSize;
  g.close = popup_layout::kCloseButtonSize;
  g.center_y = settings_style::head_center_y();
  g.disc_x = settings_style::head_disc_x();
  g.close_x = settings_style::inner_right() - g.close;
  const int space = g.disc / 5;
  const lv_font_t* font = time_font();
  int digit_w = 0;
  for (char digit = '0'; digit <= '9'; ++digit) {
    const char text[2] = {digit, 0};
    const int width = text_width(font, text);
    if (width > digit_w) digit_w = width;
  }
  g.time_w = 4 * digit_w + text_width(font, ":");
  g.time_x = g.close_x - space - g.time_w;
  g.title_x = g.disc_x + g.disc + popup_layout::kHeaderIconDiscGap;
  g.title_w = g.time_x - space - g.title_x;
  if (g.title_w < 1) g.title_w = 1;
  g.line = lv_font_get_line_height(place_head::name_font());
  g.time_line = lv_font_get_line_height(font);
  // Without the gear the time moves right until the digits are as far from
  // the screen's right edge as from its top (user 2026-10-08), measured on
  // the glyphs: the label box has the font's spacing above and beside them.
  lv_font_glyph_dsc_t digit{};
  lv_font_get_glyph_dsc(font, &digit, '0', 0);
  const int ink_top = g.time_line - font->base_line - digit.box_h - digit.ofs_y;
  const int top_gap = g.center_y - g.time_line / 2 + ink_top;
  const int right_bearing = digit.adv_w - digit.ofs_x - digit.box_w;
  g.time_x_alone = grid_layout::screen_w() - top_gap + right_bearing - g.time_w;
  if (g.time_x_alone < g.time_x) g.time_x_alone = g.time_x;
  // The pressed field around the time ends one grid gap before the screen's
  // edge (build); the time stands at least a circle's frame twice inside it,
  // so the field is not lopsided (user 2026-12-08, V2: 13 px left, 34 right).
  const int time_x_field = grid_layout::screen_w() - GRID_GAP - (g.close - g.disc) - g.time_w;
  if (g.time_x_alone < time_x_field) g.time_x_alone = time_x_field;
  g.title_w_alone = g.title_w + g.time_x_alone - g.time_x;
  return g;
}

bool in_head(int y) { return grid_layout::head_bar() && y >= 0 && y < GRID_PAD_TOP; }

bool is_bar(const lv_obj_t* obj) { return obj && lv_obj_get_user_data(const_cast<lv_obj_t*>(obj)) == &g_marker; }

static int add_live_dots(lv_obj_t* bar, int right, int center_y);

void build(lv_obj_t* grid, uint16_t folder_id) {
  if (!grid || !grid_layout::head_bar()) return;
  const bool home = folder_id == 0;  // the root folder (TileConfig)
  // Home and its pages (tile_layouts::pages) are one level: the dots under
  // the name; a folder has the way back there. The right side is the same
  // on every level (user 2026-12-08: no X in a place).
  const int page = tile_layouts::page_number(folder_id);
  const bool home_level = home || page > 0;
  const DeviceConfig& config = configManager.getConfig();
  const Geometry g = geometry();

  // One floating object over the grid's top margin, in screen coordinates:
  // the tile grid's layout and its incremental updates leave it alone.
  lv_obj_t* bar = plain(grid);
  lv_obj_add_flag(bar, LV_OBJ_FLAG_FLOATING);
  lv_obj_set_user_data(bar, &g_marker);
  lv_obj_set_pos(bar, -GRID_PAD_LEFT, -GRID_PAD_TOP);
  lv_obj_set_size(bar, grid_layout::screen_w(), GRID_PAD_TOP);

  // The time at the screen's right. Without the time (Global tab
  // "Kopfleiste", user 2026-10-13) its place stays empty.
  const int time_left = time_x();
  if (config.head_clock) create_time(bar, time_left, g.center_y);
  // Before the time, while the built-in camera streams or the microphone
  // records, their dots (add_live_dots); left of them what goes on, as a
  // pile of pills (head_stack.h), placed once the name's end is known.
  const int time_end = config.head_clock ? time_left : time_left + g.time_w;
  const int dots_left = add_live_dots(bar, config.head_clock ? time_left - popup_layout::scale(20) : time_end, g.center_y);
  const bool dots = dots_left != (config.head_clock ? time_left - popup_layout::scale(20) : time_end);
  const int pile_right = dots ? dots_left - popup_layout::scale(24)
                              : config.head_clock ? time_left - popup_layout::scale(16) : time_end;
  // The narrowest pile ends the name's room.
  const int pile_min = head_stack::width(0);
  const int status_left = dots ? dots_left : time_end;

  // The right side (user 2026-12-07, mockup
  // build/design-mockups/notifications/interactive.html): the time and the
  // dots before it are one touch area as high as the X's box, the frame
  // around the circle on its left; a tap opens the status card
  // (status_menu.h). Without anything to show it keeps the X's box.
  {
    const NavPlaces places = nav_places();
    const int right = grid_layout::screen_w() - GRID_GAP;
    // The time alone stands in the field's middle; dots before it keep the
    // circle's frame.
    const int time_side = right - (time_left + g.time_w);
    const bool time_alone = config.head_clock && !dots;
    int left = status_left - (time_alone && time_side > places.frame ? time_side : places.frame);
    if (right - left < g.close) left = right - g.close;
    lv_obj_t* status = plain(bar);
    lv_obj_set_user_data(status, &g_status_marker);
    lv_obj_set_pos(status, left, g.center_y - g.close / 2);
    lv_obj_set_size(status, right - left, g.close);
    lv_obj_set_style_radius(status, LV_RADIUS_CIRCLE, 0);
    // The cards' color it opens (status card, pages overview), under the
    // content it stands behind (user 2026-12-10).
    lv_obj_set_style_bg_color(status, lv_color_hex(head_card()), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(status, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_move_background(status);
    lv_obj_add_flag(status, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(status, on_status, LV_EVENT_CLICKED, nullptr);
  }

  int title_end = g.title_x + g.title_w_alone;
  if (pile_min && pile_right - pile_min - g.disc / 5 < title_end) title_end = pile_right - pile_min - g.disc / 5;

  // The left side: the circle, Home's or the folder's name and, with pages,
  // the dots under it (create_nav). On Home and its pages a press there
  // shows a pill as high as the X's box and opens the pages' overview
  // (dots_event); without the overview (Global tab "Kopfleiste", user
  // 2026-10-13) the dots only show the page, a swipe still turns it. With the
  // swipes off the overview is the only way to the pages: it stays.
  uint16_t pages[tile_layouts::kMaxPages];
  const int count = page >= 0 ? static_cast<int>(tile_layouts::pages(pages)) + 1 : 0;
  lv_obj_t* press = nullptr;
  if (count >= 2 && (config.head_overview || !config.swipes)) {
    press = plain(bar);
    lv_obj_set_style_radius(press, LV_RADIUS_CIRCLE, 0);
    // The cards' color it opens (status card, pages overview), under the
    // content it stands behind (user 2026-12-10).
    lv_obj_set_style_bg_color(press, lv_color_hex(head_card()), LV_STATE_USER_1);
    lv_obj_set_style_bg_opa(press, LV_OPA_COVER, LV_STATE_USER_1);
    lv_obj_move_background(press);
    lv_obj_set_user_data(press, &g_nav_marker);
    lv_obj_add_flag(press, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(press, dots_event, LV_EVENT_PRESSED, nullptr);
    lv_obj_add_event_cb(press, dots_event, LV_EVENT_PRESSING, nullptr);
    lv_obj_add_event_cb(press, dots_event, LV_EVENT_RELEASED, nullptr);
    lv_obj_add_event_cb(press, dots_event, LV_EVENT_PRESS_LOST, nullptr);
    // A drag down onto the overview's pictures never scrolls a parent.
    lv_obj_remove_flag(press, LV_OBJ_FLAG_SCROLL_CHAIN);
    lv_obj_add_event_cb(press, forget_dots, LV_EVENT_DELETE, nullptr);
  } else if (!home_level) {
    // A folder: the whole left side, circle, name and the way back under
    // it, goes back to its parent on a tap (the pressed pill like the
    // pages'); a swipe to the right does the same (ui_manager.cpp).
    press = plain(bar);
    lv_obj_set_style_radius(press, LV_RADIUS_CIRCLE, 0);
    // The cards' color it opens (status card, pages overview), under the
    // content it stands behind (user 2026-12-10).
    lv_obj_set_style_bg_color(press, lv_color_hex(head_card()), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(press, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_move_background(press);
    lv_obj_add_flag(press, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(press, on_back, LV_EVENT_CLICKED,
                        reinterpret_cast<void*>(static_cast<uintptr_t>(folder_id)));
  }
  const Nav nav = create_nav(bar, folder_id, title_end, 0, 0);
  if (nav.dots) lv_obj_set_user_data(nav.dots, &g_dots_marker);
  if (press) {
    const NavPlaces places = nav_places();
    const int left = g.disc_x - places.frame;
    lv_obj_set_pos(press, left, g.center_y - g.close / 2);
    lv_obj_set_size(press, nav.right + g.close / 3 - left, g.close);
    if (nav.icon) {
      lv_obj_add_event_cb(press, press_circle_event, LV_EVENT_STATE_CHANGED, lv_obj_get_parent(nav.icon));
    }
  }
  // The pile last: in the screen's middle when that is free.
  head_stack::build(bar, pile_right, nav.right + g.close / 3, g.center_y, head_base());
}

void set_nav_base(const Nav& nav, uint32_t base) {
  if (!nav.icon) return;
  const settings_style::Tone tone = settings_style::tone(base, settings_style::kGearColor);
  lv_obj_set_style_bg_color(lv_obj_get_parent(nav.icon), lv_color_hex(tone.disc), 0);
  lv_obj_set_style_text_color(nav.icon, lv_color_hex(tone.icon), 0);
}

int time_x() { return geometry().time_x_alone; }

lv_obj_t* create_time(lv_obj_t* parent, int x, int center_y) {
  const Geometry g = geometry();
  lv_obj_t* time_label = lv_label_create(parent);
  lv_obj_set_style_text_font(time_label, time_font(), 0);
  lv_obj_set_style_text_color(time_label, lv_color_hex(ui_theme::text()), 0);
  lv_obj_set_style_text_align(time_label, LV_TEXT_ALIGN_RIGHT, 0);
  lv_label_set_long_mode(time_label, LV_LABEL_LONG_CLIP);
  lv_obj_set_size(time_label, g.time_w, g.time_line);
  lv_obj_set_pos(time_label, x, center_y - g.time_line / 2);
  if (!g_time_text[0]) format_time(g_time_text, sizeof(g_time_text));
  lv_label_set_text(time_label, g_time_text);
  remember_time_label(time_label);
  if (!g_time_timer) g_time_timer = lv_timer_create(time_tick, 5000, nullptr);
  return time_label;
}

NavPlaces nav_places() {
  const Geometry g = geometry();
  const DotSizes d = dot_sizes();
  NavPlaces places{};
  places.frame = (g.close - g.disc) / 2;
  // A folder's way back under its name (place_head.h); a page's name stands
  // on the same baseline and its dots in the pill's band, their middle 11 of
  // the pill's 30 down (mockup build/design-mockups/notifications/
  // interactive.html; b696 HW: the name stood at another height on a page
  // than in a folder).
  const place_head::Places back = place_head::places(g.center_y, g.disc);
  places.back_h = back.back_h;
  places.back_y = back.back_y;
  places.name_base = back.name_base;
  places.dots_y = back.back_y + popup_layout::scale(11) - d.dot / 2;
  return places;
}

// Home's own name and icon, a page's or a folder's from its folder.
const char* place_name(uint16_t folder_id) {
  const i18n::Strings& tr = i18n::strings(configManager.getConfig().language);
  if (folder_id == 0) return home_title(tr.home);
  const FolderEntry* folder = tileConfig.getFolder(folder_id);
  return folder && folder->name[0] ? folder->name : tr.home;
}
static const char* nav_icon(uint16_t folder_id) {
  if (folder_id == 0) return home_icon();
  const FolderEntry* folder = tileConfig.getFolder(folder_id);
  return folder && folder->icon_name[0] ? folder->icon_name : "folder";
}

Nav create_nav(lv_obj_t* parent, uint16_t folder_id, int title_end, int ox, int oy) {
  const Geometry g = geometry();
  Nav nav{};
  // The page's circle: Home's icon (the house unless chosen) or the
  // folder's, in the Settings gear's grey over the global tile color. The
  // light theme's head sits on the screen, not on a card: its circle is one
  // step from the screen like the dark theme's circle from its card.
  const settings_style::Tone tone = page_circle_tone();
  lv_obj_t* circle = plain(parent);
  lv_obj_set_pos(circle, g.disc_x - ox, g.center_y - g.disc / 2 - oy);
  lv_obj_set_size(circle, g.disc, g.disc);
  lv_obj_set_style_radius(circle, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(circle, lv_color_hex(tone.disc), 0);
  lv_obj_set_style_bg_opa(circle, LV_OPA_COVER, 0);
  nav.icon = lv_label_create(circle);
  lv_label_set_text(nav.icon, getMdiChar(normalizeMdiIconName(nav_icon(folder_id))).c_str());
  if (FONT_MDI_ICONS) lv_obj_set_style_text_font(nav.icon, FONT_MDI_ICONS, 0);
  lv_obj_set_style_text_color(nav.icon, lv_color_hex(tone.icon), 0);
  lv_obj_center(nav.icon);

  // The name in one line between the circle and `title_end`; with pages the
  // dots under it, Home's first, both as one block on the centre line; in a
  // folder the way back under it (nav_places).
  const int page = tile_layouts::page_number(folder_id);
  uint16_t pages[tile_layouts::kMaxPages];
  const int count = page >= 0 ? static_cast<int>(tile_layouts::pages(pages)) + 1 : 0;
  const char* text = place_name(folder_id);
  const int title_w = title_end > g.title_x ? title_end - g.title_x : 1;
  const lv_font_t* font = title_font(text, title_w);
  const int line = lv_font_get_line_height(font);
  // Alone the name sits on the centre line; over the dots or the way back
  // on one baseline (nav_places).
  int title_y = g.center_y - line / 2;
  int dots_w = 0;
  const NavPlaces places = nav_places();
  const int two_line_y = places.name_base - (line - font->base_line);
  if (count >= 2) {
    nav.dots = create_dots(parent, count, page, g.title_x - ox, places.dots_y - oy);
    title_y = two_line_y;
    dots_w = dots_width(count);
  } else if (page < 0 && folder_id != 0) {
    const int pill_x = g.title_x - place_head::back_inset();
    nav.back = place_head::create_back(parent, place_name(tileConfig.getFolderParent(folder_id)), pill_x - ox,
                                       places.back_y - oy, title_end - ox, tone.disc, ui_theme::text());
    title_y = two_line_y;
    dots_w = pill_x + lv_obj_get_style_width(nav.back, LV_PART_MAIN) - g.title_x;
  }
  nav.title = lv_label_create(parent);
  lv_obj_set_style_text_font(nav.title, font, 0);
  lv_obj_set_style_text_color(nav.title, lv_color_hex(ui_theme::text()), 0);
  lv_label_set_long_mode(nav.title, LV_LABEL_LONG_DOT);
  lv_obj_set_size(nav.title, title_w, line);
  lv_label_set_text(nav.title, text);
  lv_obj_set_pos(nav.title, g.title_x - ox, title_y - oy);
  const int text_w = text_width(font, text);
  nav.right = g.title_x + LV_MAX(LV_MIN(text_w, title_w), dots_w);
  return nav;
}

void set_nav_page(const Nav& nav, uint16_t folder_id) {
  if (nav.icon) lv_label_set_text(nav.icon, getMdiChar(normalizeMdiIconName(nav_icon(folder_id))).c_str());
  if (nav.title) lv_label_set_text(nav.title, place_name(folder_id));
}

uint32_t head_card() {
  const uint32_t a = tileDefaultBgColor();
  const uint32_t b = ui_theme::popup_card();
  uint32_t out = 0;
  for (int shift = 0; shift <= 16; shift += 8) {
    out |= ((((a >> shift) & 0xFF) + ((b >> shift) & 0xFF) + 1) / 2) << shift;
  }
  return out;
}

void apply_head_card_frame(lv_obj_t* card) {
  const lv_opa_t popup_opa = static_cast<lv_opa_t>(popup_layout::kPopupBorderOpa);
  if (ui_theme::light()) {
    ui_surface_style::apply_popup_border(card, lv_color_hex(ui_theme::text()), popup_opa);
    return;
  }
  const lv_color_t popup_line =
      lv_color_mix(lv_color_hex(ui_theme::text()), lv_color_hex(ui_theme::popup_card()), popup_opa);
  const lv_color_t tile_line = ui_surface_style::frame_line_for(tileDefaultBgColor());
  ui_surface_style::apply_popup_border(card, lv_color_mix(tile_line, popup_line, LV_OPA_50), LV_OPA_COVER);
}

void cancel_press() {
  if (g_press_dots) release_press(g_press_dots);
  head_stack::cancel_touch();
}

void rebuild(lv_obj_t* grid, uint16_t folder_id) {
  if (!grid) return;
  for (uint32_t i = lv_obj_get_child_count(grid); i-- > 0;) {
    lv_obj_t* child = lv_obj_get_child(grid, static_cast<int32_t>(i));
    if (is_bar(child)) lv_obj_delete(child);
  }
  build(grid, folder_id);
}

int dots_width(int count) {
  const DotSizes d = dot_sizes();
  return count * d.dot + (d.active - d.dot) + (count - 1) * d.gap;
}

lv_obj_t* create_dots(lv_obj_t* parent, int count, int active, int x, int y) {
  const DotSizes d = dot_sizes();
  lv_obj_t* dots = plain(parent);
  lv_obj_set_size(dots, dots_width(count), d.dot);
  lv_obj_set_pos(dots, x, y);
  // The grey dots, then the line (lay_out_line places them).
  for (int i = 0; i <= count; ++i) {
    lv_obj_t* dot = plain(dots);
    lv_obj_set_size(dot, i == count ? d.active : d.dot, d.dot);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(dot_color(i == count)), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
  }
  lay_out_line(dots, active, active, 0, 0);
  lv_obj_add_event_cb(dots, forget_dots, LV_EVENT_DELETE, nullptr);
  return dots;
}

void shown(lv_obj_t* grid, uint16_t folder_id, uint16_t previous_folder_id) {
  (void)previous_folder_id;
  const int page = tile_layouts::page_number(folder_id);
  lv_obj_t* dots = find_dots(grid);
  if (!dots || page < 0) return;
  // At rest on its own dot whatever came before: a page turn's line went
  // over on the old page (lead), which kept it there when it was left (user
  // 2026-10-13: Home -> page 1 -> a folder in it -> the Home swipe showed
  // Home's line on the second dot).
  if (g_motion.dots == dots) stop_motion();
  lay_out_line(dots, page, page, 0, 0);
}

void glide(lv_obj_t* dots, int from, int to, uint32_t duration) {
  if (!dots) return;
  if (from == to || !duration) {
    if (g_motion.dots == dots) stop_motion();
    lay_out_line(dots, to, to, 0, 0);
    return;
  }
  move_line(dots, from, to, 0.0f, 1.0f, 0, duration);
}

bool is_dots(const lv_obj_t* obj) { return obj && lv_obj_get_user_data(const_cast<lv_obj_t*>(obj)) == &g_nav_marker; }

// What records, as small dots right before the time (user 2026-12-08, like
// a phone's: nothing to tap, the status card has their rows): green while
// the built-in camera streams (camera_indicator.h; the Web Admin's camera
// page switches it), orange while the microphone records for Assist. Both:
// one above the other. The 480 panels have neither. Returns the dots' left
// edge, or `right` without one.
static int add_live_dots(lv_obj_t* bar, int right, int center_y) {
#if defined(DEVICE_LAYOUT_480X480)
  (void)bar;
  (void)center_y;
  return right;
#else
  const bool camera = local_camera::indicatorStyle() == local_camera::IndicatorStyle::Pill &&
                      local_camera::indicatorActive();
  const bool mic = configManager.getConfig().head_mic_dot && speaker::micListening();
  if (!camera && !mic) return right;
  const int size = popup_layout::scale(12);
  const int gap = popup_layout::scale(10);
  const int count = (camera ? 1 : 0) + (mic ? 1 : 0);
  int y = center_y - (count * size + (count - 1) * gap) / 2;
  const uint32_t colors[] = {kCameraDot, kMicDot};
  const bool shown[] = {camera, mic};
  for (int i = 0; i < 2; ++i) {
    if (!shown[i]) continue;
    lv_obj_t* dot = plain(bar);
    lv_obj_set_pos(dot, right - size, y);
    lv_obj_set_size(dot, size, size);
    lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(dot, lv_color_hex(colors[i]), 0);
    lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
    y += size + gap;
  }
  return right - size;
#endif
}

}  // namespace home_bar
