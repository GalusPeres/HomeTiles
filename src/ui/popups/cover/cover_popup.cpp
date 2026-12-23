#include "src/ui/shared/drag_frames.h"
#include "src/ui/popups/popup_shell.h"
#include "src/ui/popups/popup_open.h"
#include "src/ui/navigation/view_navigation.h"
#include "src/ui/popups/cover/cover_popup.h"

#include "src/core/config/config_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/network/mqtt/mqtt_handlers.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/tiles/runtime/tile_renderer_shared.h"
#include "src/ui/popups/camera/camera_popup.h"
#include "src/ui/popups/pin/pin_popup.h"
#include "src/ui/popups/climate/climate_popup.h"
#include "src/ui/popups/device/device_popup.h"
#include "src/ui/popups/vacuum/vacuum_popup.h"
#include "src/ui/popups/calendar/calendar_popup.h"
#include "src/ui/popups/energy/energy_popup.h"
#include "src/ui/popups/light/light_popup.h"
#include "src/ui/popups/media/media_popup.h"
#include "src/ui/popups/popup_layout.h"
#include "src/ui/popups/popup_nav_style.h"
#include "src/ui/shared/time_window.h"
#include "src/ui/popups/popup_surface.h"
#include "src/ui/popups/sensor/sensor_popup.h"
#include "src/ui/popups/weather/weather_popup.h"

#include <cmath>
#include <cstring>
#include "src/ui/shared/ui_theme.h"
#include "src/ui/shared/value_unit.h"

