#include "src/ui/assist/assist_card.h"

#include <Arduino.h>
#include <esp_heap_caps.h>
#include <string.h>

#include <algorithm>

#include "src/audio/speaker.h"
#include "src/core/config/config_manager.h"
#include "src/core/display/display_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/core/power/power_manager.h"
#include "src/tiles/config/grid_layout.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/tiles/runtime/tile_renderer_shared.h"
#include "src/ui/assist/assist_view_contract.h"
#include "src/ui/popups/popup_layout.h"
#include "src/ui/shared/ui_surface_style.h"
#include "src/ui/shared/ui_theme.h"
#include "src/ui/tabs/settings/settings_style.h"
#include "src/ui/tabs/tiles/home_bar.h"

namespace assist_card {
namespace {

constexpr const char* kLogPrefix = "[Assist]";
// The timer alert card's dim behind it.
constexpr lv_opa_t kBackdropOpa = LV_OPA_60;
constexpr uint32_t kFramePeriodMs = 40;
// After the recording the Bridge sends what was heard, the answer and the
// end; without any of them for this long the card goes.
constexpr uint32_t kQuietCloseMs = 20000;
// The longest an answer waits for the Bridge's end.
constexpr uint32_t kAnswerCloseMs = 60000;
constexpr uint32_t kActivityRefreshMs = 5000;
// The Media popup's bars (media_popup_layout.h: 10 wide, 7 apart, 48 high),
// ten of them.
constexpr int kBarCount = 10;

enum class Phase : uint8_t { Hidden, Listening, Thinking, Answer };

struct Card {
  lv_obj_t* backdrop = nullptr;
  lv_obj_t* card = nullptr;
  lv_obj_t* bars = nullptr;
  lv_obj_t* dots = nullptr;
  lv_timer_t* timer = nullptr;
};

Card g_card;
Phase g_phase = Phase::Hidden;
bool g_was_capturing = false;
// The Bridge announced this run ("run" view); without it nothing more comes
// (an older Bridge, no Home Assistant run) and the card goes with the
// recording. A run the Bridge starts itself may be announced just before the
// microphone opens.
bool g_run_seen = false;
uint32_t g_run_ms = 0;
constexpr uint32_t kRunLeadMs = 5000;
uint32_t g_changed_ms = 0;
uint32_t g_activity_ms = 0;
float g_voice = 0.0f;
char g_pipeline[assist_view::kMaxPipelineBytes] = {};
char g_said[assist_view::kMaxTextBytes] = {};
char g_answer[assist_view::kMaxTextBytes] = {};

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
  lv_label_set_text(label, text);
  return label;
}

// The Media tile's bar motion (playing_bars.h level()): each bar rises and
// falls on its own period, eased, between a quarter and its full height.
float bar_level(uint32_t now, int index) {
  static const uint16_t kPeriods[kBarCount] = {900, 600, 1100, 750, 950, 680, 1020, 820, 640, 1060};
  static const uint16_t kOffsets[kBarCount] = {0, 300, 700, 150, 520, 80, 410, 260, 610, 30};
  const uint32_t period = kPeriods[index];
  const uint32_t t = (now + kOffsets[index]) % (2 * period);
  float x = t < period ? static_cast<float>(t) / period : 2.0f - static_cast<float>(t) / period;
  x = x * x * (3.0f - 2.0f * x);
  return 0.25f + 0.75f * x;
}

// The bars, bottom-aligned: the voice sets how far they swing; in a pause
// they rest at a quarter.
void draw_bars(lv_event_t* e) {
  lv_obj_t* obj = static_cast<lv_obj_t*>(lv_event_get_target(e));
  lv_layer_t* layer = lv_event_get_layer(e);
  lv_area_t area;
  lv_obj_get_coords(obj, &area);
  const int width = popup_layout::scale(10);
  const int gap = popup_layout::scale(7);
  const int height = lv_area_get_height(&area);
  lv_draw_rect_dsc_t dsc;
  lv_draw_rect_dsc_init(&dsc);
  dsc.bg_color = lv_color_hex(kAssistBlue);
  dsc.bg_opa = LV_OPA_COVER;
  dsc.radius = width / 2;
  const uint32_t now = lv_tick_get();
  for (int i = 0; i < kBarCount; ++i) {
    const float swing = 0.25f + (bar_level(now, i) - 0.25f) * g_voice;
    const int bar = std::max(width, static_cast<int>(height * swing + 0.5f));
    lv_area_t a;
    a.x1 = area.x1 + i * (width + gap);
    a.x2 = a.x1 + width - 1;
    a.y2 = area.y2;
    a.y1 = area.y2 - bar + 1;
    lv_draw_rect(layer, &dsc, &a);
  }
}

// Three dots taking turns while Home Assistant thinks.
void draw_dots(lv_event_t* e) {
  lv_obj_t* obj = static_cast<lv_obj_t*>(lv_event_get_target(e));
  lv_layer_t* layer = lv_event_get_layer(e);
  lv_area_t area;
  lv_obj_get_coords(obj, &area);
  const int size = lv_area_get_height(&area);
  const int gap = popup_layout::scale(14);
  lv_draw_rect_dsc_t dsc;
  lv_draw_rect_dsc_init(&dsc);
  dsc.bg_color = lv_color_hex(kAssistBlue);
  dsc.radius = LV_RADIUS_CIRCLE;
  const uint32_t now = lv_tick_get();
  for (int i = 0; i < 3; ++i) {
    const uint32_t t = (now + 1200 - static_cast<uint32_t>(i) * 200) % 1200;
    // Bright for a moment in turn, faint otherwise.
    const float lit = t < 480 ? 1.0f - (t < 240 ? (240 - t) / 240.0f : (t - 240) / 240.0f) : 0.0f;
    dsc.bg_opa = static_cast<lv_opa_t>(100 + 155 * lit);
    const int inset = static_cast<int>((1.0f - lit) * size * 0.2f);
    lv_area_t a;
    a.x1 = area.x1 + i * (size + gap) + inset;
    a.x2 = a.x1 + size - 1 - 2 * inset;
    a.y1 = area.y1 + inset;
    a.y2 = area.y2 - inset;
    lv_draw_rect(layer, &dsc, &a);
  }
}

void on_frame(lv_timer_t*) {
  const float target = speaker::micLevelPercent() / 100.0f;
  g_voice += (target - g_voice) * (target > g_voice ? 0.5f : 0.15f);
  if (g_card.bars) lv_obj_invalidate(g_card.bars);
  if (g_card.dots) lv_obj_invalidate(g_card.dots);
}

// A tap anywhere, on the card or beside it: the card goes and the recording
// ends.
void on_tap(lv_event_t*) {
  if (speaker::assistCapturing()) speaker::cancelAssist();
  Serial.printf("%s Card closed by a tap\n", kLogPrefix);
  hide();
}

void build() {
  g_card.backdrop = lv_obj_create(lv_layer_top());
  lv_obj_remove_style_all(g_card.backdrop);
  lv_obj_set_size(g_card.backdrop, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_color(g_card.backdrop, lv_color_hex(0x000000), 0);
  lv_obj_set_style_bg_opa(g_card.backdrop, kBackdropOpa, 0);
  lv_obj_add_flag(g_card.backdrop, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_remove_flag(g_card.backdrop, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_event_cb(g_card.backdrop, on_tap, LV_EVENT_CLICKED, nullptr);
  // Not clickable: a tap on the card reaches the backdrop and closes too.
  g_card.card = plain(g_card.backdrop);
  lv_obj_add_flag(g_card.backdrop, LV_OBJ_FLAG_HIDDEN);
}

// The card for `phase`, built new (the phases change a few times per run).
void show(Phase phase) {
  if (!g_card.backdrop) build();
  g_phase = phase;
  lv_obj_t* card = g_card.card;
  lv_obj_clean(card);
  g_card.bars = nullptr;
  g_card.dots = nullptr;

  // The timer alert card's size and head (timer_ui.cpp show_ringing()).
  const home_bar::Geometry head = home_bar::geometry();
  const int frame = home_bar::nav_places().frame;
  const int band = head.disc + 2 * frame;
  const int screen_w = lv_display_get_horizontal_resolution(lv_display_get_default());
  const int screen_h = lv_display_get_vertical_resolution(lv_display_get_default());
  int card_w = screen_w > screen_h ? popup_layout::scale(624) : screen_w * 5 / 6;
  if (card_w > screen_w - 2 * GRID_GAP) card_w = screen_w - 2 * GRID_GAP;
  const int card_h = band + popup_layout::scale(146);
  const int pad = popup_layout::scale(11);
  const int inner_w = card_w - 2 * pad - 2 * popup_layout::scale(13);
  const uint32_t surface = settings_style::from_icon_card(tileDefaultBgColor(), kAssistBlue);
  const settings_style::Tone tone = settings_style::tone(tileDefaultBgColor(), kAssistBlue);
  lv_obj_set_size(card, card_w, card_h);
  lv_obj_set_style_bg_color(card, lv_color_hex(surface), 0);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(card, head.disc / 2 + frame, 0);
  ui_surface_style::apply_global_tile_border(card);

  lv_obj_t* disc = plain(card);
  lv_obj_set_size(disc, head.disc, head.disc);
  lv_obj_set_pos(disc, frame, frame);
  lv_obj_set_style_radius(disc, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(disc, lv_color_hex(tone.disc), 0);
  lv_obj_set_style_bg_opa(disc, LV_OPA_COVER, 0);
  lv_obj_t* mic = lv_label_create(disc);
  lv_label_set_text(mic, getMdiChar("microphone").c_str());
  if (FONT_MDI_ICONS) lv_obj_set_style_text_font(mic, FONT_MDI_ICONS, 0);
  lv_obj_set_style_text_color(mic, lv_color_hex(tone.icon), 0);
  lv_obj_center(mic);

  // "Assist" and under it the chosen pipeline's name.
  const lv_font_t* title_font = popup_layout::font24();
  const lv_font_t* small = popup_layout::font20();
  const int name_x = frame + head.disc + popup_layout::scale(16);
  const int name_w = std::max(1, card_w - name_x - pad - popup_layout::scale(13));
  const int title_line = lv_font_get_line_height(title_font);
  const int small_line = lv_font_get_line_height(small);
  const bool two = g_pipeline[0] != '\0';
  const int top = (band - title_line - (two ? small_line : 0)) / 2;
  lv_obj_t* title = text_label(card, title_font, ui_theme::text(), tr().assist_title);
  lv_label_set_long_mode(title, LV_LABEL_LONG_DOT);
  lv_obj_set_width(title, name_w);
  lv_obj_set_pos(title, name_x, top);
  if (two) {
    lv_obj_t* name = text_label(card, small, ui_theme::text_secondary(), g_pipeline);
    lv_label_set_long_mode(name, LV_LABEL_LONG_DOT);
    lv_obj_set_width(name, name_w);
    lv_obj_set_pos(name, name_x, top + title_line);
  }

  // The line under the head, inset like the status card's.
  const int line_inset = popup_layout::scale(8);
  lv_obj_t* line = plain(card);
  lv_obj_set_pos(line, line_inset, band);
  lv_obj_set_size(line, card_w - 2 * line_inset, 1);
  lv_obj_set_style_bg_color(line, ui_surface_style::frame_line_for(surface), 0);
  lv_obj_set_style_bg_opa(line, LV_OPA_COVER, 0);

  const int body_mid = band + (card_h - band) / 2;
  const int gap = popup_layout::scale(14);
  const int text_x = (card_w - inner_w) / 2;
  if (phase == Phase::Listening) {
    const int bars_w = kBarCount * popup_layout::scale(10) + (kBarCount - 1) * popup_layout::scale(7);
    const int bars_h = popup_layout::scale(48);
    const int group = bars_h + gap + small_line;
    g_card.bars = plain(card);
    lv_obj_set_size(g_card.bars, bars_w, bars_h);
    lv_obj_set_pos(g_card.bars, (card_w - bars_w) / 2, body_mid - group / 2);
    lv_obj_add_event_cb(g_card.bars, draw_bars, LV_EVENT_DRAW_MAIN, nullptr);
    lv_obj_t* hint = text_label(card, small, ui_theme::text_secondary(), tr().assist_listening);
    lv_obj_set_width(hint, inner_w);
    lv_obj_set_style_text_align(hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_pos(hint, text_x, body_mid - group / 2 + bars_h + gap);
  } else {
    // What was heard, then the dots while Home Assistant thinks, or the
    // answer (two lines at most).
    const lv_font_t* answer_font = popup_layout::font28();
    const int answer_line = lv_font_get_line_height(answer_font);
    const int dot = popup_layout::scale(16);
    const bool said = g_said[0] != '\0';
    const int below = phase == Phase::Answer ? 2 * answer_line : dot;
    const int group = (said ? small_line + gap : 0) + below;
    int y = body_mid - group / 2;
    if (said) {
      lv_obj_t* heard = text_label(card, small, ui_theme::text_secondary(), g_said);
      lv_label_set_long_mode(heard, LV_LABEL_LONG_DOT);
      lv_obj_set_width(heard, inner_w);
      lv_obj_set_style_text_align(heard, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_pos(heard, text_x, y);
      y += small_line + gap;
    }
    if (phase == Phase::Answer) {
      lv_obj_t* answer = text_label(card, answer_font, ui_theme::text(), g_answer);
      lv_label_set_long_mode(answer, LV_LABEL_LONG_DOT);
      lv_obj_set_size(answer, inner_w, 2 * answer_line);
      lv_obj_set_style_text_align(answer, LV_TEXT_ALIGN_CENTER, 0);
      lv_obj_set_pos(answer, text_x, y);
    } else {
      g_card.dots = plain(card);
      lv_obj_set_size(g_card.dots, 3 * dot + 2 * gap, dot);
      lv_obj_set_pos(g_card.dots, (card_w - (3 * dot + 2 * gap)) / 2, y);
      lv_obj_add_event_cb(g_card.dots, draw_dots, LV_EVENT_DRAW_MAIN, nullptr);
    }
  }
  lv_obj_center(card);

  if (!g_card.timer) g_card.timer = lv_timer_create(on_frame, kFramePeriodMs, nullptr);
  if (g_card.bars || g_card.dots) lv_timer_resume(g_card.timer);
  else lv_timer_pause(g_card.timer);
  lv_obj_remove_flag(g_card.backdrop, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(g_card.backdrop);
  g_changed_ms = millis();
}

void copy(char* out, size_t size, const char* text) {
  snprintf(out, size, "%s", text ? text : "");
}

const char* phase_name(Phase phase) {
  switch (phase) {
    case Phase::Hidden: return "hidden";
    case Phase::Listening: return "listening";
    case Phase::Thinking: return "thinking";
    case Phase::Answer: return "answer";
  }
  return "?";
}

const char* view_name(assist_view::State state) {
  switch (state) {
    case assist_view::State::Run: return "run";
    case assist_view::State::Heard: return "heard";
    case assist_view::State::Answer: return "answer";
    case assist_view::State::End: return "end";
    case assist_view::State::None: break;
  }
  return "none";
}

}  // namespace

bool handleCommandPayload(const uint8_t* payload, size_t length) {
  if (!payload || length == 0 || length > assist_view::kMaxPayloadBytes) return false;
  // The scanners need a NUL-terminated copy.
  char* text = static_cast<char*>(heap_caps_malloc(length + 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!text) return false;
  memcpy(text, payload, length);
  text[length] = '\0';
  if (!assist_view::isView(text, length)) {
    heap_caps_free(text);
    return false;
  }
  assist_view::View* view = static_cast<assist_view::View*>(
      heap_caps_malloc(sizeof(assist_view::View), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  const bool parsed = view && assist_view::parse(text, length, view);
  heap_caps_free(text);
  if (!parsed) {
    Serial.printf("%s Invalid view from the Bridge ignored (%u bytes)\n", kLogPrefix, static_cast<unsigned>(length));
    if (view) heap_caps_free(view);
    return true;  // a view, just not a valid one
  }
  // One line per view (a run sends four): where the card was when it came.
  Serial.printf("%s View %s from the Bridge (card %s%s, %u characters)\n", kLogPrefix, view_name(view->state),
                phase_name(g_phase), speaker::assistCapturing() ? ", recording" : "",
                static_cast<unsigned>(strlen(view->text)));
  switch (view->state) {
    case assist_view::State::Run:
      g_run_seen = true;
      g_run_ms = millis();
      copy(g_pipeline, sizeof(g_pipeline), view->pipeline);
      if (g_phase != Phase::Hidden) show(g_phase);
      break;
    case assist_view::State::Heard:
      copy(g_said, sizeof(g_said), view->text);
      if (g_phase != Phase::Hidden && !speaker::assistCapturing()) show(Phase::Thinking);
      break;
    case assist_view::State::Answer:
      copy(g_answer, sizeof(g_answer), view->text);
      if (g_phase != Phase::Hidden) show(Phase::Answer);
      break;
    case assist_view::State::End:
      hide();
      break;
    case assist_view::State::None:
      break;
  }
  heap_caps_free(view);
  return true;
}

void service() {
  const bool capturing = speaker::assistCapturing();
  const uint32_t now = millis();
  if (capturing && !g_was_capturing) {
    g_said[0] = '\0';
    g_answer[0] = '\0';
    g_voice = 0.0f;
    if (now - g_run_ms > kRunLeadMs) g_run_seen = false;
    Serial.printf("%s Card shown: listening (Bridge run %s)\n", kLogPrefix, g_run_seen ? "announced" : "not yet announced");
    show(Phase::Listening);
  } else if (!capturing && g_was_capturing && g_phase == Phase::Listening) {
    if (g_run_seen) {
      Serial.printf("%s Recording over: thinking%s\n", kLogPrefix, g_said[0] ? ", heard text waiting" : "");
      show(Phase::Thinking);
    } else {
      Serial.printf("%s Card closed: the Bridge sent no run\n", kLogPrefix);
      hide();
    }
  }
  g_was_capturing = capturing;
  if (g_phase == Phase::Hidden) return;
  // Read the clock again: show() above stamped g_changed_ms after `now`, and
  // the difference to `now` wrapped to 4294967 s, so the card closed the moment it
  // turned to thinking and never showed what was heard or the answer (user
  // 2026-12-13, b823 log).
  const uint32_t quiet = millis() - g_changed_ms;
  if ((g_phase == Phase::Thinking && quiet >= kQuietCloseMs) ||
      (g_phase == Phase::Answer && quiet >= kAnswerCloseMs)) {
    Serial.printf("%s Card closed: no word from the Bridge for %lu s\n", kLogPrefix,
                  static_cast<unsigned long>(quiet / 1000));
    hide();
    return;
  }
  // The display stays on while the card shows.
  if (now - g_activity_ms >= kActivityRefreshMs) {
    g_activity_ms = now;
    displayManager.resetActivityTimer();
  }
}

bool serviceSleep() {
  // A wake word heard while the display sleeps: the awake loop shows the card.
  if (!speaker::assistCapturing() || g_was_capturing) return false;
  powerManager.wakeFromDisplaySleep("assist");
  return true;
}

void hide() {
  if (g_card.timer) lv_timer_pause(g_card.timer);
  if (g_card.backdrop) lv_obj_add_flag(g_card.backdrop, LV_OBJ_FLAG_HIDDEN);
  if (g_card.card) lv_obj_clean(g_card.card);
  g_card.bars = nullptr;
  g_card.dots = nullptr;
  g_phase = Phase::Hidden;
  g_said[0] = '\0';
  g_answer[0] = '\0';
}

bool showing() { return g_phase != Phase::Hidden; }

}  // namespace assist_card
