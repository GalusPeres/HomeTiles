#include "src/ui/status/head_stack.h"

#include "src/ui/status/head_stack_math.h"

#include <Arduino.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "src/audio/speaker.h"
#include "src/audio/voice_timer_contract.h"
#include "src/core/config/config_manager.h"
#include "src/core/config/tile_radius.h"
#include "src/ui/shared/text_scroll.h"
#include "src/ui/shared/tone_color.h"
#include "src/core/i18n/i18n.h"
#include "src/tiles/config/grid_layout.h"
#include "src/tiles/config/tile_config.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/ui/popups/popup_layout.h"
#include "src/ui/shared/tabular_digits.h"
#include "src/ui/shared/ui_surface_style.h"
#include "src/ui/shared/ui_theme.h"
#include "src/ui/status/message_settings.h"
#include "src/ui/status/panel_messages.h"
#include "src/ui/status/status_order.h"
#include "src/ui/status/status_menu.h"
#include "src/ui/tabs/settings/settings_style.h"
#include "src/ui/tabs/tiles/tab_tiles_unified.h"
#include "src/ui/timers/timer_ui.h"
#include "src/ui/timers/voice_timers.h"
#include "src/video/local_camera/local_camera.h"

namespace head_stack {
namespace {

using panel_message::Message;
using voice_timer::Timer;

// The mockup's 1280x800 pixels on this panel.
constexpr int s(int value) { return popup_layout::scale(value); }

// As many rows as a pile turns through; more wait on the status card.
constexpr size_t kMaxItems = 8;
// One pile per built head (one per cached grid).
constexpr size_t kMaxPiles = 12;
constexpr uint32_t kTickMs = 250;
constexpr uint32_t kShakeMs = 900;
// Untouched this long a turned pile goes back to its front, calmly, each
// row in its own time (user 2026-12-09: after 5 s and all rows in 0.4 s it
// came back too soon and rushed).
constexpr uint32_t kReturnAfterMs = 15000;
constexpr uint32_t kReturnRowMs = 600;

// A row is a half-height tile of the shown grid (user 2026-12-09: the pills
// were not the size of a 0.5 tile and had no frame line): its height, the
// tile's card and the tile's frame line. Each row behind is 7 lower and 14
// narrower on either side, a step darker.
inline int row_height() { return (grid_layout::shown().cell_h - GRID_GAP) / 2; }
constexpr int kInset = s(4);
constexpr int kStepY = s(7);
constexpr int kStepX = s(14);
inline int leave_y() { return row_height() + s(30); }

struct Item {
  bool timer;
  // Its place in voice_timers or panel_messages.
  uint8_t index;
};
Item g_items[kMaxItems];
uint8_t g_count = 0;
// What the built heads show; anything else builds them again.
uint32_t g_signature = 0;
bool g_signature_set = false;

struct Pile {
  lv_obj_t* box;
  lv_obj_t* rows[kMaxItems];
  lv_obj_t* content[kMaxItems];
  lv_obj_t* disc[kMaxItems];
  lv_obj_t* icon[kMaxItems];
  lv_obj_t* sub[kMaxItems];
  uint32_t color[kMaxItems];
  uint32_t disc_color[kMaxItems];
  // The color a row shows now: a row behind is darker, its line follows.
  uint32_t shown[kMaxItems];
  uint32_t base;
  int width;
  // The front row's top inside the box.
  int top;
  uint8_t built;
};
Pile* g_piles[kMaxPiles] = {};

// The one pile a finger turned: all its rows are built until it is back at
// its front.
Pile* g_live = nullptr;
float g_front = 0;
bool g_dragging = false;
// The furthest the finger got from where it came down: within half a row it
// is a tap (user 2026-12-08: a third of the tap slop turned the pile under
// every tap; 2026-12-09: the tap slop itself was still too touchy, a tap
// that rolled 29 px did nothing).
int32_t g_drag_moved = 0;
int32_t g_drag_from_y = 0;
// The row in front when the finger came down: the pile's way is counted
// from it.
float g_drag_front0 = 0;
// Further than this from where it came down a touch is no tap and the pile
// follows the finger (simulator 2026-12-09: with a whole row a 45 px drag
// counted as a tap and opened the status card). Where it then rests is
// head_stack_math::rest_dragged's.
inline int turn_start() { return s(12); }
uint32_t g_touched_ms = 0;
struct Glide {
  float from;
  float to;
  bool home;
};
Glide g_glide{};
uint32_t g_tick_ms = 0;
uint32_t g_shake_ms = 0;
// The unseen messages at the last tick: more of them is a new one.
uint8_t g_unseen = 0;

const i18n::Strings& tr() { return i18n::strings(configManager.getConfig().language); }

lv_obj_t* plain(lv_obj_t* parent) {
  lv_obj_t* obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_remove_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  return obj;
}

lv_obj_t* text_label(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const char* text) {
  lv_obj_t* label = lv_label_create(parent);
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
  lv_label_set_text(label, text ? text : "");
  return label;
}

// What the heads show now: messages and timers in the one order of
// status_order.h, the newest first. A message stays until it is dismissed
// (user 2026-12-09: one look at the status card took them all from the
// head); seen only ends its shake.
void collect() {
  const DeviceConfig& config = configManager.getConfig();
  status_order::Item items[kMaxItems];
  g_count = status_order::collect(items, static_cast<uint8_t>(kMaxItems), config.head_messages,
                                  config.head_timers && voice_timers::supported());
  for (uint8_t i = 0; i < g_count; ++i) g_items[i] = {items[i].timer, items[i].index};
}

// The head's dots are part of what a head shows (home_bar.cpp).
uint32_t signature() {
  uint32_t value = 2166136261u;
  const auto add = [&value](uint32_t part) { value = (value ^ part) * 16777619u; };
  add(g_count);
  for (uint8_t i = 0; i < g_count; ++i) add(g_items[i].timer ? 0x100u | g_items[i].index : g_items[i].index);
  add(panel_messages::generation());
  add(voice_timers::supported() ? voice_timers::generation() : 0);
  add(local_camera::indicatorActive() ? 1 : 0);
  add(static_cast<uint32_t>(local_camera::indicatorStyle()));
  add(speaker::micListening() ? 1 : 0);
  return value;
}

void message_age(const Message& message, char* out, size_t size) {
  panel_message::formatAge(message.age_s, tr().message_age_now, tr().message_age_minutes, tr().message_age_hours,
                           tr().message_age_days, out, size);
}

// A row's second line as of now; false when its item is gone.
bool sub_text(const Item& item, char* out, size_t size) {
  if (item.timer) {
    Timer timer;
    uint32_t left = 0;
    if (!voice_timers::timerAt(item.index, &timer, &left)) return false;
    voice_timer::formatClock(left, out, size);
    return true;
  }
  Message message;
  if (!panel_messages::at(item.index, &message)) return false;
  message_age(message, out, size);
  return true;
}

uint32_t darker(uint32_t color, float steps) {
  // A fifth per row behind on the dark theme, a twelfth on the light one.
  const float part = (ui_theme::light() ? 0.08f : 0.2f) * steps;
  const lv_opa_t mix = static_cast<lv_opa_t>(lroundf(255.0f * (part > 1 ? 1 : part)));
  return lv_color_to_u32(lv_color_mix(lv_color_black(), lv_color_hex(color), mix)) & 0xFFFFFF;
}

// Row `slot` of `pile` for a timer or a message: the status card's row
// without its buttons; without `content` only its pill.
void fill_row(Pile* pile, uint8_t slot, bool content, const Item& item, bool found, const Timer& timer,
              const Message& message, uint32_t left) {
  // The tile's card, in either theme (the head's base is the light theme's
  // screen).
  const uint32_t card = tileDefaultBgColor();
  const settings_style::Colors c = settings_style::colors(card);
  const uint32_t accent = item.timer ? timer_ui::kAmber : message.color;
  const bool tinted = item.timer || message.has_color;
  const settings_style::Tone tone = settings_style::tone(card, accent);
  // A timer's row and a filled message's: the card "From icon" gives the color.
  const bool filled = item.timer || (found && message.fill && message.has_color);
  // A message without Fill: a step lighter than the tile's card, the status
  // card's rows (user 2026-12-10: the card's own color was too dark here).
  pile->color[slot] = filled ? settings_style::from_icon_card(card, accent) : c.group;
  pile->shown[slot] = pile->color[slot];

  lv_obj_t* row = plain(pile->box);
  lv_obj_set_size(row, pile->width, row_height());
  // The tiles' corner (user 2026-12-09: a full circle was rounder than the
  // half tile beside it).
  lv_obj_set_style_radius(row, ui_surface_style::radius(tile_radius::kMinimum), 0);
  lv_obj_set_style_bg_color(row, lv_color_hex(pile->color[slot]), 0);
  lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
  // The tiles' frame line and its option (Tile borders).
  ui_surface_style::apply_global_tile_border(row);
  pile->rows[slot] = row;
  if (!content || !found) return;

  lv_obj_t* inner = plain(row);
  lv_obj_set_size(inner, pile->width, row_height());
  pile->content[slot] = inner;
  const int button = row_height() - 2 * kInset;
  lv_obj_t* disc = plain(inner);
  lv_obj_set_size(disc, button, button);
  lv_obj_set_pos(disc, kInset, kInset);
  // The row's corner, moved in by the disc's inset: the two stay concentric.
  lv_obj_set_style_radius(disc, tile_radius::inset(ui_surface_style::radius(tile_radius::kMinimum), kInset), 0);
  pile->disc[slot] = disc;
  pile->disc_color[slot] = tinted ? tone.disc : c.button;
  lv_obj_set_style_bg_color(disc, lv_color_hex(pile->disc_color[slot]), 0);
  lv_obj_set_style_bg_opa(disc, LV_OPA_COVER, 0);
  // An icon this panel does not know: the bell.
  const char* name = item.timer ? "timer-outline"
                                : message.icon[0] && getMdiChar(message.icon).length() ? message.icon : "bell";
  lv_obj_t* icon = lv_label_create(disc);
  lv_label_set_text(icon, getMdiChar(name).c_str());
  if (FONT_MDI_ICONS) lv_obj_set_style_text_font(icon, FONT_MDI_ICONS, 0);
  lv_obj_set_style_text_color(icon, lv_color_hex(tinted ? tone.icon : ui_theme::text()), 0);
  lv_obj_center(icon);
  pile->icon[slot] = icon;

  const lv_font_t* font = popup_layout::font20();
  const int line = lv_font_get_line_height(font);
  const int text_x = kInset + button + s(12);
  const int text_w = pile->width - text_x - s(20);
  char title[voice_timer::kMaxNameBytes + 40];
  if (item.timer) {
    char label[voice_timer::kMaxNameBytes + 32];
    timer_ui::timer_label(timer, label, sizeof(label));
    if (timer.active) snprintf(title, sizeof(title), "%s", label);
    else snprintf(title, sizeof(title), tr().timer_paused_name, label);
  }
  lv_obj_t* name_label = text_label(inner, font, ui_theme::text(), item.timer ? title : message.text);
  // A narrow panel's pill is short: a longer text runs to and fro in it
  // like a Media tile's title.
  // At one pace whatever its length (text_scroll.h apply_paced).
  if (slot == 0) {
    ui_text_scroll::apply_paced(name_label, item.timer ? title : message.text, font, text_w > 1 ? text_w : 1);
  } else {
    lv_label_set_long_mode(name_label, LV_LABEL_LONG_DOT);
  }
  lv_obj_set_size(name_label, text_w > 1 ? text_w : 1, line);
  lv_obj_set_pos(name_label, text_x, row_height() / 2 - line);
  char sub[32] = "";
  if (item.timer) voice_timer::formatClock(left, sub, sizeof(sub));
  else message_age(message, sub, sizeof(sub));
  lv_obj_t* sub_label = text_label(inner, item.timer ? tabular_digits::font(font) : font,
                                   item.timer ? ui_theme::text() : ui_theme::text_soft(), sub);
  lv_label_set_long_mode(sub_label, LV_LABEL_LONG_CLIP);
  lv_obj_set_size(sub_label, text_w > 1 ? text_w : 1, line);
  lv_obj_set_pos(sub_label, text_x, row_height() / 2);
  pile->sub[slot] = sub_label;
}

// Row `slot` of `pile` for g_items[slot].
void build_row(Pile* pile, uint8_t slot, bool content) {
  const Item& item = g_items[slot];
  Timer timer{};
  Message message{};
  uint32_t left = 0;
  const bool found = item.timer ? voice_timers::timerAt(item.index, &timer, &left)
                                : panel_messages::at(item.index, &message);
  fill_row(pile, slot, content, item, found, timer, message, left);
}

// Every built row where the turn `front` puts it (the mockup's drawStack):
// row i is `d` rows behind the front; the first two behind peek out, lower,
// narrower and darker, their content fading; a row before the front leaves
// upwards.
void lay_out(Pile* pile, float front) {
  const int n = g_count;
  float behind[kMaxItems];
  for (uint8_t i = 0; i < pile->built; ++i) {
    const float d = head_stack_math::behind(i, front, n);
    behind[i] = d;
    lv_obj_t* row = pile->rows[i];
    if (!row) continue;
    const bool hidden = head_stack_math::hidden(d);
    if (hidden != lv_obj_has_flag(row, LV_OBJ_FLAG_HIDDEN)) {
      if (hidden) lv_obj_add_flag(row, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_remove_flag(row, LV_OBJ_FLAG_HIDDEN);
    }
    if (hidden) continue;
    const float k = head_stack_math::step(d);
    const int inset = static_cast<int>(lroundf(kStepX * k));
    const int y = d < 0 ? static_cast<int>(lroundf(d * leave_y())) : static_cast<int>(lroundf(kStepY * k));
    lv_obj_set_pos(row, inset, pile->top + y);
    lv_obj_set_width(row, pile->width - 2 * inset);
    const uint32_t color = k > 0 ? darker(pile->color[i], k) : pile->color[i];
    if (color != pile->shown[i]) {
      pile->shown[i] = color;
      lv_obj_set_style_bg_color(row, lv_color_hex(color), 0);
      ui_surface_style::refresh_tile_border(row);
    }
    if (lv_obj_t* inner = pile->content[i]) {
      const float shown = head_stack_math::content_shown(d);
      const lv_opa_t opa = shown <= 0 ? LV_OPA_TRANSP : static_cast<lv_opa_t>(lroundf(shown * LV_OPA_COVER));
      lv_obj_set_x(inner, -inset);
      if (opa == LV_OPA_TRANSP) {
        lv_obj_add_flag(inner, LV_OBJ_FLAG_HIDDEN);
      } else {
        lv_obj_remove_flag(inner, LV_OBJ_FLAG_HIDDEN);
        lv_obj_set_style_opa(inner, opa, 0);
      }
    }
  }
  // The front row on top, a leaving one over it, the others behind in order.
  uint8_t order[kMaxItems];
  for (uint8_t i = 0; i < pile->built; ++i) order[i] = i;
  const auto depth = [&behind](uint8_t i) { return behind[i] < 0 ? -1.0f + behind[i] : behind[i]; };
  for (uint8_t i = 1; i < pile->built; ++i) {
    const uint8_t moved = order[i];
    uint8_t at = i;
    while (at > 0 && depth(order[at - 1]) < depth(moved)) {
      order[at] = order[at - 1];
      --at;
    }
    order[at] = moved;
  }
  for (uint8_t place = 0; place < pile->built; ++place) {
    lv_obj_t* row = pile->rows[order[place]];
    if (row && lv_obj_get_index(row) != place) lv_obj_move_to_index(row, place);
  }
}

// The pile's rows: at rest the front one and the pills of the two behind it,
// live every row with its content.
void fill(Pile* pile, bool live) {
  lv_obj_clean(pile->box);
  memset(pile->rows, 0, sizeof(pile->rows));
  memset(pile->content, 0, sizeof(pile->content));
  memset(pile->disc, 0, sizeof(pile->disc));
  memset(pile->icon, 0, sizeof(pile->icon));
  memset(pile->sub, 0, sizeof(pile->sub));
  pile->built = live ? g_count : (g_count < 3 ? g_count : 3);
  for (uint8_t i = 0; i < pile->built; ++i) build_row(pile, i, live || i == 0);
  lay_out(pile, live ? g_front : 0);
}

void stop_glide() { lv_anim_delete(&g_glide, nullptr); }

void come_to_rest() {
  Pile* pile = g_live;
  g_live = nullptr;
  g_front = 0;
  g_touched_ms = 0;
  if (pile) fill(pile, false);
}

void glide_step(void*, int32_t value) {
  if (!g_live) return;
  g_front = g_glide.from + (g_glide.to - g_glide.from) * (static_cast<float>(value) / 1024.0f);
  lay_out(g_live, g_front);
}

void glide_done(lv_anim_t*) {
  if (!g_live) return;
  g_front = g_glide.to;
  // On its front again: the other rows go.
  if (g_glide.home) come_to_rest();
  else lay_out(g_live, g_front);
}

void glide(float to, uint32_t duration, bool home) {
  stop_glide();
  g_glide = {g_front, to, home};
  lv_anim_t anim;
  lv_anim_init(&anim);
  lv_anim_set_var(&anim, &g_glide);
  lv_anim_set_exec_cb(&anim, glide_step);
  lv_anim_set_values(&anim, 0, 1024);
  lv_anim_set_duration(&anim, duration);
  lv_anim_set_path_cb(&anim, home ? lv_anim_path_ease_in_out : lv_anim_path_ease_out);
  lv_anim_set_completed_cb(&anim, glide_done);
  lv_anim_start(&anim);
}

Pile* pile_of(lv_obj_t* box) {
  for (Pile* pile : g_piles) {
    if (pile && pile->box == box) return pile;
  }
  return nullptr;
}

// The front card under a finger is a pressed tile: the whole card and its
// circle in the tiles' pressed color (tone_color::pressed_card; user
// 2026-12-10: a pill around the pile was not it, and the circle has to go
// along). The cards behind stay as they are.
void show_press(Pile* pile, bool on) {
  if (!pile || !g_count) return;
  const int slot = g_live == pile ? head_stack_math::front_index(g_front, g_count) : 0;
  if (slot >= pile->built || !pile->rows[slot]) return;
  const uint32_t color = on ? tone_color::pressed_card(pile->color[slot]) : pile->color[slot];
  if (color != pile->shown[slot]) {
    pile->shown[slot] = color;
    lv_obj_set_style_bg_color(pile->rows[slot], lv_color_hex(color), 0);
    ui_surface_style::refresh_tile_border(pile->rows[slot]);
  }
  if (pile->disc[slot]) {
    const uint32_t disc = on ? tone_color::pressed_card(pile->disc_color[slot]) : pile->disc_color[slot];
    lv_obj_set_style_bg_color(pile->disc[slot], lv_color_hex(disc), 0);
  }
}

// The finger is off a turned pile: it comes to rest where the finger carried
// it (head_stack_math::rest_dragged); no flick runs on (user 2026-12-10,
// b774: still far too touchy).
void let_go(Pile* pile) {
  g_dragging = false;
  show_press(pile, false);
  if (!pile || g_live != pile) return;
  g_touched_ms = lv_tick_get();
  const float to = head_stack_math::rest_dragged(g_drag_front0, g_front);
  const float way = fabsf(to - g_front);
  // A calm turn (user 2026-12-09: 140-230 ms went by too fast): a whole row
  // takes half a second.
  glide(to, 240 + static_cast<uint32_t>(way > 1 ? 260 : way * 260), false);
}

// A tap opens the status card; a drag turns the pile.
void box_event(lv_event_t* event) {
  lv_obj_t* box = static_cast<lv_obj_t*>(lv_event_get_current_target(event));
  const lv_event_code_t code = lv_event_get_code(event);
  Pile* pile = pile_of(box);
  if (code == LV_EVENT_DELETE) {
    if (pile == g_live) {
      stop_glide();
      g_live = nullptr;
      g_front = 0;
      g_dragging = false;
    }
    for (Pile*& slot : g_piles) {
      if (slot != pile || !pile) continue;
      lv_free(pile);
      slot = nullptr;
    }
    return;
  }
  if (!pile) return;
  lv_indev_t* input = lv_indev_active();
  lv_point_t now{};
  if (input) lv_indev_get_point(input, &now);
  if (code == LV_EVENT_PRESSED) {
    stop_glide();
    // Another pile was turned (on a page left since): it rests first.
    if (g_live && g_live != pile) come_to_rest();
    g_dragging = true;
    g_drag_from_y = now.y;
    g_drag_moved = 0;
    g_drag_front0 = g_live == pile ? roundf(g_front) : 0;
    show_press(pile, true);
    return;
  }
  if (!g_dragging) return;
  if (code == LV_EVENT_PRESSING) {
    const int32_t away = now.y > g_drag_from_y ? now.y - g_drag_from_y : g_drag_from_y - now.y;
    if (away > g_drag_moved) g_drag_moved = away;
    if (g_count < 2 || g_drag_moved < turn_start()) return;
    // A turning pile is no press any more (user 2026-12-10: the press pill
    // stayed behind the moving cards).
    show_press(pile, false);
    if (g_live != pile) {
      g_live = pile;
      g_front = 0;
      fill(pile, true);
    }
    // The pile follows the finger, over as many rows as it goes. A row is
    // the way the leaving card goes (leave_y), so the card stays under the
    // finger (user 2026-12-09, V2: by the row's height it ran 1.44 times as
    // fast as the finger).
    g_front = g_drag_front0 + head_stack_math::dragged_rows(g_drag_from_y - now.y, turn_start(), leave_y());
    lay_out(pile, g_front);
    return;
  }
  if (code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST) return;
  g_dragging = false;
  show_press(pile, false);
  if (code == LV_EVENT_RELEASED && g_drag_moved < turn_start()) {
    if (g_live == pile) {
      g_front = roundf(g_front);
      lay_out(pile, g_front);
      g_touched_ms = lv_tick_get();
    }
    status_menu::open(status_menu::Tab::Status);
    return;
  }
  let_go(pile);
}

// The mockup's shake: the icon swings out and back within 0.9 s.
int32_t shake_angle(int32_t t_ms) {
  static const int16_t kAt[] = {0, 108, 252, 396, 540, 684, 810, 900};
  static const int16_t kAngle[] = {0, 220, -200, 160, -120, 70, -30, 0};
  for (size_t i = 1; i < sizeof(kAt) / sizeof(kAt[0]); ++i) {
    if (t_ms > kAt[i]) continue;
    return kAngle[i - 1] + (kAngle[i] - kAngle[i - 1]) * (t_ms - kAt[i - 1]) / (kAt[i] - kAt[i - 1]);
  }
  return 0;
}

void shake_step(void* obj, int32_t t_ms) {
  lv_obj_set_style_transform_rotation(static_cast<lv_obj_t*>(obj), shake_angle(t_ms), 0);
}

void shake() {
  for (Pile* pile : g_piles) {
    if (!pile || !pile->built || !lv_obj_is_visible(pile->box)) continue;
    const uint8_t front = pile == g_live ? static_cast<uint8_t>(head_stack_math::front_index(g_front, g_count)) : 0;
    lv_obj_t* icon = front < kMaxItems ? pile->icon[front] : nullptr;
    if (!icon) continue;
    lv_obj_set_style_transform_pivot_x(icon, LV_PCT(50), 0);
    lv_obj_set_style_transform_pivot_y(icon, LV_PCT(50), 0);
    lv_anim_t anim;
    lv_anim_init(&anim);
    lv_anim_set_var(&anim, icon);
    lv_anim_set_exec_cb(&anim, shake_step);
    lv_anim_set_values(&anim, 0, kShakeMs);
    lv_anim_set_duration(&anim, kShakeMs);
    lv_anim_start(&anim);
  }
}

// The second lines, where they changed.
void refresh_texts() {
  for (Pile* pile : g_piles) {
    if (!pile) continue;
    for (uint8_t i = 0; i < pile->built && i < g_count; ++i) {
      if (!pile->sub[i]) continue;
      char text[32];
      if (!sub_text(g_items[i], text, sizeof(text))) continue;
      if (strcmp(lv_label_get_text(pile->sub[i]), text) != 0) lv_label_set_text(pile->sub[i], text);
    }
  }
}

}  // namespace

// One rule on every panel (user 2026-12-10: a fixed width left the page's
// name 81 px on a 720 px head, "Sonstiges" fell to the smallest font): the
// pile takes the room behind the name, at most its full width; its smallest
// width is what ends the name's room (home_bar.cpp).
int row_px() { return row_height(); }

int full_width() { return s(360); }

lv_obj_t* message_row(lv_obj_t* parent, int row_width, const panel_message::Message& message) {
  if (!parent || row_width < 1) return nullptr;
  // A pile of its own on the stack: fill_row only needs where to build.
  Pile single{};
  single.box = parent;
  single.width = row_width;
  fill_row(&single, 0, true, Item{false, 0}, true, Timer{}, message, 0);
  return single.rows[0];
}

int badge_overhang() { return s(6); }

lv_obj_t* count_badge(lv_obj_t* parent, int right, int top, uint8_t count) {
  // One entry needs no number (user 2026-12-16: a lone "1" looked odd).
  if (!parent || count < 2) return nullptr;
  const lv_font_t* font = settings_style::small_font();
  char text[8];
  snprintf(text, sizeof(text), "%u", static_cast<unsigned>(count));
  lv_point_t size{};
  lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  const int height = LV_MAX(s(28), lv_font_get_line_height(font));
  const int badge_w = LV_MAX(height, size.x + height / 2);
  lv_obj_t* badge = plain(parent);
  lv_obj_set_size(badge, badge_w, height);
  lv_obj_set_pos(badge, right + badge_overhang() - badge_w, top - badge_overhang());
  lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(badge, lv_color_hex(kBadgeRed), 0);
  lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
  lv_obj_center(text_label(badge, font, 0xFFFFFF, text));
  return badge;
}

uint8_t count() {
  collect();
  return g_count;
}

int width(int room) {
  if (!g_count) return 0;
  const int fits = room - s(12);
  return fits > s(360) ? s(360) : (fits < s(150) ? s(150) : fits);
}

int build(lv_obj_t* bar, int right, int nav_end, int center_y, uint32_t base) {
  // The first head after a change of the list counts it.
  collect();
  g_signature = signature();
  g_signature_set = true;
  if (!bar || !g_count) return right;
  Pile** free_slot = nullptr;
  for (Pile*& slot : g_piles) {
    if (!slot && !free_slot) free_slot = &slot;
  }
  Pile* pile = free_slot ? static_cast<Pile*>(lv_malloc_zeroed(sizeof(Pile))) : nullptr;
  if (!pile) {
    Serial.println("[HeadStack] No free pile slot");
    return right;
  }
  *free_slot = pile;
  const int pile_w = width(right - nav_end);
  const int mid = (grid_layout::screen_w() - pile_w) / 2;
  const int x = mid >= nav_end + s(16) && mid + pile_w <= right ? mid : right - pile_w;
  // With rows behind it the pile is as high as three steps; its middle stays
  // on the head's line.
  const int peek = g_count > 1 ? 2 * kStepY : 0;
  const int top = center_y - (row_height() + peek) / 2;
  pile->base = base;
  pile->width = pile_w;
  // From the screen's top, so a row that leaves upwards is seen leaving.
  pile->top = top;
  pile->box = plain(bar);
  lv_obj_set_pos(pile->box, x, 0);
  lv_obj_set_size(pile->box, pile_w, top + row_height() + peek);
  // Its own touch: a drag on it turns the pile, never the page
  // (ui_manager.cpp leaves an object without gesture bubbling alone).
  lv_obj_add_flag(pile->box, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(pile->box, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_GESTURE_BUBBLE | LV_OBJ_FLAG_SCROLL_CHAIN));
  lv_obj_add_event_cb(pile->box, box_event, LV_EVENT_PRESSED, nullptr);
  lv_obj_add_event_cb(pile->box, box_event, LV_EVENT_PRESSING, nullptr);
  lv_obj_add_event_cb(pile->box, box_event, LV_EVENT_RELEASED, nullptr);
  lv_obj_add_event_cb(pile->box, box_event, LV_EVENT_PRESS_LOST, nullptr);
  lv_obj_add_event_cb(pile->box, box_event, LV_EVENT_DELETE, nullptr);
  fill(pile, false);

  // The count at the pile's upper right corner, for a single one too (user
  // 2026-12-10: so that one message reads as a message).
  count_badge(bar, x + pile_w, top, g_count);
  return x;
}

void service() {
  const uint32_t now = millis();
  if (now - g_tick_ms < kTickMs) return;
  g_tick_ms = now;
  // Only the head bar layout has heads.
  if (!grid_layout::head_bar()) return;
  if (!g_dragging) {
    collect();
    if (!g_signature_set || signature() != g_signature) {
      tiles_rebuild_heads(false);
      // Without a head on screen nothing was built: do not ask again.
      g_signature = signature();
      g_signature_set = true;
      return;
    }
  }
  refresh_texts();
  if (g_dragging) return;
  if (g_live && g_touched_ms && lv_tick_elaps(g_touched_ms) >= kReturnAfterMs && !lv_anim_get(&g_glide, nullptr)) {
    g_touched_ms = 0;
    // The nearest full turn, which is the front.
    const float home = head_stack_math::home(g_front, g_count);
    const float way = fabsf(home - g_front);
    glide(home, kReturnRowMs + static_cast<uint32_t>(way * kReturnRowMs), true);
  }
  // How often, and whether at all: the Web Admin's Notifications page.
  const uint32_t shake_every = message_settings::shakeEveryMs();
  // A message that just came: the pile goes to its front, where the newest
  // is, and shakes at once (user 2026-12-10: the first shake came only after
  // the interval, and on whatever row was in front).
  const uint8_t unseen = panel_messages::unseenCount();
  const bool came = unseen > g_unseen;
  g_unseen = unseen;
  if (came && configManager.getConfig().head_messages) {
    if (g_live) {
      stop_glide();
      come_to_rest();
    }
    if (shake_every) {
      g_shake_ms = now;
      shake();
      return;
    }
  }
  if (shake_every && unseen && configManager.getConfig().head_messages) {
    if (now - g_shake_ms >= shake_every) {
      g_shake_ms = now;
      shake();
    }
  } else {
    g_shake_ms = now;
  }
}

void card_closed() { panel_messages::markAllSeen(); }

bool contains(lv_obj_t* object) {
  for (; object; object = lv_obj_get_parent(object)) {
    for (Pile* pile : g_piles) {
      if (pile && pile->box == object) return true;
    }
  }
  return false;
}

void cancel_touch() {
  if (!g_dragging) return;
  for (Pile* pile : g_piles) {
    if (pile) show_press(pile, false);
  }
  let_go(g_live);
}

}  // namespace head_stack