namespace {

enum class CoverPopupMode : uint8_t { Position, Controls };
enum class CoverChannel : uint8_t { None, Position, Tilt };
enum class CoverControlsLayout : uint8_t { None, Cross, MainLine, TiltLine };

constexpr size_t kPresetCount = 5;
constexpr uint8_t kPresetValues[kPresetCount] = {100, 75, 50, 25, 0};
constexpr const char* kPresetLabels[kPresetCount] = {
    "100%", "75%", "50%", "25%", "0%"};

struct CoverSliderView {
  CoverChannel channel = CoverChannel::None;
  lv_obj_t* column = nullptr;
  lv_obj_t* track = nullptr;
  lv_obj_t* handle = nullptr;
  lv_obj_t* handle_dash = nullptr;
  bool fill_active = false;
  int16_t fill_center_y = -1;
  // Where the finger put the handle line in the track, -1 without
  // (slider_center_y).
  int16_t finger_y = -1;
};

struct CoverPopupContext {
  String entity_id;
  String device_class;
  CoverState state;
  CoverPopupMode mode = CoverPopupMode::Position;
  // Card color of the last opening; state updates never change it.
  uint32_t card_color = popup_surface::default_card();
  // The state color of icon, sliders and buttons (cover_accent): the cover
  // color (kHaCoverActive) or the inactive grey.
  uint32_t accent = 0x926BC7;
  CoverChannel dragging_channel = CoverChannel::None;
  CoverChannel protected_channel = CoverChannel::None;
  lv_obj_t* overlay = nullptr;
  lv_obj_t* card = nullptr;
  lv_obj_t* close_button = nullptr;
  lv_obj_t* icon_label = nullptr;
  lv_obj_t* title_label = nullptr;
  lv_obj_t* top_value_label = nullptr;
  lv_obj_t* top_value_unit = nullptr;  // value_unit.h
  lv_obj_t* main_panel = nullptr;
  lv_obj_t* position_panel = nullptr;
  lv_obj_t* controls_panel = nullptr;
  CoverSliderView position_slider;
  CoverSliderView tilt_slider;
  lv_obj_t* position_presets[kPresetCount] = {};
  lv_obj_t* tilt_presets[kPresetCount] = {};
  lv_obj_t* main_open_button = nullptr;
  lv_obj_t* main_open_icon = nullptr;
  lv_obj_t* main_close_button = nullptr;
  lv_obj_t* main_close_icon = nullptr;
  lv_obj_t* tilt_open_button = nullptr;
  lv_obj_t* tilt_open_icon = nullptr;
  lv_obj_t* tilt_close_button = nullptr;
  lv_obj_t* tilt_close_icon = nullptr;
  lv_obj_t* stop_button = nullptr;
  lv_obj_t* stop_icon = nullptr;
  lv_obj_t* mode_row = nullptr;
  lv_obj_t* position_mode_button = nullptr;
  lv_obj_t* position_mode_icon = nullptr;
  lv_obj_t* controls_mode_button = nullptr;
  lv_obj_t* controls_mode_icon = nullptr;
  bool suppress_events = false;
  bool user_dragging = false;
  uint32_t block_remote_until_ms = 0;
  lv_timer_t* remote_apply_timer = nullptr;
  CoverPopupInit pending_remote_init;
  bool has_pending_remote = false;
};

CoverPopupContext* g_ctx = nullptr;

#if defined(DEVICE_LAYOUT_480X480)
constexpr int kContentLiftY = 6;
#else
constexpr int kContentLiftY = 0;
#endif

constexpr int kVerticalSliderWidth = popup_layout::contentScale(160);
constexpr int kVerticalSliderHeight = popup_layout::contentScale(340);
constexpr int kVerticalSliderRadius = popup_layout::contentScale(32);
constexpr int kSliderColumnGap = popup_layout::contentScale(42);
constexpr int kPresetButtonWidth = popup_layout::contentScale(84);
constexpr int kPresetButtonHeight = kVerticalSliderRadius * 2;
constexpr int kPresetButtonGap = kSliderColumnGap;
constexpr int kSliderColumnWidth =
    kVerticalSliderWidth + kPresetButtonGap + kPresetButtonWidth;
constexpr int kSliderDashWidth = popup_layout::contentScale(46);
constexpr int kSliderDashHeight = popup_layout::contentScale(4);
constexpr int kTiltGapTopHeight = popup_layout::contentScale(11);
constexpr int kTiltGapBottomHeight = popup_layout::contentScale(3);
constexpr int kTiltGapPitch = popup_layout::contentScale(18);
constexpr int kModeButtonSize = popup_layout::scale(92);
constexpr int kModeButtonGap = popup_layout::scale(28);
constexpr int kModeButtonTouchPad = popup_layout::scale(10);
constexpr int kActionButtonSize = kModeButtonSize;
constexpr int kActionButtonGapRaw =
    (kVerticalSliderHeight - (3 * kActionButtonSize)) / 2;
constexpr int kActionButtonGap =
    kActionButtonGapRaw > 0 ? kActionButtonGapRaw : 0;
constexpr uint32_t kRemoteBlockMs = 1500;
constexpr uint32_t kHaCoverActive = 0x926BC7;
// A closed cover: the resting grey of the theme (ui_theme::icon_rest).
inline uint32_t ha_cover_inactive() { return ui_theme::icon_rest(); }

bool has_feature(const CoverPopupContext* ctx, uint8_t feature) {
  return ctx && (ctx->state.supported_features & feature) != 0;
}

bool has_position_mode(const CoverPopupContext* ctx) {
  return has_feature(ctx, COVER_FEATURE_SET_POSITION) ||
         has_feature(ctx, COVER_FEATURE_SET_TILT_POSITION);
}

bool has_controls_mode(const CoverPopupContext* ctx) {
  if (!ctx) return false;
  constexpr uint8_t kControlFeatures =
      COVER_FEATURE_OPEN | COVER_FEATURE_CLOSE | COVER_FEATURE_STOP |
      COVER_FEATURE_OPEN_TILT | COVER_FEATURE_CLOSE_TILT |
      COVER_FEATURE_STOP_TILT;
  return (ctx->state.supported_features & kControlFeatures) != 0;
}

CoverControlsLayout controls_layout(const CoverPopupContext* ctx) {
  const bool has_main_direction =
      has_feature(ctx, COVER_FEATURE_OPEN) ||
      has_feature(ctx, COVER_FEATURE_CLOSE);
  const bool has_tilt_direction =
      has_feature(ctx, COVER_FEATURE_OPEN_TILT) ||
      has_feature(ctx, COVER_FEATURE_CLOSE_TILT);
  if (has_main_direction && has_tilt_direction) {
    return CoverControlsLayout::Cross;
  }
  if (has_main_direction) return CoverControlsLayout::MainLine;
  if (has_tilt_direction) return CoverControlsLayout::TiltLine;
  return CoverControlsLayout::None;
}

bool horizontal_cover(const CoverPopupContext* ctx) {
  if (!ctx) return false;
  return ctx->device_class == "awning" || ctx->device_class == "curtain" ||
         ctx->device_class == "door" || ctx->device_class == "gate";
}

// Like the tile (cover renderer cover_icon_active): closed stays in the
// active color, only unknown and unavailable turn grey.
bool cover_icon_is_active(const CoverState& state) {
  return state.valid && state.available &&
         strcmp(state.state, "unknown") != 0 &&
         strcmp(state.state, "unavailable") != 0;
}

// Home Assistant colors the whole Cover by its state (stateColorCss: icon,
// sliders and buttons alike): the cover color for every known state, the
// inactive grey for unknown and unavailable, like the tile's icon and bar
// (cover renderer cover_icon_color: unavailable is the theme's one
// unavailable grey, so header, sliders and buttons match the tile).
uint32_t cover_accent(const CoverState& state) {
  if (state.valid && !state.available) return ui_theme::unavailable_icon(ha_cover_inactive());
  return cover_icon_is_active(state) ? kHaCoverActive : ha_cover_inactive();
}

void set_hidden(lv_obj_t* obj, bool hidden) {
  if (!obj) return;
  if (hidden) {
    lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
  } else {
    lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
  }
}

void set_disabled(lv_obj_t* obj, bool disabled) {
  if (!obj) return;
  if (disabled) {
    lv_obj_add_state(obj, LV_STATE_DISABLED);
  } else {
    lv_obj_clear_state(obj, LV_STATE_DISABLED);
  }
}

void align_vertical_controls(lv_obj_t* const* buttons, size_t count) {
  if (!buttons || count == 0) return;
  const int step = kActionButtonSize + kActionButtonGap;
  const int first_y = -static_cast<int>((count - 1) * step) / 2;
  for (size_t i = 0; i < count; ++i) {
    lv_obj_align(buttons[i], LV_ALIGN_CENTER, 0,
                 first_y + static_cast<int>(i) * step);
  }
}

void align_control_buttons(CoverPopupContext* ctx,
                           CoverControlsLayout layout,
                           bool show_main_open, bool show_main_close,
                           bool show_tilt_open, bool show_tilt_close,
                           bool show_stop) {
  if (!ctx) return;
  const int step = kActionButtonSize + kActionButtonGap;
  if (layout == CoverControlsLayout::Cross) {
    lv_obj_align(ctx->main_open_button, LV_ALIGN_CENTER, 0, -step);
    lv_obj_align(ctx->main_close_button, LV_ALIGN_CENTER, 0, step);
    lv_obj_align(ctx->tilt_close_button, LV_ALIGN_CENTER, -step, 0);
    lv_obj_align(ctx->tilt_open_button, LV_ALIGN_CENTER, step, 0);
    lv_obj_align(ctx->stop_button, LV_ALIGN_CENTER, 0, 0);
    return;
  }

  lv_obj_t* line[3] = {};
  size_t count = 0;
  if (layout == CoverControlsLayout::MainLine) {
    if (show_main_open) line[count++] = ctx->main_open_button;
    if (show_stop) line[count++] = ctx->stop_button;
    if (show_main_close) line[count++] = ctx->main_close_button;
  } else if (layout == CoverControlsLayout::TiltLine) {
    if (show_tilt_open) line[count++] = ctx->tilt_open_button;
    if (show_stop) line[count++] = ctx->stop_button;
    if (show_tilt_close) line[count++] = ctx->tilt_close_button;
  }
  align_vertical_controls(line, count);
}

void set_icon(lv_obj_t* label, const char* name) {
  if (!label) return;
  lv_label_set_text(label, getMdiChar(name).c_str());
}

CoverSliderView* slider_for_channel(CoverPopupContext* ctx,
                                    CoverChannel channel) {
  if (!ctx) return nullptr;
  if (channel == CoverChannel::Position) return &ctx->position_slider;
  if (channel == CoverChannel::Tilt) return &ctx->tilt_slider;
  return nullptr;
}

bool channel_has_value(const CoverPopupContext* ctx, CoverChannel channel) {
  if (!ctx) return false;
  return channel == CoverChannel::Position ? ctx->state.has_position
                                           : ctx->state.has_tilt_position;
}

uint8_t channel_value(const CoverPopupContext* ctx, CoverChannel channel) {
  if (!ctx) return 0;
  return channel == CoverChannel::Position ? ctx->state.position
                                           : ctx->state.tilt_position;
}

void set_channel_value(CoverPopupContext* ctx, CoverChannel channel,
                       uint8_t value) {
  if (!ctx) return;
  if (channel == CoverChannel::Position) {
    ctx->state.has_position = true;
    ctx->state.position = value;
  } else if (channel == CoverChannel::Tilt) {
    ctx->state.has_tilt_position = true;
    ctx->state.tilt_position = value;
  }
}

void update_top_value(CoverPopupContext* ctx) {
  if (!ctx || !ctx->top_value_label) return;
  const String display_state = ctx->state.available
                                   ? String(ctx->state.state)
                                   : String("unavailable");
  String text = i18n::cover_state_label(
      configManager.getConfig().language, display_state);
  // The position's percent a step smaller after it (value_unit.h, user
  // 2026-10-26).
  String unit;
  if (ctx->state.has_position) {
    text += "  \xC2\xB7  ";
    text += String(ctx->state.position);
    unit = "%";
  } else if (ctx->state.has_tilt_position) {
    text += "  \xC2\xB7  ";
    text += String(ctx->state.tilt_position);
    unit = "%";
  }
  value_unit::show(ctx->top_value_label, ctx->top_value_unit, text, unit);
}

int slider_center_y_for_value(uint8_t value) {
  const int min_center_y = kVerticalSliderRadius;
  const int max_center_y = kVerticalSliderHeight - kVerticalSliderRadius;
  const int usable_range = max_center_y - min_center_y;
  if (usable_range <= 0 || value >= 100) return min_center_y;
  if (value == 0) return max_center_y;
  const float progress = static_cast<float>(100 - value) / 100.0f;
  return min_center_y + static_cast<int>(
                            lroundf(progress * static_cast<float>(usable_range)));
}

uint8_t slider_value_from_point(lv_obj_t* track, const lv_point_t& point) {
  if (!track) return 0;
  lv_area_t area;
  lv_obj_get_coords(track, &area);
  const int min_center_y = area.y1 + kVerticalSliderRadius;
  const int max_center_y = area.y2 - kVerticalSliderRadius + 1;
  if (point.y <= min_center_y) return 100;
  if (point.y >= max_center_y) return 0;
  const int usable_range = max_center_y - min_center_y;
  if (usable_range <= 0) return 100;
  const float progress = static_cast<float>(point.y - min_center_y) /
                         static_cast<float>(usable_range);
  int value = 100 - static_cast<int>(lroundf(progress * 100.0f));
  if (value < 0) value = 0;
  if (value > 100) value = 100;
  return static_cast<uint8_t>(value);
}

// The handle line's middle for a value: where the finger put it as long as
// that place reads as the value, so it goes with the finger instead of from
// percent to percent (user 2026-12-23).
int slider_center_y(const CoverSliderView& view, uint8_t value) {
  if (view.finger_y >= kVerticalSliderRadius && view.finger_y <= kVerticalSliderHeight - kVerticalSliderRadius) {
    lv_area_t area;
    lv_obj_get_coords(view.track, &area);
    if (slider_value_from_point(view.track, {area.x1, area.y1 + view.finger_y}) == value) return view.finger_y;
  }
  return slider_center_y_for_value(value);
}

void update_position_fill(CoverPopupContext* ctx) {
  if (!ctx || !ctx->position_slider.track) return;
  CoverSliderView& view = ctx->position_slider;
  const bool active = ctx->state.has_position;
  const int center_y = active
                           ? slider_center_y(view, ctx->state.position)
                           : -1;
  if (view.fill_active == active && view.fill_center_y == center_y) return;
  const bool old_active = view.fill_active;
  const int old_center_y = view.fill_center_y;
  view.fill_active = active;
  view.fill_center_y = static_cast<int16_t>(center_y);

  lv_area_t area;
  lv_obj_get_coords(view.track, &area);
  const int track_height = lv_area_get_height(&area);
  if (track_height <= 0) return;
  int local_y1 = 0;
  int local_y2 = track_height - 1;
  if (old_active && active) {
    const int upper = old_center_y < center_y ? old_center_y : center_y;
    const int lower = old_center_y > center_y ? old_center_y : center_y;
    local_y1 = upper - kVerticalSliderRadius;
    local_y2 = lower + kVerticalSliderRadius - 1;
  } else if (old_active) {
    local_y2 = old_center_y + kVerticalSliderRadius - 1;
  } else if (active) {
    local_y2 = center_y + kVerticalSliderRadius - 1;
  }
  if (local_y1 < 0) local_y1 = 0;
  if (local_y2 >= track_height) local_y2 = track_height - 1;
  lv_area_t dirty = {
      area.x1,
      static_cast<lv_coord_t>(area.y1 + local_y1),
      area.x2,
      static_cast<lv_coord_t>(area.y1 + local_y2),
  };
  lv_obj_invalidate_area(view.track, &dirty);
}

void update_tilt_handle(CoverPopupContext* ctx) {
  if (!ctx || !ctx->tilt_slider.handle) return;
  const uint8_t value = ctx->state.has_tilt_position
                            ? ctx->state.tilt_position
                            : 50;
  const int center_y = slider_center_y(ctx->tilt_slider, value);
  lv_obj_set_pos(ctx->tilt_slider.handle, 0,
                 center_y - kVerticalSliderRadius);
}

// The buttons follow the sliders (user 2026-10-01): the circle step of the
// state color, whether the cover is open or closed (popup_nav_style::fill
// with cover_accent, the tile's circle options).
void cover_fill(uint32_t card_color, uint32_t accent, lv_color_t& color, lv_opa_t& opa) {
  popup_nav_style::fill(popup_surface::card(card_color), lv_color_hex(accent), color, opa);
}

// The selected position chip and a pressed one show the cover fill.
void update_preset_group(lv_obj_t* const* buttons, bool enabled,
                         bool has_value, uint8_t value, uint32_t card_color,
                         uint32_t accent) {
  if (!buttons) return;
  lv_color_t fill;
  lv_opa_t opa;
  cover_fill(card_color, accent, fill, opa);
  for (size_t i = 0; i < kPresetCount; ++i) {
    lv_obj_t* button = buttons[i];
    if (!button) continue;
    const bool active = has_value && value == kPresetValues[i];
    set_disabled(button, !enabled);
    popup_nav_style::set_bg(button, fill, active ? opa : static_cast<lv_opa_t>(LV_OPA_TRANSP), LV_PART_MAIN);
    popup_nav_style::set_bg(button, fill, opa, LV_PART_MAIN | LV_STATE_PRESSED);
    popup_nav_style::no_press_filter(button, LV_PART_MAIN | LV_STATE_PRESSED);
  }
}

bool is_preset_value(uint8_t value) {
  for (uint8_t preset : kPresetValues) {
    if (value == preset) return true;
  }
  return false;
}

void update_position_ui(CoverPopupContext* ctx) {
  if (!ctx) return;
  const bool enabled = ctx->state.valid && ctx->state.available;
  const bool show_position =
      has_feature(ctx, COVER_FEATURE_SET_POSITION);
  const bool show_tilt =
      has_feature(ctx, COVER_FEATURE_SET_TILT_POSITION);
  set_hidden(ctx->position_slider.column, !show_position);
  set_hidden(ctx->tilt_slider.column, !show_tilt);
  set_disabled(ctx->position_slider.track, !enabled || !show_position);
  set_disabled(ctx->tilt_slider.track, !enabled || !show_tilt);
  update_position_fill(ctx);
  update_tilt_handle(ctx);
  update_preset_group(ctx->position_presets, enabled && show_position,
                      ctx->state.has_position, ctx->state.position, ctx->card_color, ctx->accent);
  update_preset_group(ctx->tilt_presets, enabled && show_tilt,
                      ctx->state.has_tilt_position,
                      ctx->state.tilt_position, ctx->card_color, ctx->accent);
}

void update_controls_ui(CoverPopupContext* ctx) {
  if (!ctx) return;
  const bool enabled = ctx->state.valid && ctx->state.available;
  const bool assumed = ctx->state.assumed_state;
  const CoverControlsLayout layout = controls_layout(ctx);
  const bool show_main_open =
      layout != CoverControlsLayout::TiltLine &&
      has_feature(ctx, COVER_FEATURE_OPEN);
  const bool show_main_close =
      layout != CoverControlsLayout::TiltLine &&
      has_feature(ctx, COVER_FEATURE_CLOSE);
  const bool show_tilt_open =
      layout != CoverControlsLayout::MainLine &&
      has_feature(ctx, COVER_FEATURE_OPEN_TILT);
  const bool show_tilt_close =
      layout != CoverControlsLayout::MainLine &&
      has_feature(ctx, COVER_FEATURE_CLOSE_TILT);
  const bool show_stop =
      layout == CoverControlsLayout::Cross
          ? has_feature(ctx, COVER_FEATURE_STOP) ||
                has_feature(ctx, COVER_FEATURE_STOP_TILT)
          : layout == CoverControlsLayout::MainLine
                ? has_feature(ctx, COVER_FEATURE_STOP)
                : layout == CoverControlsLayout::TiltLine
                      ? has_feature(ctx, COVER_FEATURE_STOP_TILT)
                      : false;

  set_hidden(ctx->main_open_button, !show_main_open);
  set_hidden(ctx->main_close_button, !show_main_close);
  set_hidden(ctx->tilt_open_button, !show_tilt_open);
  set_hidden(ctx->tilt_close_button, !show_tilt_close);
  set_hidden(ctx->stop_button, !show_stop);
  align_control_buttons(ctx, layout, show_main_open, show_main_close,
                        show_tilt_open, show_tilt_close, show_stop);

  bool main_open_disabled = !enabled;
  bool main_close_disabled = !enabled;
  bool tilt_open_disabled = !enabled;
  bool tilt_close_disabled = !enabled;
  if (!assumed && ctx->state.has_position) {
    main_open_disabled = main_open_disabled || ctx->state.position >= 100;
    main_close_disabled = main_close_disabled || ctx->state.position == 0;
  }
  if (!assumed && ctx->state.has_tilt_position) {
    tilt_open_disabled =
        tilt_open_disabled || ctx->state.tilt_position >= 100;
    tilt_close_disabled =
        tilt_close_disabled || ctx->state.tilt_position == 0;
  }
  if (!assumed) {
    main_open_disabled =
        main_open_disabled || strcmp(ctx->state.state, "opening") == 0;
    main_close_disabled =
        main_close_disabled || strcmp(ctx->state.state, "closing") == 0 ||
        strcmp(ctx->state.state, "closed") == 0;
  }

  set_disabled(ctx->main_open_button, main_open_disabled);
  set_disabled(ctx->main_close_button, main_close_disabled);
  set_disabled(ctx->tilt_open_button, tilt_open_disabled);
  set_disabled(ctx->tilt_close_button, tilt_close_disabled);
  set_disabled(ctx->stop_button, !enabled);

  if (horizontal_cover(ctx)) {
    set_icon(ctx->main_open_icon, "arrow-expand-horizontal");
    set_icon(ctx->main_close_icon, "arrow-collapse-horizontal");
  } else {
    set_icon(ctx->main_open_icon, "arrow-up");
    set_icon(ctx->main_close_icon, "arrow-down");
  }
  set_icon(ctx->tilt_close_icon, "arrow-bottom-left");
  set_icon(ctx->tilt_open_icon, "arrow-top-right");
}

// The selected mode button and a pressed one show the cover fill.
void style_mode_button(lv_obj_t* button, lv_obj_t* icon, bool active,
                       bool enabled, uint32_t card_color, uint32_t accent) {
  if (!button) return;
  lv_color_t fill;
  lv_opa_t opa;
  cover_fill(card_color, accent, fill, opa);
  popup_nav_style::set_bg(button, fill, enabled && active ? opa : static_cast<lv_opa_t>(LV_OPA_TRANSP),
                          LV_PART_MAIN);
  popup_nav_style::set_bg(button, fill, enabled ? opa : static_cast<lv_opa_t>(LV_OPA_TRANSP),
                          LV_PART_MAIN | LV_STATE_PRESSED);
  popup_nav_style::no_press_filter(button, LV_PART_MAIN | LV_STATE_PRESSED);
  if (icon) {
    lv_obj_set_style_text_color(
        icon,
        enabled ? lv_color_hex(ui_theme::text())
                : popup_surface::lighter(card_color, popup_surface::kDisabled),
        0);
  }
}

void style_mode_buttons(CoverPopupContext* ctx) {
  if (!ctx) return;
  const bool position_available = has_position_mode(ctx);
  const bool controls_available = has_controls_mode(ctx);
  style_mode_button(ctx->position_mode_button, ctx->position_mode_icon,
                    ctx->mode == CoverPopupMode::Position &&
                        position_available,
                    position_available, ctx->card_color, ctx->accent);
  style_mode_button(ctx->controls_mode_button, ctx->controls_mode_icon,
                    ctx->mode == CoverPopupMode::Controls &&
                        controls_available,
                    controls_available, ctx->card_color, ctx->accent);
}

// Arrows and stop rest on the cover fill; a press shows one more step
// (popup_nav_style::fill_raised). Only a change touches their style.
void style_action_buttons(CoverPopupContext* ctx) {
  if (!ctx) return;
  lv_color_t fill, raised;
  lv_opa_t opa, raised_opa;
  cover_fill(ctx->card_color, ctx->accent, fill, opa);
  popup_nav_style::fill_raised(popup_surface::card(ctx->card_color), lv_color_hex(ctx->accent), raised,
                               raised_opa);
  for (lv_obj_t* button : {ctx->main_open_button, ctx->main_close_button, ctx->tilt_close_button,
                           ctx->tilt_open_button, ctx->stop_button}) {
    if (!button) continue;
    popup_nav_style::set_bg(button, fill, opa, LV_PART_MAIN);
    popup_nav_style::set_bg(button, raised, raised_opa, LV_PART_MAIN | LV_STATE_PRESSED);
    popup_nav_style::no_press_filter(button, LV_PART_MAIN | LV_STATE_PRESSED);
  }
}

void update_mode_visibility(CoverPopupContext* ctx) {
  if (!ctx) return;
  const bool position_available = has_position_mode(ctx);
  const bool controls_available = has_controls_mode(ctx);
  if (ctx->mode == CoverPopupMode::Position && !position_available) {
    ctx->mode = CoverPopupMode::Controls;
  } else if (ctx->mode == CoverPopupMode::Controls &&
             !controls_available) {
    ctx->mode = CoverPopupMode::Position;
  }
  const bool position_active =
      ctx->mode == CoverPopupMode::Position && position_available;
  const bool controls_active =
      ctx->mode == CoverPopupMode::Controls && controls_available;
  const bool show_mode_switch = position_available && controls_available;
  set_hidden(ctx->position_panel, !position_active);
  set_hidden(ctx->controls_panel, !controls_active);
  set_hidden(ctx->mode_row, !show_mode_switch);
  set_hidden(ctx->position_mode_button, !show_mode_switch);
  set_hidden(ctx->controls_mode_button, !show_mode_switch);
  style_mode_buttons(ctx);
  style_action_buttons(ctx);
}

// The tracks are created once in the cover color; a state color change
// recolors them and the buttons (preset chips follow in update_position_ui).
void apply_accent(CoverPopupContext* ctx, uint32_t accent) {
  if (!ctx || ctx->accent == accent) return;
  ctx->accent = accent;
  for (lv_obj_t* track : {ctx->position_slider.track, ctx->tilt_slider.track}) {
    if (track) lv_obj_set_style_bg_color(track, lv_color_hex(accent), 0);
  }
  style_mode_buttons(ctx);
  style_action_buttons(ctx);
}

void refresh_popup(CoverPopupContext* ctx) {
  if (!ctx) return;
  apply_accent(ctx, cover_accent(ctx->state));
  update_top_value(ctx);
  update_position_ui(ctx);
  update_controls_ui(ctx);
  update_mode_visibility(ctx);
  if (ctx->icon_label) {
    lv_obj_set_style_text_color(ctx->icon_label, lv_color_hex(ctx->accent), 0);
  }
  // The header's arrow pulses while the Cover moves, like the tile; before
  // the shell shows (an opening) the show paths call it again.
  popup_shell_pulse_icon(ctx->card, cover_state_moving(ctx->state));
}

void apply_init(CoverPopupContext* ctx, const CoverPopupInit& init) {
  if (!ctx) return;
  const bool entity_changed =
      !ctx->entity_id.equalsIgnoreCase(init.entity_id);
  ctx->entity_id = init.entity_id;
  ctx->state = init.state;
  ctx->device_class = init.state.device_class;
  ctx->device_class.toLowerCase();
  if (entity_changed) {
    ctx->mode = has_position_mode(ctx) ? CoverPopupMode::Position
                                       : CoverPopupMode::Controls;
  }
  if (ctx->title_label) {
    hometiles_title::set(ctx->title_label, init.title.c_str());
  }
  if (ctx->icon_label) {
    set_hidden(ctx->icon_label, !init.icon_visible);
    if (init.icon_visible) {
      lv_label_set_text(ctx->icon_label,
                        getMdiChar(init.icon_name).c_str());
    }
  }
  popup_layout::alignHeader(ctx->card, ctx->title_label, ctx->icon_label);
  refresh_popup(ctx);
}

bool remote_update_blocked(const CoverPopupContext* ctx) {
  if (!ctx) return false;
  if (ctx->user_dragging) return true;
  return time_window::active(ctx->block_remote_until_ms, millis(),
                             kRemoteBlockMs);
}

void cancel_deferred_remote_apply(CoverPopupContext* ctx) {
  if (!ctx) return;
  if (ctx->remote_apply_timer) {
    lv_timer_delete(ctx->remote_apply_timer);
    ctx->remote_apply_timer = nullptr;
  }
  ctx->has_pending_remote = false;
}

void remote_apply_timer_cb(lv_timer_t* timer) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  CoverPopupContext* ctx =
      static_cast<CoverPopupContext*>(lv_timer_get_user_data(timer));
  if (!ctx) {
    lv_timer_delete(timer);
    return;
  }
  if (remote_update_blocked(ctx)) {
    const uint32_t now = millis();
    const uint32_t remaining =
        ctx->user_dragging ? 50 : ctx->block_remote_until_ms - now + 20;
    lv_timer_set_period(timer, remaining);
    lv_timer_reset(timer);
    return;
  }

