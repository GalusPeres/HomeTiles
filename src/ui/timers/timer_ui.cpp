#include "src/ui/timers/timer_ui.h"

#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "src/audio/audio_out.h"
#include "src/audio/speaker.h"
#include "src/audio/timer_chime.h"
#include "src/core/config/config_manager.h"
#include "src/core/display/display_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/core/power/power_manager.h"
#include "src/tiles/config/grid_layout.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/tiles/runtime/tile_renderer_shared.h"
#include "src/types/timer/renderer.h"
#include "src/types/timer/timer_icons.h"
#include "src/ui/popups/camera/camera_popup.h"
#include "src/ui/popups/popup_layout.h"
#include "src/ui/popups/popup_nav_style.h"
#include "src/ui/screensaver/image_screensaver.h"
#include "src/ui/shared/tabular_digits.h"
#include "src/ui/shared/ui_surface_style.h"
#include "src/ui/shared/ui_theme.h"
#include "src/ui/status/status_menu.h"
#include "src/ui/tabs/settings/settings_parts.h"
#include "src/ui/tabs/settings/settings_style.h"
#include "src/ui/tabs/tiles/home_bar.h"
#include "src/ui/tabs/tiles/tab_tiles_unified.h"
#include "src/ui/timers/voice_timers.h"

