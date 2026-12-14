#include "src/types/timer/renderer.h"

#include <Arduino.h>
#include <stdio.h>
#include <string.h>

#include "src/core/config/config_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/tiles/config/tile_geometry.h"
#include "src/tiles/config/tile_icon_colors.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/tiles/runtime/level_bar.h"
#include "src/tiles/runtime/tile_header.h"
#include "src/tiles/runtime/tile_icon_disc.h"
#include "src/tiles/runtime/tile_icon_source.h"
#include "src/tiles/runtime/tile_renderer_fonts.h"
#include "src/tiles/runtime/tile_renderer_shared.h"
#include "src/types/climate/layout.h"
#include "src/types/timer/timer_preset.h"
#include "src/ui/shared/tabular_digits.h"
#include "src/ui/shared/title_label.h"
#include "src/ui/shared/tone_color.h"
#include "src/ui/shared/ui_surface_style.h"
#include "src/ui/shared/ui_theme.h"
#include "src/ui/status/status_menu.h"
#include "src/ui/timers/timer_ui.h"
#include "src/ui/timers/voice_timers.h"

namespace {

using voice_timer::Timer;

constexpr const char* kLogPrefix = "[TimerTile]";
// Every built preset tile (one per cached grid and folder snapshot).
constexpr size_t kMaxViews = 16;
constexpr const char* kFallbackIcon = "timer-outline";

const i18n::Strings& tr() { return i18n::strings(configManager.getConfig().language); }

// A preset tile: its state line, its bar and what they show.
struct View {
  lv_obj_t* card = nullptr;
  lv_obj_t* state = nullptr;
  lv_obj_t* bar = nullptr;
  uint32_t preset_s = 0;
  // The name its timer starts with and is found by (timer_preset::name_of).
  char name[voice_timer::kMaxNameBytes + 1] = {};
  // The play glyph's UTF-8 text, kept for the draw tasks.
  char play[8] = {};
  // Its running timer: the soonest one with the tile's name.
  bool running = false;
  bool active = true;
  uint32_t total_s = 0;
  uint32_t left_s = 0;
  char clock[16] = {};
  int fill_w = -1;
  uint32_t generation = UINT32_MAX;
};

View* g_views[kMaxViews] = {};

void forget_view(lv_event_t* event) {
  View* view = static_cast<View*>(lv_event_get_user_data(event));
  for (View*& slot : g_views) {
    if (slot == view) slot = nullptr;
  }
  delete view;
}

bool remember_view(View* view) {
  for (View*& slot : g_views) {
    if (slot) continue;
    slot = view;
    return true;
  }
  return false;
}

lv_obj_t* plain(lv_obj_t* parent) {
  lv_obj_t* obj = lv_obj_create(parent);
  lv_obj_remove_style_all(obj);
  lv_obj_remove_flag(obj, static_cast<lv_obj_flag_t>(LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE));
  return obj;
}

// The card of both kinds: the Folder and Light tiles' card, its pressed step.
lv_obj_t* create_card(lv_obj_t* parent, int col, int row, const Tile& tile) {
  lv_obj_t* card = lv_button_create(parent);
  if (!card) return nullptr;
  const uint32_t color = tileBgColorOrDefault(tile, tileDefaultBgColor());
  lv_obj_set_style_bg_color(card, lv_color_hex(color), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_grad_color(card, lv_color_hex(color), LV_PART_MAIN | LV_STATE_DEFAULT);
  lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_NONE, LV_PART_MAIN | LV_STATE_DEFAULT);
  const uint32_t pressed = tone_color::pressed_card(color);
  lv_obj_set_style_bg_color(card, lv_color_hex(pressed), LV_PART_MAIN | LV_STATE_PRESSED);
  lv_obj_set_style_bg_grad_color(card, lv_color_hex(pressed), LV_PART_MAIN | LV_STATE_PRESSED);
  lv_obj_set_style_bg_grad_dir(card, LV_GRAD_DIR_NONE, LV_PART_MAIN | LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
  ui_surface_style::apply_radius(card, tile_layout::scale_480(22), 0);
  lv_obj_set_style_border_width(card, 0, 0);
  lv_obj_set_style_shadow_width(card, 0, 0);
  lv_obj_remove_flag(card, LV_OBJ_FLAG_SCROLLABLE);
  disable_pressed_button_animation(card);
  place_tile_card(card, col, row, tile);
  return card;
}

// The tile's icon in the timer amber unless the tile has its own color.
lv_obj_t* create_icon(lv_obj_t* card, const Tile& tile) {
  if (isMdiIconDisabled(tile.icon_name) || !FONT_MDI_ICONS) return nullptr;
  String glyph = getMdiChar(normalizeMdiIconName(tile.icon_name));
  if (!glyph.length()) glyph = getMdiChar(kFallbackIcon);
  if (!glyph.length()) return nullptr;
  lv_obj_t* icon = lv_label_create(card);
  if (!icon) return nullptr;
  set_label_style(icon, lv_color_hex(ui_theme::icon()), FONT_MDI_ICONS);
  lv_label_set_text(icon, glyph.c_str());
  uint32_t own = 0;
  const bool fixed = tile.icon_colors.length() && tile_icon_colors::resolve(tile.icon_colors.c_str(), "", nullptr, own);
  tile_icon_disc::set_icon_color(icon, lv_color_hex(fixed ? own : timer_ui::kAmber));
  return icon;
}

// The status card where the timers are: the Status tab while one runs
// (pause, +1 min, cancel live there), else the Timer tab to start one.
void open_status_card(bool running) {
  status_menu::open(running ? status_menu::Tab::Status : status_menu::Tab::Timer);
}

void on_link(lv_event_t*) { open_status_card(voice_timers::count() > 0); }

// Whether the release that clicked the card lies on the Start bar. The card
// keeps the touch (one press look for the whole tile), so the bar is found
// by the release point. A tile too small for a bar starts on any tap.
bool released_on_bar(const View& view) {
  if (!view.bar) return true;
  lv_indev_t* indev = lv_indev_active();
  if (!indev) return false;
  lv_point_t point;
  lv_indev_get_point(indev, &point);
  lv_area_t bar;
  lv_obj_get_coords(view.bar, &bar);
  return lv_area_is_point_on(&bar, &point, 0);
}

// A running timer: any tap opens the Status tab (pause, +1 min, cancel).
// Ready: only the Start bar starts the tile's length; the rest of the card
// opens the Timer tab, like a link tile without a running timer.
void on_preset(lv_event_t* event) {
  View* view = static_cast<View*>(lv_event_get_user_data(event));
  if (!view || !voice_timers::supported()) return;
  if (view->running) {
    open_status_card(true);
    return;
  }
  if (!released_on_bar(*view)) {
    open_status_card(false);
    return;
  }
  if (!voice_timers::requestStart(view->preset_s, view->name[0] ? view->name : nullptr)) {
    Serial.printf("%s Start of %lu s not sent (no Bridge)\n", kLogPrefix, static_cast<unsigned long>(view->preset_s));
  }
}

void draw_text(lv_layer_t* layer, const lv_area_t& box, const char* text, const lv_font_t* font, lv_color_t color) {
  if (!text || !*text || !font) return;
  lv_draw_label_dsc_t dsc;
  lv_draw_label_dsc_init(&dsc);
  dsc.base.layer = layer;
  dsc.font = font;
  dsc.color = color;
  dsc.text = text;
  dsc.align = LV_TEXT_ALIGN_LEFT;
  const int32_t line = lv_font_get_line_height(font);
  const int32_t top = box.y1 + (lv_area_get_height(&box) - line) / 2;
  const lv_area_t area = {box.x1, top, box.x2, top + line - 1};
  lv_draw_label(layer, &dsc, &area);
}

int32_t text_width(const char* text, const lv_font_t* font) {
  if (!text || !*text || !font) return 0;
  lv_point_t size{};
  lv_text_get_size(&size, text, font, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
  return size.x;
}

// The bar, drawn in one pass with the colors of the moment (approved
// mockup): ready, the whole bar in the tile's control color with the play
// symbol and Start; running, the time left of the bar in that color over its
// track, the time in its middle. Light theme with "Ausfuellen" (kJewel):
// the track is the control color and the fill one step above it; a filled
// card of the dark theme shows the card with its frame line as the track;
// otherwise the track is the card one step up.
void bar_draw_cb(lv_event_t* e) {
  if (lv_event_get_code(e) != LV_EVENT_DRAW_MAIN) return;
  View* view = static_cast<View*>(lv_event_get_user_data(e));
  lv_layer_t* layer = lv_event_get_layer(e);
  if (!view || !view->bar || !layer) return;
  const ui_theme::SurfaceScope surface = tile_surface::scope(view->card);
  lv_area_t area;
  lv_obj_get_coords(view->bar, &area);
  const int32_t width = lv_area_get_width(&area);
  const int32_t height = lv_area_get_height(&area);
  if (width < 4 || height < 4) return;
  const int32_t radius = level_bar::radius_of(view->bar, height);
  const uint32_t card = lv_color_to_u32(lv_obj_get_style_bg_color(view->card, LV_PART_MAIN)) & 0xFFFFFF;
  const bool pressed = card != tile_icon_disc::card_state_color(view->card, false);
  const tone_color::Fill fill = tile_icon_source::control_fill(view->card, pressed);
  const bool jewel = tile_surface::find(view->card) == tile_surface::kJewel;
  const lv_color_t accent = lv_color_hex(jewel ? fill.raised_color : fill.control_color);
  const lv_color_t mark = lv_color_hex(ui_theme::text());

  if (!view->running) {
    level_bar::draw_rect(layer, area, accent, radius);
    // The play symbol and Start as one group in the middle.
    const lv_font_t* font = tile_layout::header_title_font();
    const int32_t gap = climate_layout::kOuterInset;
    const int32_t icon_w = text_width(view->play, FONT_MDI_ICONS);
    const int32_t label_w = text_width(tr().timer_start, font);
    const int32_t group = icon_w + (icon_w ? gap : 0) + label_w;
    int32_t x = area.x1 + (width - group) / 2;
    if (icon_w) {
      draw_text(layer, {x, area.y1, x + icon_w - 1, area.y2}, view->play, FONT_MDI_ICONS, mark);
      x += icon_w + gap;
    }
    draw_text(layer, {x, area.y1, x + label_w - 1, area.y2}, tr().timer_start, font, mark);
    return;
  }

  if (jewel) {
    level_bar::draw_rect(layer, area, lv_color_hex(fill.control_color), radius);
  } else if (tile_icon_disc::card_follows_icon(view->card) && configManager.getConfig().tile_borders) {
    lv_draw_rect_dsc_t dsc;
    lv_draw_rect_dsc_init(&dsc);
    dsc.base.layer = layer;
    dsc.bg_color = lv_color_hex(card);
    dsc.bg_opa = LV_OPA_COVER;
    dsc.border_color = ui_surface_style::frame_line_for(card);
    dsc.border_width = 1;
    dsc.border_opa = LV_OPA_COVER;
    dsc.radius = radius;
    lv_draw_rect(layer, &dsc, &area);
  } else {
    level_bar::draw_rect(layer, area, lv_color_hex(tone_color::lifted(card, card, false, 0.06f)), radius);
  }
  // The time left: the bar's own shape cut at its share, like the mockup.
  const int32_t fill_w = timer_preset::fill_width(width, view->left_s, view->total_s);
  if (fill_w > 0) {
    const lv_area_t clip_ori = layer->_clip_area;
    const lv_area_t share = {area.x1, area.y1, area.x1 + fill_w - 1, area.y2};
    lv_area_t clip;
    if (level_bar::intersect(clip_ori, share, clip)) {
      layer->_clip_area = clip;
      level_bar::draw_rect(layer, area, accent, radius);
      layer->_clip_area = clip_ori;
    }
  }
  const lv_font_t* font = tabular_digits::font(tile_layout::content_font_28());
  const int32_t clock_w = text_width(view->clock, font);
  const int32_t x = area.x1 + (width - clock_w) / 2;
  draw_text(layer, {x, area.y1, x + clock_w - 1, area.y2}, view->clock, font,
            view->active ? mark : lv_color_hex(ui_theme::text_soft()));
}

void set_text(lv_obj_t* label, const char* text) {
  if (label && strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
}

// The tile's timer now: the soonest one with its name.
void apply(View& view, bool force) {
  const uint32_t generation = voice_timers::generation();
  Timer found{};
  uint32_t left = 0;
  bool running = false;
  const uint8_t count = voice_timers::count();
  for (uint8_t i = 0; i < count && !running; ++i) {
    Timer timer;
    uint32_t timer_left = 0;
    if (!voice_timers::timerAt(i, &timer, &timer_left) || !timer_preset::same_name(timer.name, view.name)) continue;
    found = timer;
    left = timer_left;
    running = true;
  }
  bool redraw = force || running != view.running;
  if (force || generation != view.generation || running != view.running || found.total_s != view.total_s) {
    view.generation = generation;
    char length[16];
    voice_timer::formatClock(running ? found.total_s : view.preset_s, length, sizeof(length));
    char line[48];
    if (running) snprintf(line, sizeof(line), tr().timer_of_length, length);
    else snprintf(line, sizeof(line), "%s", length);
    tile_header::set_state(view.state, line, nullptr, 0, -1);
  }
  view.running = running;
  if (running) {
    if (found.active != view.active || found.total_s != view.total_s) redraw = true;
    view.active = found.active;
    view.total_s = found.total_s;
    view.left_s = left;
    char clock[16];
    voice_timer::formatClock(left, clock, sizeof(clock));
    if (strcmp(clock, view.clock) != 0) {
      memcpy(view.clock, clock, sizeof(view.clock));
      redraw = true;
    }
    lv_area_t area;
    lv_obj_get_coords(view.bar, &area);
    const int fill_w = timer_preset::fill_width(lv_area_get_width(&area), left, found.total_s);
    if (fill_w != view.fill_w) {
      view.fill_w = fill_w;
      redraw = true;
    }
  } else {
    view.active = true;
    view.total_s = 0;
    view.left_s = 0;
    view.clock[0] = '\0';
    view.fill_w = -1;
  }
  if (redraw && view.bar) lv_obj_invalidate(view.bar);
}

lv_obj_t* render_link(lv_obj_t* parent, int col, int row, const Tile& tile) {
  lv_obj_t* card = create_card(parent, col, row, tile);
  if (!card) return nullptr;
  lv_obj_t* icon = create_icon(card, tile);
  const char* title = tile.title.length() ? tile.title.c_str() : tr().timer_default_name;
  // The Folder tile's layout: the icon circle over the name, both centered.
  const tile_icon_disc::IconTitleOffsets offsets =
      tile_icon_disc::icon_title_offsets(FONT_MDI_ICONS, tile_layout::header_title_font());
  if (icon) {
    lv_obj_align(icon, LV_ALIGN_CENTER, 0, offsets.icon);
    tile_icon_disc::add_round(card, icon);
  }
  lv_obj_t* label = lv_label_create(card);
  if (label) {
    set_label_style(label, lv_color_hex(ui_theme::text()), tile_layout::header_title_font());
    hometiles_title::tile(label, title, false);
    if (icon) lv_obj_align(label, LV_ALIGN_CENTER, 0, offsets.title);
    else lv_obj_center(label);
  }
  lv_obj_add_event_cb(card, on_link, LV_EVENT_CLICKED, nullptr);
  return card;
}

lv_obj_t* render_preset(lv_obj_t* parent, int col, int row, const Tile& tile, uint32_t preset_s) {
  lv_obj_t* card = create_card(parent, col, row, tile);
  if (!card) return nullptr;
  // The Sensor card paddings, so header and bar match the Light tile.
  lv_obj_set_style_pad_hor(card, tile_layout::scale_480(20), 0);
  lv_obj_set_style_pad_ver(card, tile_layout::scale_480(24), 0);

  View* view = new View();
  view->card = card;
  view->preset_s = preset_s;
  timer_preset::name_of(tile.title.length() ? tile.title.c_str() : tr().timer_default_name, view->name,
                        sizeof(view->name));
  const String play = getMdiChar("play");
  snprintf(view->play, sizeof(view->play), "%s", play.c_str());

  lv_obj_t* icon = create_icon(card, tile);
  if (icon) lv_obj_align(icon, LV_ALIGN_TOP_LEFT, tile_layout::scale_480(-8), tile_layout::scale_480(-8));
  // The Light tile's header beside the corner circle: the name over the
  // length (tile_header.h), one row high at every size.
  Tile shown = tile;
  if (!shown.title.length()) shown.title = tr().timer_default_name;
  const level_bar::BarBox box = level_bar::box(tile);
  const tile_header::Header header = tile_header::create(card, shown, false, box.top);
  view->state = header.state;
  if (icon) tile_icon_disc::add_round(card, icon);

  // The bar in the Light tile's place (level_bar::box); the card takes the
  // touch, the bar only draws (on_preset tells a tap on it by its area).
  if (box.width >= 8 && box.height >= 8) {
    view->bar = plain(card);
    ui_surface_style::apply_radius(view->bar, climate_layout::kControlRadius, 0);
    lv_obj_set_size(view->bar, box.width, box.height);
    lv_obj_set_pos(view->bar, climate_layout::kOuterInset - tile_layout::scale_480(20),
                   box.top - tile_layout::scale_480(24));
    lv_obj_add_event_cb(view->bar, bar_draw_cb, LV_EVENT_DRAW_MAIN, view);
  }

  lv_obj_add_event_cb(card, on_preset, LV_EVENT_CLICKED, view);
  lv_obj_add_event_cb(card, forget_view, LV_EVENT_DELETE, view);
  if (!remember_view(view)) Serial.printf("%s No free tile slot; the tile shows its timer as it is now\n", kLogPrefix);
  apply(*view, true);
  return card;
}

}  // namespace

lv_obj_t* render_timer_tile(lv_obj_t* parent, int col, int row, const Tile& tile, uint8_t index) {
  (void)index;
  const uint32_t preset_s = timer_preset::seconds_of(tile.sensor_gauge_min);
  lv_obj_t* card = preset_s ? render_preset(parent, col, row, tile, preset_s) : render_link(parent, col, row, tile);
  if (!card) Serial.printf("%s ERROR: Could not create timer card\n", kLogPrefix);
  return card;
}

namespace timer_tile {

void refresh() {
  for (View* view : g_views) {
    if (!view) continue;
    // Later than the render: the colors of the card's surface (tile_surface).
    const ui_theme::SurfaceScope surface = tile_surface::scope(view->card);
    apply(*view, false);
  }
}

}  // namespace timer_tile