  ctx->remote_apply_timer = nullptr;
  lv_timer_delete(timer);
  if (!ctx->has_pending_remote) return;
  CoverPopupInit pending = ctx->pending_remote_init;
  ctx->has_pending_remote = false;
  ctx->block_remote_until_ms = 0;
  ctx->protected_channel = CoverChannel::None;
  if (!ctx->card || lv_obj_has_flag(ctx->card, LV_OBJ_FLAG_HIDDEN) ||
      !ctx->entity_id.equalsIgnoreCase(pending.entity_id)) {
    return;
  }
  apply_init(ctx, pending);
}

void defer_remote_apply(CoverPopupContext* ctx,
                        const CoverPopupInit& init) {
  if (!ctx) return;
  ctx->pending_remote_init = init;
  ctx->has_pending_remote = true;
  const uint32_t now = millis();
  const uint32_t delay_ms =
      ctx->user_dragging ? 50 : ctx->block_remote_until_ms - now + 20;
  if (ctx->remote_apply_timer) {
    lv_timer_set_period(ctx->remote_apply_timer, delay_ms);
    lv_timer_reset(ctx->remote_apply_timer);
    return;
  }
  ctx->remote_apply_timer =
      lv_timer_create(remote_apply_timer_cb, delay_ms, ctx);
}

