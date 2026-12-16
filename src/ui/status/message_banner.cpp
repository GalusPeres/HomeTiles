#include "src/ui/status/message_banner.h"

#include <Arduino.h>
#include <lvgl.h>

#include <string.h>

#include "src/core/config/config_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/tiles/config/grid_layout.h"
#include "src/core/power/power_manager.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/tiles/runtime/tile_renderer_shared.h"
#include "src/ui/assist/assist_card.h"
#include "src/ui/popups/camera/camera_popup.h"
#include "src/ui/popups/popup_layout.h"
#include "src/ui/shared/ui_surface_style.h"
#include "src/ui/shared/ui_theme.h"
#include "src/ui/status/message_settings.h"
#include "src/ui/tabs/settings/settings_style.h"
#include "src/ui/tabs/tiles/home_bar.h"
#include "src/ui/timers/timer_ui.h"

namespace message_banner {
namespace {

// A message that cannot show at once (a timer rings, Assist listens) waits
// this long for its turn before it is given up; it stays in the head pile.
constexpr uint32_t kWaitMs = 3000;
// It fades in and out on its place (user 2026-12-10: sliding down from the
// screen's edge and back up came slowly and unevenly over a camera popup).
constexpr uint32_t kFadeInMs = 200;
constexpr uint32_t kFadeOutMs = 300;

const i18n::Strings& tr() { return i18n::strings(configManager.getConfig().language); }

panel_message::Message g_message{};
bool g_wanted = false;
uint32_t g_wanted_ms = 0;

// The whole card's opacity, applied when it is drawn (LVGL carries it
// down the tree), without a layer of its own.
void set_opa(void* object, int32_t value) {
  lv_obj_set_style_opa(static_cast<lv_obj_t*>(object), static_cast<lv_opa_t>(value), 0);
}

void fade(lv_obj_t* box, int32_t to, uint32_t duration, lv_anim_path_cb_t path, lv_anim_completed_cb_t done) {
  lv_anim_t anim;
  lv_anim_init(&anim);
  lv_anim_set_var(&anim, box);
  lv_anim_set_exec_cb(&anim, set_opa);
  lv_anim_set_values(&anim, lv_obj_get_style_opa(box, LV_PART_MAIN), to);
  lv_anim_set_duration(&anim, duration);
  lv_anim_set_path_cb(&anim, path);
  if (done) lv_anim_set_completed_cb(&anim, done);
  lv_anim_start(&anim);
}

lv_obj_t* plain(lv_obj_t* parent) {
  lv_obj_t* obj = lv_obj_create(parent);
  if (!obj) return nullptr;
  lv_obj_remove_style_all(obj);
  lv_obj_remove_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  return obj;
}

// ---- The card in the middle -------------------------------------------

// The timer alert's and the Assist card's dim behind it.
constexpr lv_opa_t kBackdropOpa = LV_OPA_60;

lv_obj_t* g_card = nullptr;  // the dim, with the card on it
lv_obj_t* g_card_age = nullptr;
uint32_t g_card_shown_ms = 0;
uint32_t g_card_stay_ms = 0;
uint32_t g_card_age_ms = 0;
bool g_card_leaving = false;

void card_forget(lv_event_t* event) {
  if (lv_event_get_target(event) != g_card) return;
  g_card = nullptr;
  g_card_age = nullptr;
}

void card_gone(lv_anim_t* anim) {
  lv_obj_t* box = static_cast<lv_obj_t*>(anim->var);
  if (box == g_card) lv_obj_delete(box);
}

void card_leave() {
  if (!g_card || g_card_leaving) return;
  g_card_leaving = true;
  lv_anim_delete(g_card, set_opa);
  fade(g_card, LV_OPA_TRANSP, kFadeOutMs, lv_anim_path_ease_in, card_gone);
}

void card_tapped(lv_event_t*) { card_leave(); }

void card_drop() {
  if (!g_card) return;
  lv_anim_delete(g_card, set_opa);
  lv_obj_delete(g_card);
}

lv_obj_t* card_label(lv_obj_t* parent, const lv_font_t* font, uint32_t color, const char* text) {
  lv_obj_t* label = lv_label_create(parent);
  if (!label) return nullptr;
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
  lv_label_set_text(label, text ? text : "");
  return label;
}

void card_age_text(char* out, size_t size) {
  // The card counts on from the age the message came with.
  const uint32_t age = g_message.age_s + (millis() - g_card_shown_ms) / 1000U;
  panel_message::formatAge(age, tr().message_age_now, tr().message_age_minutes, tr().message_age_hours,
                           tr().message_age_days, out, size);
}

// The Assist card's size and head (assist_card.cpp show()): the circle, the
// title with the age under it, the line; the text in the answer's font in
// the middle of what is under it. The card grows with a longer text.
void card_build(uint32_t stay_ms) {
  card_drop();
  lv_obj_t* dim = plain(lv_layer_top());
  if (!dim) return;
  lv_obj_set_size(dim, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(dim, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(dim, kBackdropOpa, 0);
  lv_obj_add_flag(dim, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(dim, card_tapped, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(dim, card_forget, LV_EVENT_DELETE, nullptr);
  g_card = dim;
  g_card_age = nullptr;
  g_card_leaving = false;
  g_card_shown_ms = millis();
  g_card_age_ms = g_card_shown_ms;
  g_card_stay_ms = stay_ms;

  // Not clickable: a tap on the card reaches the dim and closes too.
  lv_obj_t* card = plain(dim);
  if (!card) {
    card_drop();
    return;
  }
  const home_bar::Geometry head = home_bar::geometry();
  const int frame = home_bar::nav_places().frame;
  const int band = head.disc + 2 * frame;
  const int screen_w = grid_layout::screen_w();
  const int screen_h = grid_layout::screen_h();
  int card_w = screen_w > screen_h ? popup_layout::scale(624) : screen_w * 5 / 6;
  if (card_w > screen_w - 2 * GRID_GAP) card_w = screen_w - 2 * GRID_GAP;
  const int pad = popup_layout::scale(11);
  const int inner_w = card_w - 2 * pad - 2 * popup_layout::scale(13);

  // The message's colors as in its row (head_stack.cpp fill_row): a filled
  // message fills the card, any other stands on the rows' surface.
  const uint32_t base = tileDefaultBgColor();
  const settings_style::Colors c = settings_style::colors(base);
  const settings_style::Tone tone = settings_style::tone(base, g_message.color);
  const bool tinted = g_message.has_color;
  const bool filled = g_message.fill && g_message.has_color;
  const uint32_t surface = filled ? settings_style::from_icon_card(base, g_message.color) : c.group;
  lv_obj_set_style_bg_color(card, lv_color_hex(surface), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, head.disc / 2 + frame, 0);
  ui_surface_style::apply_global_tile_border(card);

  lv_obj_t* disc = plain(card);
  lv_obj_set_size(disc, head.disc, head.disc);
  lv_obj_set_pos(disc, frame, frame);
  lv_obj_set_style_radius(disc, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(disc, lv_color_hex(tinted ? tone.disc : c.button), 0);
  lv_obj_set_style_bg_opa(disc, LV_OPA_COVER, 0);
  // An icon this panel does not know: the bell.
  const char* name = g_message.icon[0] && getMdiChar(g_message.icon).length() ? g_message.icon : "bell";
  lv_obj_t* icon = lv_label_create(disc);
  lv_label_set_text(icon, getMdiChar(name).c_str());
  if (FONT_MDI_ICONS) lv_obj_set_style_text_font(icon, FONT_MDI_ICONS, 0);
  lv_obj_set_style_text_color(icon, lv_color_hex(tinted ? tone.icon : ui_theme::text()), 0);
  lv_obj_center(icon);

  const lv_font_t* title_font = popup_layout::font24();
  const lv_font_t* small = popup_layout::font20();
  const int name_x = frame + head.disc + popup_layout::scale(16);
  const int name_w = LV_MAX(1, card_w - name_x - pad - popup_layout::scale(13));
  const int title_line = lv_font_get_line_height(title_font);
  const int small_line = lv_font_get_line_height(small);
  const int top = (band - title_line - small_line) / 2;
  lv_obj_t* title = card_label(card, title_font, ui_theme::text(), tr().notify_card_title);
  lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
  lv_obj_set_width(title, name_w);
  lv_obj_set_pos(title, name_x, top);
  char age[32];
  card_age_text(age, sizeof(age));
  g_card_age = card_label(card, small, ui_theme::text_secondary(), age);
  lv_label_set_long_mode(g_card_age, LV_LABEL_LONG_DOT);
  lv_obj_set_width(g_card_age, name_w);
  lv_obj_set_pos(g_card_age, name_x, top + title_line);

  // The line under the head, inset like the status card's.
  const int line_inset = popup_layout::scale(8);
  lv_obj_t* line = plain(card);
  lv_obj_set_pos(line, line_inset, band);
  lv_obj_set_size(line, card_w - 2 * line_inset, 1);
  lv_obj_set_style_bg_color(line, ui_surface_style::frame_line_for(surface), 0);
  lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);

  const lv_font_t* text_font = popup_layout::font28();
  lv_obj_t* text = card_label(card, text_font, ui_theme::text(), g_message.text);
  lv_label_set_long_mode(text, LV_LABEL_LONG_WRAP);
  lv_obj_set_width(text, inner_w);
  lv_obj_set_style_text_align(text, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_update_layout(text);
  const int text_h = lv_obj_get_height(text);
  const int body_h = LV_MAX(popup_layout::scale(146), text_h + 2 * popup_layout::scale(24));
  lv_obj_set_pos(text, (card_w - inner_w) / 2, band + (body_h - text_h) / 2);
  lv_obj_set_size(card, card_w, band + body_h);
  lv_obj_center(card);

  // Clear until it fades in.
  lv_obj_set_style_opa(dim, LV_OPA_TRANSP, 0);
  fade(dim, LV_OPA_COVER, kFadeInMs, lv_anim_path_ease_out, nullptr);
}

void card_service() {
  if (!g_card) return;
  if (powerManager.isInSleep() || camera_popup_is_full_screen()) {
    card_drop();
    return;
  }
  if (g_card_leaving) return;
  const uint32_t now = millis();
  // No time: it stays until it is tapped.
  if (g_card_stay_ms && now - g_card_shown_ms >= g_card_stay_ms) {
    card_leave();
    return;
  }
  // A popup that opened after it never covers it.
  lv_obj_move_foreground(g_card);
  if (g_card_age && now - g_card_age_ms >= 10000U) {
    g_card_age_ms = now;
    char age[32];
    card_age_text(age, sizeof(age));
    if (strcmp(lv_label_get_text(g_card_age), age) != 0) lv_label_set_text(g_card_age, age);
  }
}

}  // namespace

void show(const panel_message::Message& message) {
  g_message = message;
  g_wanted = true;
  g_wanted_ms = millis();
}

void hide() {
  g_wanted = false;
  card_drop();
}

bool card_showing() { return g_card != nullptr; }

void service() {
  card_service();
  const int16_t card_s = message_settings::get().card_s;
  // Switched off: the message only comes to the head pile.
  if (card_s == message_settings::kCardOff) {
    g_wanted = false;
    card_drop();
    return;
  }
  if (!g_wanted) return;
  if (millis() - g_wanted_ms >= kWaitMs) {
    g_wanted = false;
    return;
  }
  // Asleep it waits for the wake (message_settings.h wake). Nothing stands
  // over the camera's full screen, and a timer's alert and the Assist card
  // are not covered.
  if (powerManager.isInSleep() || camera_popup_is_full_screen()) return;
  if (timer_ui::alert_showing() || assist_card::showing()) return;
  g_wanted = false;
  card_build(static_cast<uint32_t>(card_s) * 1000U);
}

}  // namespace message_banner