namespace timer_ui {
namespace {

using voice_timer::Timer;

constexpr const char* kLogPrefix = "[Timers]";
constexpr uint32_t kTickMs = 250;
// Ringing: rounds of the chime twice, a pause, for at most two minutes.
constexpr uint32_t kRingPauseMs = 2000;
constexpr uint32_t kRingLimitMs = 120000;
// The user's own sound plays from the Bridge; a round waits at least this.
constexpr uint32_t kBridgeRoundMs = 4000;
// Home Assistant speaks after the first round; its clip starts within this.
constexpr uint32_t kSpeakStartMs = 2500;
// The longest a spoken sentence may hold the next round.
constexpr uint32_t kSpeechWaitMs = 15000;
constexpr uint32_t kActivityRefreshMs = 5000;
// The alert card dims the screen behind it, so the tiles do not compete
// with it.
constexpr lv_opa_t kBackdropOpa = LV_OPA_60;

const i18n::Strings& tr() { return i18n::strings(configManager.getConfig().language); }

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

// A name to show: the timer's own, else its length ("15 min timer").
struct TimerName {
  char text[voice_timer::kMaxNameBytes + 32];
  explicit TimerName(const Timer& timer) { timer_label(timer, text, sizeof(text)); }
};

// ---------------------------------------------------------------------------
// Alert card
// ---------------------------------------------------------------------------

constexpr size_t kMaxRinging = 4;

struct Alert {
  lv_obj_t* backdrop = nullptr;
  lv_obj_t* card = nullptr;
  lv_obj_t* bell = nullptr;
  lv_obj_t* over = nullptr;
  bool animating = false;
};
Alert g_alert;

struct Ringing {
  bool active = false;
  Timer timers[kMaxRinging];
  uint8_t count = 0;
  // When the first of them finished: the head's "+0:12".
  uint32_t done_ms = 0;
  uint32_t started_ms = 0;
  uint32_t next_ms = 0;
  uint32_t first_round_end_ms = 0;
  uint8_t rounds = 0;
  bool spoke = false;
  // The timer the spoken sentence names: the newest one that finished.
  uint8_t speak_at = 0;
  // Until then a clip playing is taken for the spoken sentence and awaited.
  uint32_t speech_until_ms = 0;
  uint32_t activity_ms = 0;
};
Ringing g_ring;

// The bell's swing over one 1.6 s period in LVGL's unit, 0.1 degrees (at
// most 18 degrees): a few decaying swings, then rest. It was taken times ten
// once more, so the bell swung up to 180 degrees out of its circle (user
// 2026-12-10).
int32_t bell_angle(int32_t t_ms) {
  static const int16_t kAt[] = {0, 128, 256, 384, 512, 640, 768, 960, 1600};
  static const int16_t kAngle[] = {0, 180, -160, 120, -90, 50, -20, 0, 0};
  for (size_t i = 1; i < sizeof(kAt) / sizeof(kAt[0]); ++i) {
    if (t_ms > kAt[i]) continue;
    const int32_t span = kAt[i] - kAt[i - 1];
    return kAngle[i - 1] + (kAngle[i] - kAngle[i - 1]) * (t_ms - kAt[i - 1]) / span;
  }
  return 0;
}

void bell_anim(void* obj, int32_t t_ms) {
  lv_obj_set_style_transform_rotation(static_cast<lv_obj_t*>(obj), bell_angle(t_ms), 0);
}

void start_animation(bool on) {
  if (!g_alert.bell || on == g_alert.animating) return;
  g_alert.animating = on;
  lv_anim_delete(g_alert.bell, bell_anim);
  if (!on) {
    lv_obj_set_style_transform_rotation(g_alert.bell, 0, 0);
    return;
  }
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_values(&a, 0, 1600);
  lv_anim_set_duration(&a, 1600);
  lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
  lv_anim_set_var(&a, g_alert.bell);
  lv_anim_set_exec_cb(&a, bell_anim);
  lv_anim_start(&a);
}

void stop_ringing() {
  speaker::stopChime();
  start_animation(false);
}

void hide_alert() {
  stop_ringing();
  g_ring = Ringing{};
  if (g_alert.backdrop) lv_obj_add_flag(g_alert.backdrop, LV_OBJ_FLAG_HIDDEN);
}

void on_stop(lv_event_t*) {
  Serial.printf("%s Alert stopped\n", kLogPrefix);
  hide_alert();
}

void on_add_minute(lv_event_t*) {
  // The finished timer is gone in Home Assistant: a new one with its name.
  if (g_ring.count) {
    const Timer& timer = g_ring.timers[0];
    voice_timers::requestStart(60, timer.name[0] ? timer.name : nullptr);
  }
  hide_alert();
}

// The card's colors: the head pill's (head_stack.cpp), the timer row's
// surface "From icon" of the amber with its frame line, the circle and the
// +1 min in the timer family.
uint32_t alert_surface() { return settings_style::from_icon_card(tileDefaultBgColor(), kAmber); }

// The icon a timer's name suggests (timer_icons.h), else a timer.
void name_icon(const Timer& timer, char* out, size_t size) {
  if (timer_icons::match_any(timer.name, tr().timer_icon_words, i18n::strings("en").timer_icon_words, out, size)) {
    return;
  }
  snprintf(out, size, "%s", "timer-outline");
}

lv_obj_t* pill_button(lv_obj_t* parent, int w, int h, uint32_t rest, uint32_t pressed, uint32_t text_color,
                      const char* text, lv_event_cb_t on_click) {
  lv_obj_t* button = lv_button_create(parent);
  lv_obj_remove_style_all(button);
  lv_obj_set_size(button, w, h);
  lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(button, lv_color_hex(rest), 0);
  lv_obj_set_style_bg_color(button, lv_color_hex(pressed), LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(button, LV_OPA_COVER, 0);
  lv_obj_add_flag(button, LV_OBJ_FLAG_PRESS_LOCK);
  disable_pressed_button_animation(button);
  lv_obj_add_event_cb(button, on_click, LV_EVENT_CLICKED, nullptr);
  lv_obj_t* label = lv_label_create(button);
  lv_obj_set_style_text_font(label, popup_layout::font24(), 0);
  lv_obj_set_style_text_color(label, lv_color_hex(text_color), 0);
  lv_label_set_text(label, text);
  lv_obj_center(label);
  return button;
}

// The screen-wide dim and the card's frame; show_ringing() fills it.
void build_alert() {
  g_alert.backdrop = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(g_alert.backdrop);
  lv_obj_set_size(g_alert.backdrop, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(g_alert.backdrop, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(g_alert.backdrop, kBackdropOpa, 0);
  lv_obj_add_flag(g_alert.backdrop, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(g_alert.backdrop, LV_OBJ_FLAG_SCROLLABLE);
  g_alert.card = plain(g_alert.backdrop);
  lv_obj_add_flag(g_alert.card, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(g_alert.backdrop, LV_OBJ_FLAG_HIDDEN);
}

// The time since the first one finished: "+0:12".
void show_overdue() {
  if (!g_alert.over || !g_ring.count) return;
  char clock[16];
  voice_timer::formatClock((millis() - g_ring.done_ms) / 1000u, clock, sizeof(clock));
  char text[20];
  snprintf(text, sizeof(text), "+%s", clock);
  if (strcmp(lv_label_get_text(g_alert.over), text) != 0) lv_label_set_text(g_alert.over, text);
}

// The card (user 2026-12-10, mockup build/design-mockups/timer/alarm-karten.html):
// as wide as the status card with its corner, in the head pill's colors; its
// head the status card's (the circle with the bell, the timer's name, the
// time since it finished), a line, "Expired, set for 7:00", every other
// finished timer as a timer row, then Stop and +1 min. As high as that.
void show_ringing() {
  if (!g_alert.backdrop) build_alert();
  const bool animating = g_alert.animating;
  start_animation(false);
  lv_obj_t* card = g_alert.card;
  lv_obj_clean(card);
  g_alert.bell = nullptr;
  g_alert.over = nullptr;

  const home_bar::Geometry head = home_bar::geometry();
  const int frame = home_bar::nav_places().frame;
  const int band = head.disc + 2 * frame;
  const int screen_w = lv_display_get_horizontal_resolution(lv_display_get_default());
  const int screen_h = lv_display_get_vertical_resolution(lv_display_get_default());
  int card_w = screen_w > screen_h ? popup_layout::scale(624) : screen_w * 5 / 6;
  if (card_w > screen_w - 2 * GRID_GAP) card_w = screen_w - 2 * GRID_GAP;
  const int pad = popup_layout::scale(11);
  const int inner_w = card_w - 2 * pad;
  const uint32_t surface = alert_surface();
  const settings_style::Tone tone = settings_style::tone(tileDefaultBgColor(), kAmber);
  lv_obj_set_style_bg_color(card, lv_color_hex(surface), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, head.disc / 2 + frame, 0);
  ui_surface_style::apply_global_tile_border(card);

  const Timer& first = g_ring.timers[0];
  lv_obj_t* disc = plain(card);
  lv_obj_set_size(disc, head.disc, head.disc);
  lv_obj_set_pos(disc, frame, frame);
  lv_obj_set_style_radius(disc, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(disc, lv_color_hex(tone.disc), 0);
  lv_obj_set_style_bg_opa(disc, LV_OPA_COVER, 0);
  g_alert.bell = icon_label(disc, "bell-ring", tone.icon);
  lv_obj_center(g_alert.bell);
  // Swings from its top, like a hanging bell; at 18 degrees the icon stays
  // well inside its circle.
  lv_obj_set_style_transform_pivot_x(g_alert.bell, LV_PCT(50), 0);
  lv_obj_set_style_transform_pivot_y(g_alert.bell, LV_PCT(12), 0);

  const lv_font_t* over_font = tabular_digits::font(popup_layout::font28());
  g_alert.over = lv_label_create(card);
  lv_obj_set_style_text_font(g_alert.over, over_font, 0);
  lv_obj_set_style_text_color(g_alert.over, lv_color_hex(ui_theme::text()), 0);
  lv_label_set_text(g_alert.over, "");
  show_overdue();
  lv_obj_align(g_alert.over, LV_ALIGN_TOP_RIGHT, -(pad + popup_layout::scale(13)),
               (band - lv_font_get_line_height(over_font)) / 2);
  const int name_x = frame + head.disc + popup_layout::scale(16);
  const int name_w = card_w - name_x - pad - popup_layout::scale(13) -
                     settings_parts::text_width(over_font, "+00:00:00") - popup_layout::scale(8);
  lv_obj_t* name = lv_label_create(card);
  lv_obj_set_style_text_font(name, popup_layout::font24(), 0);
  lv_obj_set_style_text_color(name, lv_color_hex(ui_theme::text()), 0);
  lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
  lv_obj_set_width(name, name_w > 1 ? name_w : 1);
  lv_label_set_text(name, first.name[0] ? TimerName(first).text : tr().timer_done_title);
  lv_obj_set_pos(name, name_x, (band - lv_font_get_line_height(popup_layout::font24())) / 2);

  // Inset like the status card's (user 2026-12-12): it starts and ends a
  // little inside the card, not at its edge.
  const int line_inset = popup_layout::scale(8);
  lv_obj_t* line = plain(card);
  lv_obj_set_pos(line, line_inset, band);
  lv_obj_set_size(line, card_w - 2 * line_inset, 1);
  lv_obj_set_style_bg_color(line, ui_surface_style::frame_line_for(surface), 0);
  lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);

  const lv_font_t* small = popup_layout::font20();
  const int text_x = pad + popup_layout::scale(13);
  int y = band + popup_layout::scale(20);
  char length[16];
  voice_timer::formatClock(first.total_s, length, sizeof(length));
  lv_obj_t* body = lv_label_create(card);
  lv_obj_set_style_text_font(body, small, 0);
  lv_obj_set_style_text_color(body, lv_color_hex(ui_theme::text()), 0);
  lv_label_set_long_mode(body, LV_LABEL_LONG_DOT);
  lv_obj_set_width(body, card_w - 2 * text_x);
  lv_label_set_text_fmt(body, tr().timer_set_for, length);
  lv_obj_set_pos(body, text_x, y);
  y += lv_font_get_line_height(small);

  // "Pizza is done too": each other one as a timer's row (status_menu.cpp
  // timer_row): its surface and frame, its circle with the icon its name
  // suggests at the icon size.
  const int row_h = popup_layout::scale(68);
  const int inset = popup_layout::scale(4);
  const int circle = row_h - 2 * inset;
  for (uint8_t i = 1; i < g_ring.count; ++i) {
    y += popup_layout::scale(12);
    lv_obj_t* row = plain(card);
    lv_obj_set_pos(row, pad, y);
    lv_obj_set_size(row, inner_w, row_h);
    lv_obj_set_style_radius(row, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(row, lv_color_hex(surface), 0);
    lv_obj_set_style_bg_opa(row, LV_OPA_COVER, 0);
    ui_surface_style::apply_global_tile_border(row);
    lv_obj_t* round = plain(row);
    lv_obj_set_size(round, circle, circle);
    lv_obj_set_pos(round, inset, inset);
    lv_obj_set_style_radius(round, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(round, lv_color_hex(tone.disc), 0);
    lv_obj_set_style_bg_opa(round, LV_OPA_COVER, 0);
    char icon[timer_icons::kMaxIconChars + 1];
    name_icon(g_ring.timers[i], icon, sizeof(icon));
    lv_obj_center(icon_label(round, icon, tone.icon));
    const int label_x = inset + circle + popup_layout::scale(12);
    lv_obj_t* label = lv_label_create(row);
    lv_obj_set_style_text_font(label, small, 0);
    lv_obj_set_style_text_color(label, lv_color_hex(ui_theme::text()), 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
    lv_obj_set_width(label, inner_w - label_x - popup_layout::scale(16));
    lv_label_set_text_fmt(label, tr().timer_done_too, TimerName(g_ring.timers[i]).text);
    lv_obj_set_pos(label, label_x, (row_h - lv_font_get_line_height(small)) / 2);
    y += row_h;
  }

  // Stop (the one filled control, the surface's color on it) and +1 min.
  y += popup_layout::scale(20);
  const int gap = popup_layout::scale(12);
  const int button_w = (inner_w - gap) / 2;
  lv_obj_t* stop = pill_button(card, button_w, row_h, kAmber, tone_color::lifted(kAmber, kAmber, false, 0.06f),
                               surface, tr().timer_stop, on_stop);
  lv_obj_set_pos(stop, pad, y);
  lv_obj_t* add = pill_button(card, inner_w - gap - button_w, row_h, tone.control,
                              tone_color::lifted(tone.control, tone.control, false, 0.06f), ui_theme::text(),
                              tr().timer_add_minute, on_add_minute);
  lv_obj_set_pos(add, pad + button_w + gap, y);
  y += row_h + pad;

  lv_obj_set_size(card, card_w, y);
  lv_obj_center(card);
  lv_obj_remove_flag(g_alert.backdrop, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(g_alert.backdrop);
  if (animating) start_animation(true);
}

// A finished timer: the card (or one more name on it) and the ringing.
void take_finished() {
  Timer timer;
  bool added = false;
  while (voice_timers::takeFinished(&timer)) {
    if (!g_ring.count) g_ring.done_ms = millis();
    if (g_ring.count < kMaxRinging) {
      g_ring.speak_at = g_ring.count;
      g_ring.timers[g_ring.count++] = timer;
    }
    added = true;
  }
  if (!added) return;
  const uint32_t now = millis();
  // Every newly finished timer rings in full, also one that finished after
  // the card of an earlier one stopped ringing.
  g_ring.active = true;
  g_ring.started_ms = now;
  g_ring.next_ms = now;
  g_ring.first_round_end_ms = now;
  g_ring.speech_until_ms = now;
  g_ring.rounds = 0;
  g_ring.spoke = false;
  // The display wakes and the screensaver goes for the card. A camera in
  // full screen draws straight into the framebuffer, over the card: it closes.
  powerManager.wakeFromDisplaySleep("timer alert");
  hide_image_screensaver();
  if (camera_popup_is_full_screen()) hide_camera_popup();
  displayManager.resetActivityTimer();
  g_ring.activity_ms = now;
  show_ringing();
  start_animation(true);
  Serial.printf("%s Alert for %s\n", kLogPrefix, timer.id);
}

void ring_step() {
  if (!g_ring.active) return;
  const uint32_t now = millis();
  const bool ringing = now - g_ring.started_ms < kRingLimitMs;
  // The display stays on while it rings; afterwards it may sleep as usual
  // with the card kept for whoever comes back.
  if (ringing && now - g_ring.activity_ms >= kActivityRefreshMs) {
    g_ring.activity_ms = now;
    displayManager.resetActivityTimer();
  }
  // Popups opened meanwhile stay below the card.
  lv_obj_t* layer = lv_layer_top();
  const uint32_t children = lv_obj_get_child_count(layer);
  if (children && lv_obj_get_child(layer, static_cast<int32_t>(children - 1)) != g_alert.backdrop) {
    lv_obj_move_foreground(g_alert.backdrop);
  }
  if (!ringing) {
    if (g_alert.animating) {
      Serial.printf("%s Ringing ended after %lu s\n", kLogPrefix, static_cast<unsigned long>(kRingLimitMs / 1000));
      stop_ringing();
    }
    return;
  }
  const uint8_t sound = voice_timers::sound();
  // Sound off: the card and the spoken sentence only.
  const bool silent = sound == voice_timer::kSoundOff;
  // Home Assistant says which timer finished once the first round ended.
  if (!g_ring.spoke && (g_ring.rounds > 0 || silent) &&
      static_cast<int32_t>(now - g_ring.first_round_end_ms) >= 0 && !speaker::chimePlaying()) {
    g_ring.spoke = true;
    voice_timers::requestAction("speak", g_ring.timers[g_ring.speak_at].id);
    g_ring.next_ms = now + kSpeakStartMs;
    g_ring.speech_until_ms = now + kSpeakStartMs + kSpeechWaitMs;
    return;
  }
  if (silent || static_cast<int32_t>(now - g_ring.next_ms) < 0) return;
  // A chime still playing, or the spoken sentence, finishes first. Music or
  // a camera's sound does not hold the alert: the chime ends that clip.
  if (speaker::chimePlaying() ||
      (speaker::outputBusy() && static_cast<int32_t>(now - g_ring.speech_until_ms) < 0)) {
    g_ring.next_ms = now + 500;
    return;
  }
  uint32_t round_ms = kBridgeRoundMs;
  if (sound < timer_chime::kTimerChimeCount) {
    // On the Audio page's speakers: the panel's own and media players, each
    // at its volume times the timer's boost (user 2026-12-13: a timer is
    // never quieter than the other sounds).
    if (!audio_out::playChime(sound, 2, 1.0f, voice_timers::boostPercent())) {
      g_ring.next_ms = now + 1000;
      return;
    }
    round_ms = 2 * timer_chime::lengthMs(sound) + timer_chime::kRepeatGapMs;
  } else {
    voice_timers::requestPlaySound(g_ring.timers[0].id);
  }
  if (g_ring.rounds == 0) g_ring.first_round_end_ms = now + round_ms;
  ++g_ring.rounds;
  g_ring.next_ms = now + round_ms + kRingPauseMs;
}

uint32_t g_tick_ms = 0;

}  // namespace

void timer_label(const Timer& timer, char* out, size_t size) {
  if (!out || !size) return;
  if (timer.name[0]) {
    snprintf(out, size, "%s", timer.name);
    // Voice names arrive in lower case as heard; show them like a title.
    if (out[0] >= 'a' && out[0] <= 'z') out[0] = static_cast<char>(out[0] - 'a' + 'A');
    return;
  }
  char length[24];
  if (timer.total_s % 60u == 0 && timer.total_s < 3600u) {
    snprintf(length, sizeof(length), tr().timer_minutes, static_cast<int>(timer.total_s / 60u));
  } else {
    voice_timer::formatClock(timer.total_s, length, sizeof(length));
  }
  snprintf(out, size, tr().timer_unnamed, length);
}

void open_popup() {
  if (!voice_timers::supported()) return;
  status_menu::open(status_menu::Tab::Timer);
}

void hide_popup() { status_menu::close(); }

void theme_changed() {
  if (!g_alert.backdrop) return;
  const bool shown = !lv_obj_has_flag(g_alert.backdrop, LV_OBJ_FLAG_HIDDEN);
  const bool animating = g_alert.animating;
  start_animation(false);
  lv_obj_delete(g_alert.backdrop);
  g_alert = Alert{};
  if (!shown || !g_ring.count) return;
  show_ringing();
  start_animation(animating);
}

bool popup_visible() { return status_menu::timer_tab_open(); }

bool alert_showing() { return g_alert.backdrop && !lv_obj_has_flag(g_alert.backdrop, LV_OBJ_FLAG_HIDDEN); }

void service() {
  if (!voice_timers::supported()) return;
  voice_timers::checkExpired();
  take_finished();
  ring_step();
  const uint32_t now = millis();
  if (now - g_tick_ms < kTickMs) return;
  g_tick_ms = now;
  timer_tile::refresh();
  if (g_alert.backdrop && !lv_obj_has_flag(g_alert.backdrop, LV_OBJ_FLAG_HIDDEN)) show_overdue();
}

bool serviceSleep() {
  // The awake loop takes the finished timer and shows its card.
  if (!voice_timers::supported()) return false;
  voice_timers::checkExpired();
  if (!voice_timers::hasFinished()) return false;
  powerManager.wakeFromDisplaySleep("timer alert");
  return true;
}

}  // namespace timer_ui