void publish_action(CoverPopupContext* ctx, const char* command,
                    int value = -1,
                    CoverChannel channel = CoverChannel::None) {
  if (!ctx || !ctx->state.available || !command) return;
  mqttPublishCoverCommand(ctx->entity_id.c_str(), command, value);
  if (value >= 0 && channel != CoverChannel::None) {
    ctx->protected_channel = channel;
    ctx->block_remote_until_ms = millis() + kRemoteBlockMs;
  } else {
    ctx->protected_channel = CoverChannel::None;
    ctx->block_remote_until_ms = 0;
    cancel_deferred_remote_apply(ctx);
  }
}

void publish_channel_value(CoverPopupContext* ctx, CoverChannel channel) {
  if (!ctx || channel == CoverChannel::None) return;
  publish_action(ctx,
                 channel == CoverChannel::Position
                     ? "set_cover_position"
                     : "set_cover_tilt_position",
                 channel_value(ctx, channel), channel);
}

void on_preset(lv_event_t* event) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
  CoverPopupContext* ctx = static_cast<CoverPopupContext*>(
      lv_event_get_user_data(event));
  if (!ctx || !ctx->state.valid || !ctx->state.available) return;
  lv_obj_t* target =
      static_cast<lv_obj_t*>(lv_event_get_current_target(event));

  for (size_t i = 0; i < kPresetCount; ++i) {
    CoverChannel channel = CoverChannel::None;
    if (target == ctx->position_presets[i]) {
      channel = CoverChannel::Position;
    } else if (target == ctx->tilt_presets[i]) {
      channel = CoverChannel::Tilt;
    }
    if (channel == CoverChannel::None) continue;
    if ((channel == CoverChannel::Position &&
         !has_feature(ctx, COVER_FEATURE_SET_POSITION)) ||
        (channel == CoverChannel::Tilt &&
         !has_feature(ctx, COVER_FEATURE_SET_TILT_POSITION))) {
      return;
    }

    // A preset only sends, like the open and close buttons: the slider keeps
    // showing the reported position and follows the cover on its way, like
    // Home Assistant. Only a slider the finger moves shows its own value
    // (user 2026-10-02: the slider jumped to the preset and back).
    publish_action(ctx,
                   channel == CoverChannel::Position
                       ? "set_cover_position"
                       : "set_cover_tilt_position",
                   kPresetValues[i]);
    return;
  }
}

