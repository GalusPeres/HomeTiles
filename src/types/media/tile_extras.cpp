#include "src/types/media/tile_extras.h"

#include <Arduino.h>

#include <algorithm>

#include "src/devices/device.h"
#include "src/fonts/ui_fonts.h"
#include "src/network/mqtt/mqtt_handlers.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/tiles/runtime/tile_icon_disc.h"
#include "src/tiles/runtime/tile_icon_source.h"
#include "src/tiles/runtime/tile_renderer_shared.h"
#include "src/types/media/controls.h"
#include "src/types/media/tile_layout.h"
#include "src/types/media/volume_curve.h"
#include "src/ui/popups/popup_layout.h"
#include "src/ui/shared/slider_follow.h"
#include "src/ui/shared/tone_color.h"
#include "src/ui/shared/ui_theme.h"

namespace media_tile_extras {
namespace {

// The box closes this long after the last touch (user 2026-12-11).
constexpr uint32_t kCloseAfterMs = 10000;
// How often an open box checks that time and that its tile is still shown
// (user 2026-12-11 on b799: it stayed open over a page or folder change).
constexpr uint32_t kCheckMs = 250;
// A volume let go stays until Home Assistant reports it, at most this long
// (the popup's kVolumeHoldMs).
constexpr uint32_t kVolumeHoldMs = 5000;
// The bar's steps: the curve (volume_curve.h) gives 0..30 % two thirds of it.
constexpr int32_t kVolumeSteps = 1000;

enum class Open : uint8_t { None, Volume, More };
enum Item : uint8_t { kPower, kStop, kShuffle, kRepeat, kItemCount };

struct Extras {
  lv_obj_t* card = nullptr;
  lv_obj_t* icon_label = nullptr;     // the tile's icon (its color)
  lv_obj_t* volume_button = nullptr;  // in the row
  lv_obj_t* more_button = nullptr;    // in the row
  lv_obj_t* box = nullptr;            // the open box, null while closed
  lv_obj_t* opener = nullptr;         // its speaker or dots in its corner
  // Over the rest of the tile while a box is open: a tap there only closes
  // the box, without the tile's press (user 2026-12-11 on b799: it looked
  // like the popup opening).
  lv_obj_t* shield = nullptr;
  // A box closed from one of its own events: hidden, deleted after that
  // event (delete_dying_cb; cancelled when the card goes first).
  lv_obj_t* dying_box = nullptr;
  lv_obj_t* dying_shield = nullptr;
  lv_obj_t* slider = nullptr;         // the volume box's bar
  lv_obj_t* number = nullptr;
  lv_obj_t* items[kItemCount] = {};   // the more box's buttons
  uint8_t items_shown = 0;            // their bits when the box was built
  lv_timer_t* timer = nullptr;
  uint32_t touched_ms = 0;            // the box's last touch
  Open open = Open::None;
  String entity_id;
  // The last report.
  String state;
  bool has_features = false;
  uint32_t features = 0;
  bool has_volume = false;
  float volume = 0.0f;
  bool muted = false;
  bool has_shuffle = false;
  bool shuffle = false;
  String repeat;
  bool dragging = false;
  int hold_pct = -1;
  uint32_t hold_since_ms = 0;
};

// The tile's geometry in card pixels: the buttons' distance to the card's
// edge (`side`, the cover's left edge), the box's distance (half of it), the
// transport row's bottom.
struct Geometry {
  int card_w, card_h, pad_l, pad_t, button, side, off, row_bottom, pad_y;
};

Geometry geometry(lv_obj_t* card) {
  Geometry g{};
  lv_obj_update_layout(card);
  g.card_w = lv_obj_get_width(card);
  g.card_h = lv_obj_get_height(card);
  g.pad_l = lv_obj_get_style_pad_left(card, LV_PART_MAIN);
  g.pad_t = lv_obj_get_style_pad_top(card, LV_PART_MAIN);
  const int pad_b = lv_obj_get_style_pad_bottom(card, LV_PART_MAIN);
  g.button = media_tile::kControlButtonSize;
  g.side = g.pad_l + media_tile::kCoverLeft;
  g.off = g.side / 2;
  g.row_bottom = g.card_h - pad_b + media_tile::kControlBottomOffset;
  // The row centred in the box, the box `off` above the card's bottom.
  g.pad_y = std::max(0, (g.card_h - g.off) - g.row_bottom);
  return g;
}

bool off_state(const Extras* ex) { return media_controls::is_off(ex->state.c_str()); }
bool unavailable(const Extras* ex) { return ex->state.equalsIgnoreCase("unavailable"); }

// The more box's buttons the player offers in its state, as bits of Item:
// on/off and stop like the popup's menu, shuffle and repeat like its row.
uint8_t offered_items(const Extras* ex) {
  const media_controls::Shown shown = media_controls::shown(ex->state.c_str(), ex->has_features, ex->features);
  uint8_t bits = 0;
  if (media_controls::power(ex->state.c_str(), ex->has_features, ex->features) != media_controls::Power::None) {
    bits |= 1u << kPower;
  }
  if (shown.stop) bits |= 1u << kStop;
  if (shown.shuffle && ex->has_shuffle) bits |= 1u << kShuffle;
  if (shown.repeat && ex->repeat.length()) bits |= 1u << kRepeat;
  return bits;
}

bool volume_offered(const Extras* ex) {
  return !off_state(ex) && ex->has_volume && media_controls::sets_volume(ex->has_features, ex->features);
}

int volume_pct(const Extras* ex) {
  const int pct = static_cast<int>(ex->volume * 100.0f + 0.5f);
  return pct < 0 ? 0 : (pct > 100 ? 100 : pct);
}

// The popup's speaker icon for a volume (media_popup volume_icon_for_bucket),
// by the knob's place on the bar (volume_curve::icon_level).
const char* volume_icon(int pct, bool muted) {
  switch (volume_curve::icon_level(pct, muted)) {
    case 1: return "volume-low";
    case 2: return "volume-medium";
    case 3: return "volume-high";
    default: return "volume-off";
  }
}

void set_shown(lv_obj_t* obj, bool shown) {
  if (!obj || lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN) == !shown) return;
  if (shown) lv_obj_remove_flag(obj, LV_OBJ_FLAG_HIDDEN);
  else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

void set_icon(lv_obj_t* btn, const char* name) {
  lv_obj_t* label = btn ? lv_obj_get_child(btn, 0) : nullptr;
  if (!label) return;
  const String glyph = getMdiChar(name);
  if (strcmp(lv_label_get_text(label), glyph.c_str()) != 0) lv_label_set_text(label, glyph.c_str());
}

// A round button like the tile's previous and next (renderer.cpp
// create_media_control_button): the icon alone, the control fill only while
// pressed (tile_icon_source::refresh_controls).
lv_obj_t* round_button(lv_obj_t* parent, const char* icon) {
  lv_obj_t* btn = lv_button_create(parent);
  if (!btn) return nullptr;
  lv_obj_set_size(btn, media_tile::kControlButtonSize, media_tile::kControlButtonSize);
  lv_obj_set_style_opa(btn, LV_OPA_30, LV_PART_MAIN | LV_STATE_DISABLED);
  lv_obj_set_style_bg_color(btn, lv_color_black(), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, LV_PART_MAIN | LV_STATE_DEFAULT);
  tile_icon_disc::mark_control(btn);
  lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(btn, 0, 0);
  lv_obj_set_style_shadow_width(btn, 0, 0);
  lv_obj_set_style_pad_all(btn, 0, 0);
  lv_obj_remove_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(btn, LV_OBJ_FLAG_IGNORE_LAYOUT);
  disable_pressed_button_animation(btn);
  lv_obj_t* label = lv_label_create(btn);
  if (label) {
    set_label_style(label, lv_color_hex(ui_theme::icon()), FONT_MDI_ICONS);
    lv_label_set_text(label, getMdiChar(icon).c_str());
    lv_obj_center(label);
    lv_obj_remove_flag(label, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(label, LV_OBJ_FLAG_EVENT_BUBBLE);
  }
  return btn;
}

void close_box(Extras* ex, bool from_inside = false);
void open_box(Extras* ex, Open which);

void restart_timer(Extras* ex) {
  if (ex) ex->touched_ms = lv_tick_get();
}

void timer_cb(lv_timer_t* timer) {
  Extras* ex = static_cast<Extras*>(lv_timer_get_user_data(timer));
  if (!ex || !ex->card) return;
  // Its page or folder was left (hidden, or turned out of sight): closed.
  if (!lv_obj_is_visible(ex->card)) {
    close_box(ex);
    return;
  }
  if (!ex->dragging && lv_tick_elaps(ex->touched_ms) >= kCloseAfterMs) close_box(ex);
}

void box_touch_cb(lv_event_t* e) { restart_timer(static_cast<Extras*>(lv_event_get_user_data(e))); }

// The tile's icon color (its icon label), the popup's MediaColors::icon
// (renderer.cpp passes the same label's color as init.icon_color).
uint32_t icon_color_of(const Extras* ex) {
  if (!ex->icon_label) return ui_theme::icon();
  return lv_color_to_u32(lv_obj_get_style_text_color(ex->icon_label, LV_PART_MAIN)) & 0xFFFFFF;
}

// Shuffle and repeat like the popup (style_toggle, user 2026-12-11 on b801:
// "färbt sich nicht ein wie im Popup"): on in the tile's icon color with a
// dot in it under the icon, off the icon in the secondary color.
void paint_toggles(Extras* ex) {
  const bool repeat_on = ex->repeat.length() && !ex->repeat.equalsIgnoreCase("off");
  const bool on[2] = {ex->shuffle, repeat_on};
  lv_obj_t* const toggles[2] = {ex->items[kShuffle], ex->items[kRepeat]};
  const lv_color_t icon = lv_color_hex(icon_color_of(ex));
  for (int i = 0; i < 2; ++i) {
    lv_obj_t* btn = toggles[i];
    if (!btn) continue;
    lv_obj_t* label = lv_obj_get_child(btn, 0);
    if (label) lv_obj_set_style_text_color(label, on[i] ? icon : lv_color_hex(ui_theme::text_secondary()), 0);
    lv_obj_t* dot = lv_obj_get_child(btn, 1);
    if (dot) lv_obj_set_style_bg_color(dot, icon, 0);
    set_shown(dot, on[i]);
  }
  set_icon(ex->items[kRepeat], ex->repeat.equalsIgnoreCase("one") ? "repeat-once" : "repeat");
}

void add_toggle_dot(lv_obj_t* btn) {
  const int size = popup_layout::scale(6);
  lv_obj_t* dot = lv_obj_create(btn);
  lv_obj_remove_style_all(dot);
  lv_obj_set_size(dot, size, size);
  lv_obj_set_style_radius(dot, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(dot, lv_color_hex(ui_theme::icon()), 0);
  lv_obj_set_style_bg_opa(dot, LV_OPA_COVER, 0);
  // The popup's dot 28 px under a 78 px button's middle, scaled to this one.
  lv_obj_align(dot, LV_ALIGN_CENTER, 0, media_tile::kControlButtonSize * 28 / 78);
  lv_obj_remove_flag(dot, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(dot, LV_OBJ_FLAG_HIDDEN);
}

void show_volume(Extras* ex) {
  if (!ex->slider || ex->dragging) return;
  const int pct = volume_pct(ex);
  // The knob stays where the finger left it while that place shows this
  // percent (the popup's set_volume_widgets).
  const float shown = static_cast<float>(lv_slider_get_value(ex->slider)) / kVolumeSteps;
  if (!ex->muted && volume_curve::percent_at(shown) == pct) return;
  lv_slider_set_value(ex->slider,
                      static_cast<int32_t>(volume_curve::position_of(ex->muted ? 0.0f : pct / 100.0f) * kVolumeSteps +
                                           0.5f),
                      LV_ANIM_OFF);
}

void show_number(Extras* ex, int pct) {
  if (!ex->number) return;
  char text[8];
  snprintf(text, sizeof(text), "%d%%", pct);
  if (strcmp(lv_label_get_text(ex->number), text) != 0) lv_label_set_text(ex->number, text);
}

// The row's speaker and, while its box is open, the box's.
void show_speaker(Extras* ex, int pct, bool muted) {
  const char* icon = volume_icon(pct, muted);
  set_icon(ex->volume_button, icon);
  if (ex->open == Open::Volume) set_icon(ex->opener, icon);
}

void slider_cb(lv_event_t* e) {
  Extras* ex = static_cast<Extras*>(lv_event_get_user_data(e));
  if (!ex || !ex->slider) return;
  const lv_event_code_t code = lv_event_get_code(e);
  restart_timer(ex);
  if (code == LV_EVENT_PRESSED) return;
  const bool released = code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST;
  const float position = static_cast<float>(lv_slider_get_value(ex->slider)) / kVolumeSteps;
  const int pct = volume_curve::percent_at(position);
  ex->dragging = !released;
  show_number(ex, pct);
  // The speaker follows the knob like the popup's (user 2026-12-11 on b801).
  show_speaker(ex, pct, false);
  if (!released) return;
  ex->hold_pct = pct;
  ex->hold_since_ms = millis();
  ex->volume = pct / 100.0f;
  ex->muted = false;
  mqttPublishMediaVolume(ex->entity_id.c_str(), pct / 100.0f);
}

void item_cb(lv_event_t* e) {
  if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
  Extras* ex = static_cast<Extras*>(lv_event_get_user_data(e));
  lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  if (!ex || !btn || unavailable(ex)) return;
  const ui_theme::SurfaceScope surface_scope = tile_surface::scope(ex->card);
  restart_timer(ex);
  if (btn == ex->items[kPower]) {
    mqttPublishMediaCommand(ex->entity_id.c_str(), off_state(ex) ? "turn_on" : "turn_off");
    close_box(ex, true);
  } else if (btn == ex->items[kStop]) {
    mqttPublishMediaCommand(ex->entity_id.c_str(), "stop");
    close_box(ex, true);
  } else if (btn == ex->items[kShuffle]) {
    if (mqttPublishMediaShuffle(ex->entity_id.c_str(), !ex->shuffle)) {
      ex->shuffle = !ex->shuffle;
      paint_toggles(ex);
    }
  } else if (btn == ex->items[kRepeat]) {
    // off -> all -> one -> off, like the popup and Home Assistant's card.
    const char* next = ex->repeat.equalsIgnoreCase("off") ? "all" : ex->repeat.equalsIgnoreCase("all") ? "one" : "off";
    if (mqttPublishMediaRepeat(ex->entity_id.c_str(), next)) {
      ex->repeat = next;
      paint_toggles(ex);
    }
  }
}

void opener_cb(lv_event_t* e) {
  if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
  close_box(static_cast<Extras*>(lv_event_get_user_data(e)), true);
}

// A tap on the tile beside the open box closes it.
void shield_cb(lv_event_t* e) {
  if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
  close_box(static_cast<Extras*>(lv_event_get_user_data(e)), true);
}

// The shield: a clear, clickable layer over the whole card under the box
// (children count from the card's content area). It has no pressed look.
lv_obj_t* make_shield(Extras* ex, const Geometry& g) {
  lv_obj_t* shield = lv_obj_create(ex->card);
  if (!shield) return nullptr;
  lv_obj_remove_style_all(shield);
  lv_obj_add_flag(shield, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_CLICKABLE));
  lv_obj_remove_flag(shield, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_pos(shield, -g.pad_l, -g.pad_t);
  lv_obj_set_size(shield, g.card_w, g.card_h);
  lv_obj_add_event_cb(shield, shield_cb, LV_EVENT_CLICKED, ex);
  return shield;
}

lv_obj_t* make_box(Extras* ex, const Geometry& g) {
  lv_obj_t* box = lv_obj_create(ex->card);
  if (!box) return nullptr;
  lv_obj_remove_style_all(box);
  lv_obj_add_flag(box, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_IGNORE_LAYOUT | LV_OBJ_FLAG_CLICKABLE));
  lv_obj_remove_flag(box, LV_OBJ_FLAG_SCROLLABLE);
  // Children's places count from the card's content area.
  lv_obj_set_pos(box, g.off - g.pad_l, g.row_bottom - g.button - g.pad_y - g.pad_t);
  lv_obj_set_size(box, g.card_w - 2 * g.off, g.button + 2 * g.pad_y);
  const int radius = std::max<int>(0, lv_obj_get_style_radius(ex->card, LV_PART_MAIN) - g.off);
  lv_obj_set_style_radius(box, radius, 0);
  lv_obj_set_style_bg_color(box, lv_obj_get_style_bg_color(ex->card, LV_PART_MAIN), 0);
  lv_obj_set_style_bg_opa(box, LV_OPA_COVER, 0);
  popup_layout::apply_card_shadow(box);
  lv_obj_set_style_shadow_width(box, popup_layout::shadow_width_for(radius), 0);
  lv_obj_add_event_cb(box, box_touch_cb, LV_EVENT_PRESSED, ex);
  return box;
}

// A button in the box at the card's x (`x` in card pixels).
lv_obj_t* box_button(Extras* ex, const Geometry& g, int x, const char* icon) {
  lv_obj_t* btn = round_button(ex->box, icon);
  if (btn) lv_obj_set_pos(btn, x - g.off, g.pad_y);
  return btn;
}

void build_volume_box(Extras* ex, const Geometry& g) {
  // The speaker at its place in the row, without a circle at rest (user
  // 2026-12-11); it closes the box.
  lv_obj_t* opener = box_button(ex, g, g.side, volume_icon(volume_pct(ex), ex->muted));
  ex->opener = opener;
  if (opener) lv_obj_add_event_cb(opener, opener_cb, LV_EVENT_CLICKED, ex);
  // The popup's bar (media_popup make_slider): a track, a round cap at its
  // left end, the slider with the knob's radius as padding.
  const int gap = Device::kGridGap;
  const int number_x = g.card_w - g.side - g.button;
  const int bar_x = g.side + g.button + gap;
  const int bar_w = std::max(1, number_x - gap - bar_x);
  const int height = popup_layout::scale(16);
  const int knob = popup_layout::scale(36);
  const int mid = g.pad_y + g.button / 2;
  // The popup's bar colors (media_popup make_slider; user 2026-12-11 on
  // b799: "nicht so wie meine anderen Slider"): the track in the control
  // fill, the used part in the icon's color when the controls take its hue,
  // else in the icon role like the knob.
  const tone_color::Fill fill = tile_icon_source::control_fill(ex->card, false);
  const lv_color_t used = lv_color_hex(fill.tinted ? icon_color_of(ex) : ui_theme::icon());
  const lv_color_t knob_color = lv_color_hex(ui_theme::icon());
  lv_obj_t* track = lv_obj_create(ex->box);
  lv_obj_remove_style_all(track);
  lv_obj_set_pos(track, bar_x - g.off, mid - height / 2);
  lv_obj_set_size(track, bar_w, height);
  lv_obj_set_style_radius(track, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(track, lv_color_hex(fill.control_color), 0);
  lv_obj_set_style_bg_opa(track, fill.control_opa, 0);
  lv_obj_remove_flag(track, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_t* cap = lv_obj_create(ex->box);
  lv_obj_remove_style_all(cap);
  lv_obj_set_pos(cap, bar_x - g.off, mid - height / 2);
  lv_obj_set_size(cap, knob, height);
  lv_obj_set_style_radius(cap, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(cap, used, 0);
  lv_obj_set_style_bg_opa(cap, LV_OPA_COVER, 0);
  lv_obj_remove_flag(cap, LV_OBJ_FLAG_CLICKABLE);
  ex->slider = lv_slider_create(ex->box);
  lv_obj_remove_style_all(ex->slider);
  lv_obj_set_pos(ex->slider, bar_x - g.off, mid - height / 2);
  lv_obj_set_size(ex->slider, bar_w, height);
  lv_obj_set_style_pad_left(ex->slider, knob / 2, LV_PART_MAIN);
  lv_obj_set_style_pad_right(ex->slider, knob / 2, LV_PART_MAIN);
  lv_slider_set_range(ex->slider, 0, kVolumeSteps);
  lv_obj_set_style_bg_color(ex->slider, used, LV_PART_INDICATOR);
  lv_obj_set_style_bg_opa(ex->slider, LV_OPA_COVER, LV_PART_INDICATOR);
  lv_obj_set_style_radius(ex->slider, LV_RADIUS_CIRCLE, LV_PART_INDICATOR);
  lv_obj_set_style_pad_all(ex->slider, (knob - height) / 2, LV_PART_KNOB);
  lv_obj_set_style_bg_color(ex->slider, knob_color, LV_PART_KNOB);
  lv_obj_set_style_bg_opa(ex->slider, LV_OPA_COVER, LV_PART_KNOB);
  lv_obj_set_style_radius(ex->slider, LV_RADIUS_CIRCLE, LV_PART_KNOB);
  lv_obj_set_ext_click_area(ex->slider, popup_layout::scale(20));
  lv_obj_remove_flag(ex->slider, LV_OBJ_FLAG_SCROLLABLE);
  slider_follow::attach(ex->slider);
  for (lv_event_code_t code : {LV_EVENT_PRESSED, LV_EVENT_VALUE_CHANGED, LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST}) {
    lv_obj_add_event_cb(ex->slider, slider_cb, code, ex);
  }
  // The number in its column, centred like the popup's.
  ex->number = lv_label_create(ex->box);
  set_label_style(ex->number, lv_color_hex(ui_theme::text_secondary()), popup_layout::font20());
  lv_obj_set_width(ex->number, g.button);
  lv_obj_set_style_text_align(ex->number, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_pos(ex->number, number_x - g.off, mid - lv_font_get_line_height(popup_layout::font20()) / 2);
  lv_obj_remove_flag(ex->number, LV_OBJ_FLAG_CLICKABLE);
  show_volume(ex);
  show_number(ex, volume_pct(ex));
}

void build_more_box(Extras* ex, const Geometry& g) {
  // The dots at their place in the row, without a circle at rest; they close
  // the box.
  lv_obj_t* opener = box_button(ex, g, g.card_w - g.side - g.button, "dots-horizontal");
  ex->opener = opener;
  if (opener) lv_obj_add_event_cb(opener, opener_cb, LV_EVENT_CLICKED, ex);
  // What the player offers, spread evenly from the left edge to the dots
  // (the popup menu's bottom row).
  static const char* const kIcons[kItemCount] = {"power-standby", "stop", "shuffle-variant", "repeat"};
  ex->items_shown = offered_items(ex);
  int count = 0;
  for (int i = 0; i < kItemCount; ++i) count += (ex->items_shown >> i) & 1;
  const int span = g.card_w - 2 * g.side - g.button;
  int k = 0;
  for (int i = 0; i < kItemCount; ++i) {
    if (!((ex->items_shown >> i) & 1)) continue;
    lv_obj_t* btn = box_button(ex, g, g.side + (count ? span * k / count : 0), kIcons[i]);
    ++k;
    if (!btn) continue;
    if (i == kShuffle || i == kRepeat) add_toggle_dot(btn);
    lv_obj_add_event_cb(btn, item_cb, LV_EVENT_CLICKED, ex);
    ex->items[i] = btn;
  }
  paint_toggles(ex);
}

void delete_dying(Extras* ex) {
  for (lv_obj_t** obj : {&ex->dying_box, &ex->dying_shield}) {
    if (*obj) lv_obj_delete(*obj);
    *obj = nullptr;
  }
}

void delete_dying_cb(void* data) {
  if (data) delete_dying(static_cast<Extras*>(data));
}

// Closes the open box and its shield; from one of their own events they are
// hidden now and deleted right after.
void close_box(Extras* ex, bool from_inside) {
  if (!ex) return;
  if (ex->timer) {
    lv_timer_delete(ex->timer);
    ex->timer = nullptr;
  }
  if (ex->dying_box || ex->dying_shield) {
    lv_async_call_cancel(delete_dying_cb, ex);
    delete_dying(ex);
  }
  if (ex->box || ex->shield) {
    if (from_inside) {
      for (lv_obj_t* obj : {ex->box, ex->shield}) {
        if (obj) lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
      }
      ex->dying_box = ex->box;
      ex->dying_shield = ex->shield;
      lv_async_call(delete_dying_cb, ex);
    } else {
      for (lv_obj_t* obj : {ex->box, ex->shield}) {
        if (obj) lv_obj_delete(obj);
      }
    }
  }
  ex->box = ex->shield = ex->opener = ex->slider = ex->number = nullptr;
  for (lv_obj_t*& item : ex->items) item = nullptr;
  ex->open = Open::None;
  ex->dragging = false;
}

void open_box(Extras* ex, Open which) {
  close_box(ex);
  if (!ex || !ex->card || which == Open::None) return;
  // The tile's surface (a filled tile's controls are white).
  const ui_theme::SurfaceScope surface_scope = tile_surface::scope(ex->card);
  const Geometry g = geometry(ex->card);
  ex->shield = make_shield(ex, g);
  ex->box = make_box(ex, g);
  if (!ex->box) {
    close_box(ex);
    return;
  }
  ex->open = which;
  if (which == Open::Volume) build_volume_box(ex, g);
  else build_more_box(ex, g);
  // The box's buttons take the tile's press fill like the row's (user
  // 2026-12-11 on b799: no press showed on the opener).
  tile_icon_source::refresh_controls(ex->card);
  ex->touched_ms = lv_tick_get();
  ex->timer = lv_timer_create(timer_cb, kCheckMs, ex);
}

// Its buttons act on every tap, short or long (user 2026-12-11 on b799: a
// longer touch did nothing).
void row_cb(lv_event_t* e) {
  if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
  Extras* ex = static_cast<Extras*>(lv_event_get_user_data(e));
  lv_obj_t* btn = static_cast<lv_obj_t*>(lv_event_get_current_target(e));
  if (!ex || !btn || lv_obj_has_state(btn, LV_STATE_DISABLED)) return;
  open_box(ex, btn == ex->volume_button ? Open::Volume : Open::More);
}

// The card's children (the boxes) go with it; its extras and their timer and
// pending delete here.
void card_delete_cb(lv_event_t* e) {
  Extras* ex = static_cast<Extras*>(lv_event_get_user_data(e));
  if (!ex) return;
  if (ex->timer) lv_timer_delete(ex->timer);
  if (ex->dying_box || ex->dying_shield) lv_async_call_cancel(delete_dying_cb, ex);
  delete ex;
}

lv_obj_t* row_button(Extras* ex, lv_align_t align, int x, const char* icon) {
  lv_obj_t* btn = round_button(ex->card, icon);
  if (!btn) return nullptr;
  lv_obj_align(btn, align, x, media_tile::kControlBottomOffset);
  lv_obj_add_flag(btn, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(btn, row_cb, LV_EVENT_CLICKED, ex);
  return btn;
}

// The tile's extras, the user data of the row buttons' handler.
Extras* extras_of(const MediaTileWidgets& widgets) {
  lv_obj_t* btn = widgets.volume_button ? widgets.volume_button : widgets.more_button;
  if (!btn) return nullptr;
  const uint32_t count = lv_obj_get_event_count(btn);
  for (uint32_t i = 0; i < count; ++i) {
    lv_event_dsc_t* dsc = lv_obj_get_event_dsc(btn, i);
    if (dsc && lv_event_dsc_get_cb(dsc) == row_cb) return static_cast<Extras*>(lv_event_dsc_get_user_data(dsc));
  }
  return nullptr;
}

}  // namespace

void build(lv_obj_t* card, const Tile& tile, MediaTileWidgets& widgets) {
  widgets.volume_button = widgets.more_button = nullptr;
  if (!card || !tile.sensor_entity.length()) return;
  const bool volume = mediaTileOption(tile, kMediaVolumeBit);
  const bool more = mediaTileOption(tile, kMediaMoreBit);
  if (!volume && !more) return;
  Extras* ex = new Extras();
  ex->card = card;
  ex->entity_id = tile.sensor_entity;
  ex->icon_label = widgets.icon_label;
  // On the cover's left edge and mirrored on the right.
  if (volume) ex->volume_button = row_button(ex, LV_ALIGN_BOTTOM_LEFT, media_tile::kCoverLeft, "volume-medium");
  if (more) ex->more_button = row_button(ex, LV_ALIGN_BOTTOM_RIGHT, -media_tile::kCoverLeft, "dots-horizontal");
  lv_obj_add_event_cb(card, card_delete_cb, LV_EVENT_DELETE, ex);
  widgets.volume_button = ex->volume_button;
  widgets.more_button = ex->more_button;
  // A narrow tile (2x2 on the 4B and 480x480): previous, play and next at
  // their usual distance would touch the corner buttons; all five spread
  // evenly from edge to edge instead (user 2026-12-11).
  lv_obj_update_layout(card);
  const int step = (lv_obj_get_width(card) - 2 * media_tile::kEdge - media_tile::kControlButtonSize) / 4;
  if (step < media_tile::kControlSideOffset) {
    const struct {
      lv_obj_t* label;
      int sign;
    } sides[] = {{widgets.previous_label, -1}, {widgets.next_label, 1}};
    for (const auto& side : sides) {
      lv_obj_t* btn = side.label ? lv_obj_get_parent(side.label) : nullptr;
      if (btn) lv_obj_align(btn, LV_ALIGN_BOTTOM_MID, side.sign * step, media_tile::kControlBottomOffset);
    }
  }
}

void apply(const MediaTileWidgets& widgets, const Report& report) {
  Extras* ex = extras_of(widgets);
  if (!ex) return;
  const ui_theme::SurfaceScope surface_scope = tile_surface::scope(ex->card);
  ex->state = report.state ? report.state : "";
  ex->state.trim();
  ex->has_features = report.has_features;
  ex->features = report.features;
  ex->has_volume = report.has_volume;
  ex->muted = report.muted;
  ex->has_shuffle = report.has_shuffle;
  ex->shuffle = report.shuffle;
  ex->repeat = report.repeat ? report.repeat : "";
  // The volume let go stays until Home Assistant reports it.
  int pct = static_cast<int>(report.volume * 100.0f + 0.5f);
  if (ex->hold_pct >= 0 && pct != ex->hold_pct && millis() - ex->hold_since_ms < kVolumeHoldMs) {
    pct = ex->hold_pct;
  } else {
    ex->hold_pct = -1;
  }
  ex->volume = pct / 100.0f;

  const bool volume_shown = ex->volume_button && volume_offered(ex);
  const uint8_t items = offered_items(ex);
  const bool more_shown = ex->more_button && items != 0;
  set_shown(ex->volume_button, volume_shown);
  set_shown(ex->more_button, more_shown);
  if (!(ex->open == Open::Volume && ex->dragging)) show_speaker(ex, volume_pct(ex), ex->muted);
  for (lv_obj_t* btn : {ex->volume_button, ex->more_button}) {
    if (!btn || lv_obj_has_state(btn, LV_STATE_DISABLED) == unavailable(ex)) continue;
    if (unavailable(ex)) lv_obj_add_state(btn, LV_STATE_DISABLED);
    else lv_obj_remove_state(btn, LV_STATE_DISABLED);
  }

  // An open box follows the report, or closes when its buttons went away.
  if (ex->open == Open::Volume) {
    if (!volume_shown) close_box(ex);
    else if (!ex->dragging) {
      show_volume(ex);
      show_number(ex, volume_pct(ex));
    }
  } else if (ex->open == Open::More) {
    if (!more_shown) close_box(ex);
    else if (items != ex->items_shown) open_box(ex, Open::More);
    else paint_toggles(ex);
  }
}

}  // namespace media_tile_extras
