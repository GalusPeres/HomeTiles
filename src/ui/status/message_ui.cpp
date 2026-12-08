#include "src/ui/status/message_ui.h"

#include <Arduino.h>
#include <stdio.h>

#include "src/core/power/power_manager.h"
#include "src/tiles/config/grid_layout.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/ui/popups/popup_layout.h"
#include "src/ui/popups/popup_shell.h"
#include "src/ui/screensaver/image_screensaver.h"
#include "src/ui/shared/ui_surface_style.h"
#include "src/ui/shared/ui_theme.h"
#include "src/ui/status/panel_messages.h"
#include "src/ui/status/status_menu.h"
#include "src/ui/tabs/settings/settings_parts.h"
#include "src/ui/tabs/settings/settings_style.h"
#include "src/ui/tabs/tiles/home_bar.h"
#include "src/ui/tabs/tiles/tab_tiles_unified.h"
#include "src/ui/ui_manager.h"

namespace message_ui {
namespace {

using panel_message::Message;

constexpr uint32_t kBannerMs = 5000;
constexpr uint32_t kTickMs = 250;
// ui_manager.h: the Settings tab, which has no head.
constexpr uint8_t kSettingsTab = 3;

// The mockup's 1280x800 pixels on this panel.
constexpr int s(int value) { return popup_layout::scale(value); }

// The count the heads were built with; another one builds them again.
uint8_t g_built_count = 0;
uint32_t g_tick_ms = 0;
lv_obj_t* g_banner = nullptr;
lv_timer_t* g_banner_timer = nullptr;

lv_obj_t* plain(lv_obj_t* parent) {
  lv_obj_t* obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_remove_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  return obj;
}

lv_obj_t* icon_label(lv_obj_t* parent, const char* icon, uint32_t color) {
  lv_obj_t* label = lv_label_create(parent);
  String glyph = getMdiChar(icon && *icon ? icon : "bell");
  // An icon this panel does not know: the bell.
  if (!glyph.length()) glyph = getMdiChar("bell");
  lv_label_set_text(label, glyph.c_str());
  if (FONT_MDI_ICONS) lv_obj_set_style_text_font(label, FONT_MDI_ICONS, 0);
  lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
  return label;
}

void forget_banner(lv_event_t*) { g_banner = nullptr; }

void on_banner_time(lv_timer_t*) { hide_banner(); }

void on_banner(lv_event_t*) {
  hide_banner();
  status_menu::open(status_menu::Tab::Status);
}

// Only over a tile grid with a head: no popup, no screensaver, no Settings,
// the display awake, the status card closed (it lists the message itself).
bool banner_allowed() {
  const uint8_t tab = uiManager.activeTab();
  return grid_layout::head_bar() && tab != UINT8_MAX && tab != kSettingsTab && !popup_shell_active() &&
         !image_screensaver_covers_ui() && !powerManager.isInSleep() && !status_menu::is_open();
}

// The banner: a pill as high as a list row with the message's circle and its
// text in one line, ending left of what the head shows on its right.
void show_banner(const Message& message) {
  hide_banner();
  if (!banner_allowed()) return;
  const home_bar::Geometry head = home_bar::geometry();
  const settings_style::Colors c = settings_style::colors(ui_theme::popup_card());
  const lv_font_t* font = popup_layout::font20();
  const int height = s(68);
  const int inset = s(4);
  const int disc = height - 2 * inset;
  const int gap = s(12);
  const int pad_right = s(24);
  const int right = home_bar::status_left() - s(16);
  const int room = right - GRID_GAP;
  const int text_room = room - inset - disc - gap - pad_right;
  if (text_room < s(80)) return;
  int text_w = settings_parts::text_width(font, message.text);
  if (text_w > text_room) text_w = text_room;
  const int width = inset + disc + gap + text_w + pad_right;

  g_banner = plain(lv_layer_top());
  lv_obj_set_pos(g_banner, right - width, head.center_y - height / 2);
  lv_obj_set_size(g_banner, width, height);
  lv_obj_set_style_radius(g_banner, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(g_banner, lv_color_hex(c.card), 0);
  lv_obj_set_style_bg_opa(g_banner, LV_OPA_COVER, 0);
  ui_surface_style::apply_popup_border(g_banner, lv_color_hex(ui_theme::text()),
                                       static_cast<lv_opa_t>(popup_layout::kPopupBorderOpa));
  lv_obj_add_flag(g_banner, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_event_cb(g_banner, on_banner, LV_EVENT_CLICKED, nullptr);
  lv_obj_add_event_cb(g_banner, forget_banner, LV_EVENT_DELETE, nullptr);

  const settings_style::Tone tone = settings_style::tone(c.card, message.color);
  lv_obj_t* circle = plain(g_banner);
  lv_obj_set_pos(circle, inset, inset);
  lv_obj_set_size(circle, disc, disc);
  lv_obj_set_style_radius(circle, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(circle, lv_color_hex(message.has_color ? tone.disc : c.group), 0);
  lv_obj_set_style_bg_opa(circle, LV_OPA_COVER, 0);
  lv_obj_center(icon_label(circle, message.icon, message.has_color ? tone.icon : ui_theme::text()));

  lv_obj_t* text = lv_label_create(g_banner);
  lv_obj_set_style_text_font(text, font, 0);
  lv_obj_set_style_text_color(text, lv_color_hex(ui_theme::text()), 0);
  lv_label_set_long_mode(text, LV_LABEL_LONG_DOT);
  lv_obj_set_size(text, text_w, lv_font_get_line_height(font));
  lv_obj_set_pos(text, inset + disc + gap, (height - lv_font_get_line_height(font)) / 2);
  lv_label_set_text(text, message.text);

  g_banner_timer = lv_timer_create(on_banner_time, kBannerMs, nullptr);
  lv_timer_set_repeat_count(g_banner_timer, 1);
  lv_timer_set_auto_delete(g_banner_timer, false);
}

}  // namespace

int add_head_bell(lv_obj_t* parent, int right, int center_y, int disc, bool head) {
  const uint8_t count = panel_messages::count();
  if (head) g_built_count = count;
  if (!parent || count == 0) return right;
  lv_obj_t* circle = plain(parent);
  lv_obj_set_pos(circle, right - disc, center_y - disc / 2);
  lv_obj_set_size(circle, disc, disc);
  lv_obj_center(icon_label(circle, "bell", ui_theme::text()));

  // The count at the bell's upper right.
  const lv_font_t* font = settings_style::small_font();
  char text[8];
  snprintf(text, sizeof(text), "%u", static_cast<unsigned>(count));
  const int line = lv_font_get_line_height(font);
  const int height = LV_MAX(s(26), line);
  const int width = LV_MAX(height, settings_parts::text_width(font, text) + height / 2);
  lv_obj_t* badge = plain(circle);
  lv_obj_set_size(badge, width, height);
  lv_obj_set_pos(badge, disc - s(10) - width, s(9));
  lv_obj_set_style_radius(badge, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(badge, lv_color_hex(kBadgeRed), 0);
  lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
  lv_obj_t* label = lv_label_create(badge);
  lv_obj_set_style_text_font(label, font, 0);
  lv_obj_set_style_text_color(label, lv_color_hex(0xFFFFFF), 0);
  lv_label_set_text(label, text);
  lv_obj_center(label);
  return right - disc;
}

void hide_banner() {
  if (g_banner_timer) lv_timer_delete(g_banner_timer);
  g_banner_timer = nullptr;
  if (g_banner) lv_obj_delete(g_banner);
  g_banner = nullptr;
}

void service() {
  const uint32_t now = millis();
  if (now - g_tick_ms < kTickMs) return;
  g_tick_ms = now;
  // A bell came, went or counts differently: every head again (only the head
  // bar layout has heads).
  if (!grid_layout::head_bar()) {
    g_built_count = panel_messages::count();
  } else if (panel_messages::count() != g_built_count) {
    tiles_rebuild_heads(false);
    // Without a head on screen nothing was built: do not ask again.
    g_built_count = panel_messages::count();
  }
  Message fresh;
  if (panel_messages::takeNew(&fresh)) show_banner(fresh);
  else if (g_banner && !banner_allowed()) hide_banner();
}

}  // namespace message_ui