void on_action(lv_event_t* event) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
  CoverPopupContext* ctx = static_cast<CoverPopupContext*>(
      lv_event_get_user_data(event));
  if (!ctx) return;
  lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_target(event));
  if (target == ctx->main_open_button) {
    publish_action(ctx, "open_cover");
  } else if (target == ctx->main_close_button) {
    publish_action(ctx, "close_cover");
  } else if (target == ctx->tilt_open_button) {
    publish_action(ctx, "open_cover_tilt");
  } else if (target == ctx->tilt_close_button) {
    publish_action(ctx, "close_cover_tilt");
  } else if (target == ctx->stop_button) {
    if (has_feature(ctx, COVER_FEATURE_STOP)) {
      publish_action(ctx, "stop_cover");
    }
    if (has_feature(ctx, COVER_FEATURE_STOP_TILT)) {
      publish_action(ctx, "stop_cover_tilt");
    }
  }
}

void apply_slider_point(CoverPopupContext* ctx, CoverChannel channel,
                        const lv_point_t& point) {
  CoverSliderView* view = slider_for_channel(ctx, channel);
  if (!ctx || !view || !view->track) return;
  const uint8_t value = slider_value_from_point(view->track, point);
  const bool had_value = channel_has_value(ctx, channel);
  const uint8_t old_value = channel_value(ctx, channel);
  lv_area_t track_area;
  lv_obj_get_coords(view->track, &track_area);
  view->finger_y = static_cast<int16_t>(LV_CLAMP(-1, point.y - track_area.y1, INT16_MAX));
  if (had_value && old_value == value) {
    if (channel == CoverChannel::Position) update_position_fill(ctx);
    else update_tilt_handle(ctx);
    return;
  }
  set_channel_value(ctx, channel, value);
  update_top_value(ctx);
  if (channel == CoverChannel::Position) {
    update_position_fill(ctx);
  } else {
    update_tilt_handle(ctx);
  }
  // Preset styling changes only when entering or leaving an exact preset.
  // This keeps the indicator live without restyling five buttons per pixel.
  if (is_preset_value(value) ||
      (had_value && is_preset_value(old_value))) {
    update_preset_group(
        channel == CoverChannel::Position ? ctx->position_presets
                                          : ctx->tilt_presets,
        true, true, value, ctx->card_color, ctx->accent);
  }
}

void commit_slider(CoverPopupContext* ctx, CoverChannel channel) {
  // The position or tilt goes out once, on release, like Home Assistant's
  // cover sliders (ha-state-control-cover-position: value-changed only).
  // Commands while dragging restart a motor every time, and a Cover that
  // answers each command at once (a template without state) reported the
  // target early.
  if (!ctx || channel == CoverChannel::None) return;
  update_preset_group(
      channel == CoverChannel::Position ? ctx->position_presets
                                        : ctx->tilt_presets,
      true, channel_has_value(ctx, channel), channel_value(ctx, channel), ctx->card_color, ctx->accent);
  publish_channel_value(ctx, channel);
}

void on_slider_track(lv_event_t* event) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  CoverPopupContext* ctx = static_cast<CoverPopupContext*>(
      lv_event_get_user_data(event));
  if (!ctx || ctx->suppress_events) return;
  const lv_event_code_t code = lv_event_get_code(event);
  if (code != LV_EVENT_PRESSED && code != LV_EVENT_PRESSING &&
      code != LV_EVENT_RELEASED && code != LV_EVENT_PRESS_LOST) {
    return;
  }
  lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_target(event));
  CoverChannel channel = CoverChannel::None;
  if (target == ctx->position_slider.track) {
    channel = CoverChannel::Position;
  } else if (target == ctx->tilt_slider.track) {
    channel = CoverChannel::Tilt;
  }
  if (channel == CoverChannel::None) return;

  if (code == LV_EVENT_PRESSED) {
    ctx->user_dragging = true;
    ctx->dragging_channel = channel;
  }
  lv_indev_t* indev = lv_indev_get_act();
  if (indev) {
    lv_point_t point;
    lv_indev_get_point(indev, &point);
    apply_slider_point(ctx, channel, point);
  }
  if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
    ctx->user_dragging = false;
    ctx->dragging_channel = CoverChannel::None;
    commit_slider(ctx, channel);
  }
}

void on_position_slider_draw(lv_event_t* event) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  if (lv_event_get_code(event) != LV_EVENT_DRAW_MAIN) return;
  CoverPopupContext* ctx = static_cast<CoverPopupContext*>(
      lv_event_get_user_data(event));
  if (!ctx || !ctx->position_slider.fill_active ||
      ctx->position_slider.fill_center_y < 0) {
    return;
  }
  lv_layer_t* layer = lv_event_get_layer(event);
  if (!layer) return;
  lv_area_t area;
  lv_obj_get_coords(ctx->position_slider.track, &area);
  const lv_coord_t center_y = static_cast<lv_coord_t>(
      area.y1 + ctx->position_slider.fill_center_y);
  const lv_coord_t top_center_y = static_cast<lv_coord_t>(
      area.y1 + kVerticalSliderRadius);

  lv_draw_rect_dsc_t fill;
  lv_draw_rect_dsc_init(&fill);
  fill.base.layer = layer;
  fill.bg_color = lv_color_hex(ctx->accent);
  fill.bg_opa = LV_OPA_COVER;
  fill.border_opa = LV_OPA_TRANSP;
  fill.radius = kVerticalSliderRadius;
  lv_area_t top_cap = {
      area.x1,
      static_cast<lv_coord_t>(top_center_y - kVerticalSliderRadius),
      area.x2,
      static_cast<lv_coord_t>(top_center_y + kVerticalSliderRadius - 1),
  };
  lv_draw_rect(layer, &fill, &top_cap);
  lv_area_t moving_cap = {
      area.x1,
      static_cast<lv_coord_t>(center_y - kVerticalSliderRadius),
      area.x2,
      static_cast<lv_coord_t>(center_y + kVerticalSliderRadius - 1),
  };
  lv_draw_rect(layer, &fill, &moving_cap);
  fill.radius = 0;
  lv_area_t middle = {area.x1, top_center_y, area.x2, center_y};
  lv_draw_rect(layer, &fill, &middle);

  // The notch is cut out of the opaque fill in the current card color.
  lv_draw_rect_dsc_t dash;
  lv_draw_rect_dsc_init(&dash);
  dash.base.layer = layer;
  dash.bg_color = popup_surface::card(ctx->card_color);
  dash.bg_opa = LV_OPA_COVER;
  dash.border_opa = LV_OPA_TRANSP;
  dash.radius = LV_RADIUS_CIRCLE;
  const lv_coord_t dash_x1 = static_cast<lv_coord_t>(
      area.x1 + ((lv_area_get_width(&area) - kSliderDashWidth) / 2));
  const lv_coord_t dash_y1 = static_cast<lv_coord_t>(
      center_y - (kSliderDashHeight / 2));
  lv_area_t dash_area = {
      dash_x1,
      dash_y1,
      static_cast<lv_coord_t>(dash_x1 + kSliderDashWidth - 1),
      static_cast<lv_coord_t>(dash_y1 + kSliderDashHeight - 1),
  };
  lv_draw_rect(layer, &dash, &dash_area);
}

// The gaps hide the opaque track beneath them, so they take the exact card
// color. They are created once; apply_card_color() recolors them.
void create_tilt_gap_mask(lv_obj_t* track, uint32_t card_color) {
  if (!track) return;
  const int track_span = kVerticalSliderHeight - 1;
  const int taper_range = kTiltGapTopHeight - kTiltGapBottomHeight;
  for (int y = kTiltGapPitch; y < kVerticalSliderHeight;
       y += kTiltGapPitch) {
    int gap_height = kTiltGapBottomHeight;
    if (track_span > 0 && taper_range > 0) {
      gap_height +=
          ((track_span - y) * taper_range + (track_span / 2)) /
          track_span;
    }
    if (gap_height < 1) gap_height = 1;

    lv_obj_t* gap = lv_obj_create(track);
    lv_obj_remove_style_all(gap);
    lv_obj_set_size(gap, LV_PCT(100), gap_height);
    lv_obj_set_pos(gap, 0, y);
    lv_obj_set_style_bg_color(gap, popup_surface::card(card_color), 0);
    lv_obj_set_style_bg_opa(gap, LV_OPA_COVER, 0);
    lv_obj_add_flag(gap, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_clear_flag(gap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(gap, LV_OBJ_FLAG_SCROLLABLE);
  }
}

void on_mode(lv_event_t* event) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
  CoverPopupContext* ctx = static_cast<CoverPopupContext*>(
      lv_event_get_user_data(event));
  if (!ctx) return;
  lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_target(event));
  if (target == ctx->position_mode_button && has_position_mode(ctx)) {
    ctx->mode = CoverPopupMode::Position;
  } else if (target == ctx->controls_mode_button &&
             has_controls_mode(ctx)) {
    ctx->mode = CoverPopupMode::Controls;
  }
  update_mode_visibility(ctx);
}

void on_close(lv_event_t* event) {
  if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
  hide_cover_popup();
}

void on_overlay_click(lv_event_t* event) {
  if (lv_event_get_code(event) != LV_EVENT_CLICKED) return;
  (void)event;
}

void on_delete(lv_event_t* event) {
  if (lv_event_get_code(event) != LV_EVENT_DELETE) return;
  CoverPopupContext* ctx = static_cast<CoverPopupContext*>(
      lv_event_get_user_data(event));
  cancel_deferred_remote_apply(ctx);
  if (g_ctx == ctx) g_ctx = nullptr;
  delete ctx;
}

lv_obj_t* create_action_button(lv_obj_t* parent, const char* icon_name,
                               lv_obj_t** icon_out) {
  lv_obj_t* button = lv_button_create(parent);
  lv_obj_set_size(button, kActionButtonSize, kActionButtonSize);
  lv_obj_set_style_bg_color(button, lv_color_hex(ui_theme::icon()), 0);
  lv_obj_set_style_bg_opa(button, LV_OPA_10, 0);
  lv_obj_set_style_bg_color(button, lv_color_hex(ui_theme::icon()), LV_STATE_PRESSED);
  lv_obj_set_style_bg_opa(button, LV_OPA_20, LV_STATE_PRESSED);
  lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, LV_STATE_PRESSED);
  lv_obj_set_style_border_width(button, 0, 0);
  lv_obj_set_style_border_width(button, 0, LV_STATE_PRESSED);
  lv_obj_set_style_outline_width(button, 0, 0);
  lv_obj_set_style_outline_width(button, 0, LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(button, 0, 0);
  lv_obj_set_style_shadow_width(button, 0, LV_STATE_PRESSED);
  lv_obj_set_style_anim_time(button, 0, 0);
  lv_obj_set_style_anim_time(button, 0, LV_STATE_PRESSED);
  lv_obj_set_style_transform_width(button, 0, 0);
  lv_obj_set_style_transform_width(button, 0, LV_STATE_PRESSED);
  lv_obj_set_style_transform_height(button, 0, 0);
  lv_obj_set_style_transform_height(button, 0, LV_STATE_PRESSED);
  lv_obj_set_style_opa(button, LV_OPA_30, LV_STATE_DISABLED);
  lv_obj_set_style_pad_all(button, 0, 0);
  lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(button, LV_OBJ_FLAG_PRESS_LOCK);
  lv_obj_set_ext_click_area(button, kModeButtonTouchPad);
  disable_pressed_button_animation(button);
  lv_obj_t* icon = lv_label_create(button);
  lv_obj_set_style_text_font(icon, FONT_MDI_ICONS, 0);
  popup_layout::applyIconScale(icon);
  lv_obj_set_style_text_color(icon, lv_color_hex(ui_theme::text()), 0);
  lv_label_set_text(icon, getMdiChar(icon_name).c_str());
  lv_obj_center(icon);
  if (icon_out) *icon_out = icon;
  return button;
}

lv_obj_t* create_mode_button(lv_obj_t* parent, const char* icon_name,
                             lv_obj_t** icon_out) {
  lv_obj_t* button = lv_button_create(parent);
  lv_obj_set_size(button, kModeButtonSize, kModeButtonSize);
  lv_obj_set_style_radius(button, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_color(button, lv_color_hex(ui_theme::icon()), 0);
  lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(button, 0, 0);
  lv_obj_set_style_pad_all(button, 0, 0);
  lv_obj_set_style_shadow_width(button, 0, 0);
  lv_obj_set_style_anim_time(button, 0, 0);
  lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(button, LV_OBJ_FLAG_PRESS_LOCK);
  lv_obj_set_ext_click_area(button, kModeButtonTouchPad);
  disable_pressed_button_animation(button);
  lv_obj_t* icon = lv_label_create(button);
  lv_obj_set_style_text_font(icon, FONT_MDI_ICONS, 0);
  popup_layout::applyIconScale(icon);
  lv_obj_set_style_text_color(icon, lv_color_hex(ui_theme::text()), 0);
  lv_label_set_text(icon, getMdiChar(icon_name).c_str());
  lv_obj_center(icon);
  if (icon_out) *icon_out = icon;
  return button;
}

CoverSliderView create_slider_view(lv_obj_t* parent, CoverChannel channel,
                                   bool handled, uint32_t card_color) {
  CoverSliderView view;
  view.channel = channel;
  view.column = lv_obj_create(parent);
  lv_obj_set_size(view.column, kSliderColumnWidth, LV_PCT(100));
  lv_obj_set_style_bg_opa(view.column, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(view.column, 0, 0);
  lv_obj_set_style_pad_all(view.column, 0, 0);
  lv_obj_clear_flag(view.column, LV_OBJ_FLAG_SCROLLABLE);

  view.track = lv_obj_create(view.column);
  lv_obj_set_size(view.track, kVerticalSliderWidth, kVerticalSliderHeight);
  lv_obj_align(view.track,
               channel == CoverChannel::Position ? LV_ALIGN_RIGHT_MID
                                                 : LV_ALIGN_LEFT_MID,
               0, 0);
  lv_obj_set_style_radius(view.track, kVerticalSliderRadius, 0);
  lv_obj_set_style_pad_all(view.track, 0, 0);
  lv_obj_set_style_border_width(view.track, 0, 0);
  lv_obj_set_style_clip_corner(view.track, true, 0);
  lv_obj_set_style_opa(view.track, LV_OPA_30, LV_STATE_DISABLED);
  lv_obj_clear_flag(view.track, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(view.track, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(view.track, LV_OBJ_FLAG_PRESS_LOCK);
  lv_obj_set_ext_click_area(view.track, popup_layout::scale(18));
  if (handled) {
    lv_obj_set_style_bg_color(view.track, lv_color_hex(kHaCoverActive), 0);
    lv_obj_set_style_bg_grad_dir(view.track, LV_GRAD_DIR_NONE, 0);
    lv_obj_set_style_bg_opa(view.track, LV_OPA_COVER, 0);
    create_tilt_gap_mask(view.track, card_color);
    view.handle = lv_obj_create(view.track);
    lv_obj_set_size(view.handle, kVerticalSliderWidth,
                    kVerticalSliderRadius * 2);
    lv_obj_set_style_radius(view.handle, kVerticalSliderRadius, 0);
    lv_obj_set_style_bg_color(view.handle, lv_color_hex(0xF5F5F5), 0);
    lv_obj_set_style_bg_opa(view.handle, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(view.handle, 0, 0);
    lv_obj_set_style_shadow_width(view.handle,
                                  popup_layout::contentScale(18), 0);
    lv_obj_set_style_shadow_color(view.handle, lv_color_black(), 0);
    lv_obj_set_style_shadow_opa(view.handle, LV_OPA_20, 0);
    lv_obj_add_flag(view.handle, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_clear_flag(view.handle, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(view.handle, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_t* dash = lv_obj_create(view.handle);
    view.handle_dash = dash;
    lv_obj_set_size(dash, kSliderDashWidth, kSliderDashHeight);
    lv_obj_set_style_radius(dash, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_color(
        dash, popup_surface::lighter(card_color, popup_surface::kDisabled), 0);
    lv_obj_set_style_bg_opa(dash, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(dash, 0, 0);
    lv_obj_set_style_shadow_width(dash, 0, 0);
    lv_obj_clear_flag(dash, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(dash, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_center(dash);
  } else {
    lv_obj_set_style_bg_color(view.track, lv_color_hex(kHaCoverActive), 0);
    lv_obj_set_style_bg_opa(view.track, LV_OPA_30, 0);
  }

  return view;
}

void create_preset_buttons(CoverPopupContext* ctx,
                           const CoverSliderView& view,
                           CoverChannel channel, lv_obj_t** buttons) {
  if (!ctx || !view.column || !buttons) return;
  const bool place_left = channel == CoverChannel::Position;
  for (size_t i = 0; i < kPresetCount; ++i) {
    lv_obj_t* button = lv_button_create(view.column);
    buttons[i] = button;
    lv_obj_set_size(button, kPresetButtonWidth, kPresetButtonHeight);
    const int offset_y =
        slider_center_y_for_value(kPresetValues[i]) -
        (kVerticalSliderHeight / 2);
    lv_obj_align(button,
                 place_left ? LV_ALIGN_LEFT_MID : LV_ALIGN_RIGHT_MID,
                 0, offset_y);
    lv_obj_set_style_radius(button, kPresetButtonHeight / 2, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(ui_theme::icon()), 0);
    lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, 0);
    lv_obj_set_style_bg_color(button, lv_color_hex(ui_theme::icon()), LV_STATE_PRESSED);
    lv_obj_set_style_bg_opa(button, LV_OPA_20, LV_STATE_PRESSED);
    lv_obj_set_style_border_width(button, 0, 0);
    lv_obj_set_style_border_width(button, 0, LV_STATE_PRESSED);
    lv_obj_set_style_outline_width(button, 0, 0);
    lv_obj_set_style_shadow_width(button, 0, 0);
    lv_obj_set_style_anim_time(button, 0, 0);
    lv_obj_set_style_anim_time(button, 0, LV_STATE_PRESSED);
    lv_obj_set_style_transform_width(button, 0, 0);
    lv_obj_set_style_transform_width(button, 0, LV_STATE_PRESSED);
    lv_obj_set_style_transform_height(button, 0, 0);
    lv_obj_set_style_transform_height(button, 0, LV_STATE_PRESSED);
    lv_obj_set_style_opa(button, LV_OPA_30, LV_STATE_DISABLED);
    lv_obj_set_style_pad_all(button, 0, 0);
    lv_obj_set_ext_click_area(button, popup_layout::contentScale(4));
    lv_obj_clear_flag(button, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_add_flag(button, LV_OBJ_FLAG_PRESS_LOCK);
    disable_pressed_button_animation(button);

    lv_obj_t* label = lv_label_create(button);
    lv_obj_set_style_text_font(label, popup_layout::font24(), 0);
    lv_obj_set_style_text_color(label, lv_color_hex(ui_theme::text()), 0);
    lv_label_set_text(label, kPresetLabels[i]);
    lv_obj_center(label);
    lv_obj_add_event_cb(button, on_preset, LV_EVENT_CLICKED, ctx);
  }
}

// An opening takes the tile's background as the card color. Surfaces created
// once follow it here: the tilt gaps, the tilt handle dash and disabled mode
// icons. The position notch reads the color while drawing.
void apply_card_color(CoverPopupContext* ctx, uint32_t bg_color) {
  if (!ctx) return;
  const uint32_t color = popup_surface::card_or_default(bg_color);
  if (color == ctx->card_color) return;
  ctx->card_color = color;
  if (ctx->card) {
    lv_obj_set_style_bg_color(ctx->card, popup_surface::card(color), 0);
  }
  if (lv_obj_t* track = ctx->tilt_slider.track) {
    const uint32_t count = lv_obj_get_child_count(track);
    for (uint32_t i = 0; i < count; ++i) {
      lv_obj_t* gap = lv_obj_get_child(track, static_cast<int32_t>(i));
      if (gap == ctx->tilt_slider.handle) continue;
      lv_obj_set_style_bg_color(gap, popup_surface::card(color), 0);
    }
  }
  if (ctx->tilt_slider.handle_dash) {
    lv_obj_set_style_bg_color(
        ctx->tilt_slider.handle_dash,
        popup_surface::lighter(color, popup_surface::kDisabled), 0);
  }
  style_mode_buttons(ctx);
  style_action_buttons(ctx);
  if (ctx->position_slider.track) {
    lv_obj_invalidate(ctx->position_slider.track);
  }
}

}  // namespace

static void finish_cover_popup_open(const CoverPopupInit& init) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  if (!g_ctx) return;
  apply_init(g_ctx, init);
}

// While open, the popup follows its tile's current background (a rules tint
// that changes with the entity state); tile_icon_source calls this.
void cover_popup_follow_tile_color(uint32_t color) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  CoverPopupContext* ctx = g_ctx;
  if (!ctx || !ctx->card || lv_obj_has_flag(ctx->card, LV_OBJ_FLAG_HIDDEN)) return;
  apply_card_color(ctx, color);
}

static void prepare_cover_popup_open(const CoverPopupInit& init) {
  auto* ctx = g_ctx;
  // Before the first frame, so the resident body never shows the previous
  // tile's color.
  apply_card_color(ctx, init.bg_color);
  hometiles_title::set(ctx->title_label, init.title.c_str());
  set_hidden(ctx->icon_label, !init.icon_visible);
  lv_label_set_text(ctx->icon_label, getMdiChar(init.icon_name).c_str());
  apply_accent(ctx, cover_accent(init.state));
  lv_obj_set_style_text_color(ctx->icon_label, lv_color_hex(ctx->accent), 0);
  if (!defer_popup_body(ctx->card, ctx->title_label, ctx->icon_label,
                        ctx->close_button, init, finish_cover_popup_open,
                        ctx->entity_id == init.entity_id))
    apply_init(ctx, init);
}

void show_cover_popup(const CoverPopupInit& init) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  hide_pin_popup();
  if (!init.entity_id.length()) return;
  hide_light_popup();
  hide_climate_popup();
  hide_sensor_popup();
  hide_weather_popup();
  hide_energy_popup();
  hide_media_popup();
  hide_device_popup();
  hide_vacuum_popup();
  hide_calendar_popup();
  hide_camera_popup();

  if (g_ctx && g_ctx->overlay && g_ctx->card) {
    if (!g_ctx->entity_id.equalsIgnoreCase(init.entity_id)) {
      cancel_deferred_remote_apply(g_ctx);
      g_ctx->block_remote_until_ms = 0;
      g_ctx->protected_channel = CoverChannel::None;
    }
    prepare_cover_popup_open(init);
    lv_obj_clear_flag(g_ctx->card, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_ctx->overlay, LV_OBJ_FLAG_CLICKABLE);

    if (g_ctx && g_ctx->card) viewNavigationPopupShown(g_ctx->card, init.entity_id.c_str());
    show_popup_shell(g_ctx->overlay, g_ctx->card, g_ctx->title_label, g_ctx->icon_label, g_ctx->close_button);
    popup_shell_pulse_icon(g_ctx->card, cover_state_moving(init.state));
    return;
  }

  CoverPopupContext* ctx = new CoverPopupContext();
  g_ctx = ctx;
  ctx->card_color = popup_surface::card_or_default(init.bg_color);
  const auto parts = create_popup_body(on_close, ctx, ctx->card_color);
  ctx->overlay = parts.overlay;
  ctx->card = parts.card;
  ctx->title_label = parts.title;
  ctx->icon_label = parts.icon;
  ctx->close_button = parts.close;
  lv_obj_t* close = parts.close;
  disable_pressed_button_animation(parts.close);

  lv_obj_t* value_box = lv_obj_create(ctx->card);
  lv_obj_remove_style_all(value_box);
  lv_obj_set_size(value_box, LV_PCT(100), popup_layout::kValueHeight);
  lv_obj_align(value_box, LV_ALIGN_TOP_MID, 0,
               popup_layout::kValueY - kContentLiftY);
  lv_obj_set_style_bg_opa(value_box, LV_OPA_TRANSP, 0);
  lv_obj_set_layout(value_box, LV_LAYOUT_FLEX);
  lv_obj_set_flex_flow(value_box, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(value_box, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(value_box, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(value_box, LV_OBJ_FLAG_SCROLLABLE);

  ctx->top_value_label = lv_label_create(value_box);
  ctx->top_value_unit = nullptr;
  lv_obj_set_width(ctx->top_value_label, LV_PCT(100));
  lv_obj_set_height(ctx->top_value_label, popup_layout::kValueHeight);
  lv_obj_set_style_text_align(ctx->top_value_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(ctx->top_value_label,
                             popup_layout::font40(), 0);
  lv_obj_set_style_text_color(ctx->top_value_label, lv_color_hex(ui_theme::text()), 0);
  lv_obj_set_style_translate_y(
      ctx->top_value_label, popup_layout::kLargeValueTextOffsetY, 0);

  ctx->main_panel = lv_obj_create(ctx->card);
  lv_obj_set_size(ctx->main_panel, LV_PCT(100), popup_layout::kBodyHeight);
  lv_obj_align(ctx->main_panel, LV_ALIGN_TOP_MID, 0,
               popup_layout::kBodyY - kContentLiftY);
  lv_obj_set_style_bg_opa(ctx->main_panel, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(ctx->main_panel, 0, 0);
  lv_obj_set_style_pad_all(ctx->main_panel, 0, 0);
  lv_obj_clear_flag(ctx->main_panel, LV_OBJ_FLAG_SCROLLABLE);

  ctx->position_panel = lv_obj_create(ctx->main_panel);
  lv_obj_set_size(ctx->position_panel, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_opa(ctx->position_panel, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(ctx->position_panel, 0, 0);
  lv_obj_set_style_pad_all(ctx->position_panel, 0, 0);
  lv_obj_set_style_pad_column(ctx->position_panel, kSliderColumnGap, 0);
  lv_obj_set_layout(ctx->position_panel, LV_LAYOUT_FLEX);
  lv_obj_set_flex_flow(ctx->position_panel, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(ctx->position_panel, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(ctx->position_panel, LV_OBJ_FLAG_SCROLLABLE);
  ctx->position_slider = create_slider_view(
      ctx->position_panel, CoverChannel::Position, false, ctx->card_color);
  ctx->tilt_slider = create_slider_view(
      ctx->position_panel, CoverChannel::Tilt, true, ctx->card_color);
  create_preset_buttons(ctx, ctx->position_slider, CoverChannel::Position,
                        ctx->position_presets);
  create_preset_buttons(ctx, ctx->tilt_slider, CoverChannel::Tilt,
                        ctx->tilt_presets);

  ctx->controls_panel = lv_obj_create(ctx->main_panel);
  lv_obj_set_size(ctx->controls_panel, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_opa(ctx->controls_panel, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(ctx->controls_panel, 0, 0);
  lv_obj_set_style_pad_all(ctx->controls_panel, 0, 0);
  lv_obj_clear_flag(ctx->controls_panel, LV_OBJ_FLAG_SCROLLABLE);
  ctx->main_open_button = create_action_button(
      ctx->controls_panel, "arrow-up", &ctx->main_open_icon);
  ctx->main_close_button = create_action_button(
      ctx->controls_panel, "arrow-down", &ctx->main_close_icon);
  ctx->tilt_close_button = create_action_button(
      ctx->controls_panel, "arrow-bottom-left", &ctx->tilt_close_icon);
  ctx->tilt_open_button = create_action_button(
      ctx->controls_panel, "arrow-top-right", &ctx->tilt_open_icon);
  ctx->stop_button = create_action_button(
      ctx->controls_panel, "stop", &ctx->stop_icon);
  ctx->mode_row = lv_obj_create(ctx->card);
  lv_obj_set_size(ctx->mode_row, LV_SIZE_CONTENT,
                  popup_layout::kNavHeight);
  lv_obj_align(ctx->mode_row, LV_ALIGN_BOTTOM_MID, 0,
               -popup_layout::kNavBottomInset);
  lv_obj_set_style_bg_opa(ctx->mode_row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(ctx->mode_row, 0, 0);
  lv_obj_set_style_pad_all(ctx->mode_row, 0, 0);
  lv_obj_set_style_pad_column(ctx->mode_row, kModeButtonGap, 0);
  lv_obj_set_layout(ctx->mode_row, LV_LAYOUT_FLEX);
  lv_obj_set_flex_flow(ctx->mode_row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(ctx->mode_row, LV_FLEX_ALIGN_CENTER,
                        LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(ctx->mode_row, LV_OBJ_FLAG_SCROLLABLE);
  ctx->position_mode_button = create_mode_button(
      ctx->mode_row, "format-list-bulleted", &ctx->position_mode_icon);
  ctx->controls_mode_button = create_mode_button(
      ctx->mode_row, "swap-vertical", &ctx->controls_mode_icon);

  lv_obj_add_event_cb(ctx->main_open_button, on_action,
                      LV_EVENT_CLICKED, ctx);
  lv_obj_add_event_cb(ctx->main_close_button, on_action,
                      LV_EVENT_CLICKED, ctx);
  lv_obj_add_event_cb(ctx->tilt_open_button, on_action,
                      LV_EVENT_CLICKED, ctx);
  lv_obj_add_event_cb(ctx->tilt_close_button, on_action,
                      LV_EVENT_CLICKED, ctx);
  lv_obj_add_event_cb(ctx->stop_button, on_action, LV_EVENT_CLICKED, ctx);
  drag_frames::attach(ctx->position_slider.track);
  drag_frames::attach(ctx->tilt_slider.track);
  for (lv_event_code_t code : {LV_EVENT_PRESSED, LV_EVENT_PRESSING,
                               LV_EVENT_RELEASED, LV_EVENT_PRESS_LOST}) {
    lv_obj_add_event_cb(ctx->position_slider.track, on_slider_track,
                        code, ctx);
    lv_obj_add_event_cb(ctx->tilt_slider.track, on_slider_track,
                        code, ctx);
  }
  lv_obj_add_event_cb(ctx->position_slider.track, on_position_slider_draw,
                      LV_EVENT_DRAW_MAIN, ctx);
  lv_obj_add_event_cb(ctx->position_mode_button, on_mode,
                      LV_EVENT_CLICKED, ctx);
  lv_obj_add_event_cb(ctx->controls_mode_button, on_mode,
                      LV_EVENT_CLICKED, ctx);
  lv_obj_add_event_cb(ctx->overlay, on_overlay_click,
                      LV_EVENT_CLICKED, ctx);
  lv_obj_add_event_cb(ctx->overlay, on_delete, LV_EVENT_DELETE, ctx);

  apply_init(ctx, init);
  lv_obj_move_foreground(ctx->icon_label);
  lv_obj_move_foreground(ctx->title_label);
  lv_obj_move_foreground(close);

  if (g_ctx && g_ctx->card) viewNavigationPopupShown(g_ctx->card, init.entity_id.c_str());
  show_popup_shell(g_ctx->overlay, g_ctx->card, g_ctx->title_label, g_ctx->icon_label, g_ctx->close_button);
  popup_shell_pulse_icon(g_ctx->card, cover_state_moving(init.state));
}

void update_cover_popup(const CoverPopupInit& init) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  if (!g_ctx || !g_ctx->card || !g_ctx->overlay) return;
  if (lv_obj_has_flag(g_ctx->card, LV_OBJ_FLAG_HIDDEN)) return;
  if (!g_ctx->entity_id.equalsIgnoreCase(init.entity_id)) return;
  if (remote_update_blocked(g_ctx)) {
    defer_remote_apply(g_ctx, init);
    return;
  }
  cancel_deferred_remote_apply(g_ctx);
  g_ctx->block_remote_until_ms = 0;
  g_ctx->protected_channel = CoverChannel::None;
  apply_init(g_ctx, init);
}

void preload_cover_popup() {
  const ui_theme::SurfaceScope popup_scope = popup_surface::theme_scope();
  if (g_ctx && g_ctx->overlay && g_ctx->card) return;
  CoverPopupInit init;
  init.entity_id = "__preload__";
  init.title = "";
  init.icon_name = "blinds-horizontal";
  init.icon_visible = true;
  init.state.valid = true;
  init.state.available = true;
  init.state.has_position = true;
  init.state.has_tilt_position = true;
  init.state.position = 50;
  init.state.tilt_position = 50;
  init.state.supported_features = 0xFF;
  strlcpy(init.state.state, "unknown", sizeof(init.state.state));
  show_cover_popup(init);
  hide_cover_popup();
}

void hide_cover_popup() {
  if (!g_ctx || !g_ctx->card || !g_ctx->overlay) return;
  g_ctx->user_dragging = false;
  g_ctx->dragging_channel = CoverChannel::None;
  g_ctx->protected_channel = CoverChannel::None;
  g_ctx->block_remote_until_ms = 0;
  cancel_deferred_remote_apply(g_ctx);
  hide_popup_shell(g_ctx->card);
  cancel_popup_open(g_ctx->card);
  lv_obj_add_flag(g_ctx->card, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(g_ctx->overlay, LV_OBJ_FLAG_CLICKABLE);
}
