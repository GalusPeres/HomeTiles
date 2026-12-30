#include "src/ui/shared/drag_frames.h"
#include "src/ui/popups/popup_shell.h"
#include "src/ui/popups/popup_open.h"
#include "src/ui/popups/camera/camera_popup.h"
#include "src/ui/navigation/view_navigation.h"
#include "src/ui/popups/light/light_popup.h"
#include "src/tiles/runtime/tile_icon_source.h"
#include "src/ui/popups/sensor/sensor_popup.h"
#include "src/ui/popups/weather/weather_popup.h"
#include "src/ui/popups/energy/energy_popup.h"
#include "src/ui/popups/media/media_popup.h"
#include "src/ui/popups/climate/climate_popup.h"
#include "src/ui/popups/cover/cover_popup.h"
#include "src/ui/popups/device/device_popup.h"
#include "src/ui/popups/vacuum/vacuum_popup.h"
#include "src/ui/popups/calendar/calendar_popup.h"
#include "src/ui/popups/pin/pin_popup.h"
#include "src/ui/popups/popup_layout.h"
#include "src/ui/popups/popup_nav_style.h"
#include "src/ui/shared/time_window.h"
#include "src/ui/popups/popup_surface.h"
#include "src/ui/shared/tone_color.h"
#include "src/core/config/config_manager.h"
#include "src/core/display/display_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/devices/s3_large_panel.h"
#include "src/fonts/ui_fonts.h"
#include "src/network/mqtt/mqtt_handlers.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/tiles/config/tile_config.h"
#include "src/tiles/runtime/tile_renderer_shared.h"
#include "src/types/switch/renderer.h"
#include "src/ui/shared/command_pacer.h"
#include "esp_heap_caps.h"
#include <lvgl_private.h>
#include <math.h>
#include "src/ui/shared/ui_theme.h"
#include "src/ui/shared/value_unit.h"

namespace {

constexpr int kTopValueHeight = popup_layout::kValueHeight;
constexpr int kTopValueBottomPad = 0;
constexpr int kMainPanelHeight = popup_layout::kBodyHeight;
#if defined(DEVICE_LAYOUT_480X480)
constexpr int kContentLiftY = 6;
#else
constexpr int kContentLiftY = 0;
#endif
constexpr int kControlsRowPadX = popup_layout::scale(12);
constexpr int kControlsRowGap = popup_layout::scale(28);
constexpr int kControlButtonSize = popup_layout::scale(92);
constexpr int kControlButtonTouchWidth = kControlButtonSize;
constexpr int kControlButtonTouchHeight = popup_layout::kNavHeight;
constexpr int kControlButtonTopInset = 0;
constexpr int kControlButtonTouchPadX = popup_layout::scale(10);
constexpr int kVerticalSliderWidth = popup_layout::contentScale(160);
constexpr int kVerticalSliderHeight = popup_layout::contentScale(340);
constexpr int kVerticalSliderRadius = popup_layout::contentScale(32);
constexpr int kVerticalValueLabelPadTop = 0;
constexpr int kTempHandleWidth = kVerticalSliderWidth;
constexpr int kTempHandleRadius = kVerticalSliderRadius;
constexpr int kTempHandleHeight = kTempHandleRadius * 2;
constexpr int kTempHandleDashWidth = popup_layout::contentScale(46);
constexpr int kTempHandleDashHeight = popup_layout::contentScale(4);
constexpr int kTempWrapWidth = kVerticalSliderWidth;
constexpr int kTempWrapHeight = kVerticalSliderHeight;
constexpr int kColorFieldSize = kVerticalSliderHeight;
constexpr int kColorFieldWidth = kColorFieldSize;
constexpr int kColorFieldHeight = kColorFieldSize;
constexpr int kColorFieldWrapHeight = kMainPanelHeight;
constexpr int kColorFieldCursorSize = popup_layout::contentScale(30);
constexpr int kBrightnessDashWidth = kTempHandleDashWidth;
constexpr int kBrightnessDashHeight = kTempHandleDashHeight;
constexpr int kBrightnessOffDragThreshold = kVerticalSliderRadius;

constexpr uint32_t kDefaultColor = 0xFFD54F;
constexpr uint32_t kSwitchOnColor = 0x3B82F6;
constexpr uint32_t kRemoteBlockMs = 3000;
// A color or Kelvin drag recolors the accents (header icon and circle, power
// button, selected mode button) at most this often: only the cursor moves on
// every frame, each recolored control is one more area to draw. The release
// shows the exact color at once.
constexpr uint32_t kAccentDragMs = 100;
// Home Assistant starts a slider drag after 10 px (ha-control-slider Pan
// threshold); below it a press is a tap and sends nothing live.
constexpr int kDragThreshold = popup_layout::scale(10);
constexpr uint32_t kTempWarmColor = 0xFFD27D;
constexpr uint32_t kTempCoolColor = 0xF7F1E8;
constexpr float kPi = 3.14159265358979323846f;

enum class LightPopupMode : uint8_t {
  Brightness,
  Color,
  Temperature,
};

// What one paced command publishes. State is the whole popup state (power
// button, switch slider) and carries brightness, color and temperature.
enum class LightPublishKind : uint8_t {
  Brightness,
  Color,
  Temperature,
  State,
};

struct LightPopupContext {
  bool body_ready = false;
  String entity_id;
  lv_obj_t* overlay = nullptr;
  lv_obj_t* card = nullptr;
  lv_obj_t* close_button = nullptr;
  lv_obj_t* icon_label = nullptr;
  lv_obj_t* title_label = nullptr;
  lv_obj_t* top_value_label = nullptr;
  // The values' units, a step smaller after them (value_unit.h).
  lv_obj_t* top_value_unit = nullptr;
  lv_obj_t* val_value_unit = nullptr;
  lv_obj_t* temp_value_unit = nullptr;
  lv_obj_t* main_panel = nullptr;
  lv_obj_t* brightness_panel = nullptr;
  lv_obj_t* color_panel = nullptr;
  lv_obj_t* temperature_panel = nullptr;
  lv_obj_t* controls_row = nullptr;
  lv_obj_t* power_button = nullptr;
  lv_obj_t* power_button_icon = nullptr;
  lv_obj_t* brightness_button = nullptr;
  lv_obj_t* brightness_button_icon = nullptr;
  lv_obj_t* color_button = nullptr;
  lv_obj_t* color_button_icon = nullptr;
  lv_obj_t* temperature_button = nullptr;
  lv_obj_t* temperature_button_icon = nullptr;
  lv_obj_t* color_field_wrap = nullptr;
  lv_obj_t* color_field_frame = nullptr;
  lv_obj_t* color_field_canvas = nullptr;
  lv_obj_t* color_field_cursor = nullptr;
  lv_obj_t* val_slider = nullptr;
  lv_obj_t* val_fill = nullptr;
  lv_obj_t* val_cap = nullptr;
  lv_obj_t* val_dash = nullptr;
  lv_obj_t* val_switch_icon = nullptr;
  lv_obj_t* val_value = nullptr;
  lv_obj_t* temp_slider_wrap = nullptr;
  lv_obj_t* temp_slider = nullptr;
  lv_obj_t* temp_slider_handle = nullptr;
  lv_obj_t* temp_handle_dash = nullptr;
  lv_obj_t* temp_value_label = nullptr;
  // Background of the tile that opened the popup. Card-colored cut-outs and
  // lighter neutral surfaces derive from it.
  uint32_t card_bg = popup_surface::default_card();
  uint16_t hue = 0;
  uint8_t sat = 0;
  uint8_t val = 100;
  uint16_t color_temp_kelvin = 4000;
  uint16_t min_color_temp_kelvin = 2000;
  uint16_t max_color_temp_kelvin = 6535;
  uint8_t last_brightness = 100;
  bool supports_color = false;
  bool supports_brightness = false;
  bool supports_temperature = false;
  bool available = true;
  bool is_light = true;
  bool is_on = true;
  bool keep_icon_white = false;
  bool has_tile_ref = false;
  uint8_t tile_grid = 0;
  uint8_t tile_index = 0;
  bool user_dragging = false;
  uint32_t accent_ms = 0;
  // A slider gesture counts as a drag only after kDragThreshold.
  bool drag_moved = false;
  lv_point_t press_point = {0, 0};
  uint32_t last_user_action_ms = 0;
  uint32_t block_remote_until_ms = 0;
  command_pacer::Pacer pacer;
  lv_timer_t* live_publish_timer = nullptr;
  LightPopupMode pending_live_publish_mode = LightPopupMode::Brightness;
  bool live_publish_pending = false;
  lv_timer_t* final_publish_timer = nullptr;
  LightPublishKind final_publish_kind = LightPublishKind::State;
  bool final_publish_pending = false;
  bool suppress_events = false;
  bool color_field_ready = false;
  bool use_color_temperature = false;
  bool switch_drag_dirty = false;
  bool brightness_draw_active = false;
  int16_t brightness_draw_center_y = -1;
  // Where the finger put the handle line in the track, -1 without: shown
  // while it reads as the value, so the fill goes with the finger instead of
  // from percent to percent (user 2026-12-23).
  int16_t brightness_finger_y = -1;
  uint32_t brightness_draw_color = kDefaultColor;
  uint8_t* color_field_buf = nullptr;
  uint32_t color_field_stride = 0;
  LightPopupMode mode = LightPopupMode::Color;
};

static LightPopupContext* g_light_popup_ctx = nullptr;

// Forward declarations
static void update_preview(LightPopupContext* ctx);
static void update_brightness_fill(LightPopupContext* ctx);
static void on_brightness_slider_draw(lv_event_t* e);
static void update_temperature_handle(LightPopupContext* ctx);
static void commit_popup_state(LightPopupContext* ctx);
static void commit_brightness(LightPopupContext* ctx);
static void maybe_live_publish_brightness(LightPopupContext* ctx);
static void commit_color(LightPopupContext* ctx);
static void maybe_live_publish_color(LightPopupContext* ctx);
static void commit_color_temperature(LightPopupContext* ctx);
static void maybe_live_publish_color_temperature(LightPopupContext* ctx);
static void cancel_pending_live_publish(LightPopupContext* ctx);
static void cancel_pending_final_publish(LightPopupContext* ctx);
static void flush_pending_final_publish(LightPopupContext* ctx);
static void on_overlay_click(lv_event_t* e);

static void on_close_click(lv_event_t* e) {
  lv_event_code_t code = lv_event_get_code(e);
  if (code != LV_EVENT_CLICKED && code != LV_EVENT_RELEASED) return;
  LightPopupContext* ctx = static_cast<LightPopupContext*>(lv_event_get_user_data(e));
  if (!ctx || !ctx->overlay || !ctx->card) return;
  ctx->user_dragging = false;
  cancel_pending_live_publish(ctx);
  flush_pending_final_publish(ctx);
  hide_popup_shell(ctx->card);
  cancel_popup_open(ctx->card);
  lv_obj_add_flag(ctx->card, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(ctx->overlay, LV_OBJ_FLAG_CLICKABLE);
}

static void on_overlay_click(lv_event_t* e) {
  if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
  (void)e;
}

static void mark_user_action(LightPopupContext* ctx) {
  if (!ctx) return;
  uint32_t now = millis();
  ctx->last_user_action_ms = now;
  ctx->block_remote_until_ms = now + kRemoteBlockMs;
}

static bool should_block_remote_update(LightPopupContext* ctx) {
  if (!ctx) return false;
  if (ctx->user_dragging) return true;
  uint32_t now = millis();
  return (now - ctx->last_user_action_ms) < 500;
}

static bool get_init_hs(const LightPopupInit& init, uint16_t& h, uint8_t& s) {
  if (init.has_hs) {
    h = static_cast<uint16_t>(roundf(init.hs_h));
    s = static_cast<uint8_t>(roundf(init.hs_s));
    return true;
  }
  if (init.has_color && init.color) {
    lv_color_hsv_t hsv = lv_color_to_hsv(lv_color_hex(init.color));
    h = hsv.h;
    s = hsv.s;
    return true;
  }
  return false;
}

static const char* get_off_text() {
  return i18n::strings(configManager.getConfig().language).light_off;
}

static const char* get_on_text() {
  return i18n::strings(configManager.getConfig().language).light_on;
}

static const char* get_unavailable_text() {
  return i18n::entity_state_label(
      configManager.getConfig().language, "unavailable");
}

static uint16_t normalize_hue(int value) {
  while (value < 0) value += 360;
  while (value >= 360) value -= 360;
  return static_cast<uint16_t>(value);
}

static void normalize_color_temp_range(uint16_t& min_kelvin, uint16_t& max_kelvin) {
  if (min_kelvin == 0) min_kelvin = 2000;
  if (max_kelvin == 0) max_kelvin = 6535;
  if (min_kelvin > max_kelvin) {
    const uint16_t tmp = min_kelvin;
    min_kelvin = max_kelvin;
    max_kelvin = tmp;
  }
}

static uint16_t clamp_color_temp_kelvin_to_range(int kelvin, uint16_t min_kelvin, uint16_t max_kelvin) {
  normalize_color_temp_range(min_kelvin, max_kelvin);
  if (kelvin < static_cast<int>(min_kelvin)) return min_kelvin;
  if (kelvin > static_cast<int>(max_kelvin)) return max_kelvin;
  return static_cast<uint16_t>(kelvin);
}

static float get_color_temp_ratio(uint16_t kelvin, uint16_t min_kelvin, uint16_t max_kelvin) {
  normalize_color_temp_range(min_kelvin, max_kelvin);
  if (max_kelvin <= min_kelvin) return 0.0f;
  const uint16_t clamped = clamp_color_temp_kelvin_to_range(kelvin, min_kelvin, max_kelvin);
  return static_cast<float>(clamped - min_kelvin) /
         static_cast<float>(max_kelvin - min_kelvin);
}

static uint8_t clamp_channel(float value) {
  if (value < 0.0f) return 0;
  if (value > 255.0f) return 255;
  return static_cast<uint8_t>(lroundf(value));
}

static uint32_t color_from_hsv(uint16_t h, uint8_t s, uint8_t v) {
  lv_color_t color = lv_color_hsv_to_rgb(h, s, v);
  return lv_color_to_u32(color) & 0xFFFFFF;
}

static lv_color_t color_from_temperature_kelvin(uint16_t kelvin) {
  // This clamp affects only the RGB preview. The command itself retains the
  // exact range and Kelvin value reported by Home Assistant.
  const float temp =
      static_cast<float>(clamp_color_temp_kelvin_to_range(kelvin, 1000, 40000)) /
      100.0f;

  float red = 255.0f;
  float green = 255.0f;
  float blue = 255.0f;

  if (temp <= 66.0f) {
    red = 255.0f;
    green = 99.4708025861f * logf(temp) - 161.1195681661f;
    if (temp <= 19.0f) {
      blue = 0.0f;
    } else {
      blue = 138.5177312231f * logf(temp - 10.0f) - 305.0447927307f;
    }
  } else {
    red = 329.698727446f * powf(temp - 60.0f, -0.1332047592f);
    green = 288.1221695283f * powf(temp - 60.0f, -0.0755148492f);
    blue = 255.0f;
  }

  return lv_color_make(clamp_channel(red), clamp_channel(green), clamp_channel(blue));
}

static bool is_remote_update_close(LightPopupContext* ctx, const LightPopupInit& init) {
  if (!ctx) return true;
  if (ctx->supports_color) {
    uint16_t h = 0;
    uint8_t s = 0;
    if (get_init_hs(init, h, s)) {
      int dh = abs(static_cast<int>(h) - static_cast<int>(ctx->hue));
      if (dh > 180) dh = 360 - dh;
      int ds = abs(static_cast<int>(s) - static_cast<int>(ctx->sat));
      if (dh > 4 || ds > 4) return false;
    }
  }
  if (ctx->supports_temperature && init.has_color_temp) {
    int dk = abs(static_cast<int>(init.color_temp_kelvin) - static_cast<int>(ctx->color_temp_kelvin));
    if (dk > 120) return false;
  }
  if (ctx->supports_brightness && init.has_brightness) {
    int dv = abs(static_cast<int>(init.brightness_pct) - static_cast<int>(ctx->val));
    if (dv > 3) return false;
  }
  return true;
}

static void set_label_style(lv_obj_t* lbl, lv_color_t color) {
  if (!lbl) return;
  lv_obj_set_style_text_color(lbl, color, 0);
  lv_obj_set_style_text_font(lbl, popup_layout::font24(), 0);
}

static void update_popup_language(LightPopupContext* ctx) {
  (void)ctx;
}

// A value with its unit a step smaller after it (value_unit.h, user
// 2026-10-26).
static void update_value_label(lv_obj_t* label, lv_obj_t*& unit, int value, const char* suffix) {
  if (!label) return;
  value_unit::show(label, unit, String(value), suffix ? suffix : "");
}

static uint8_t brightness_value_from_point(const lv_area_t& area, const lv_point_t& point) {
  const int track_height = lv_area_get_height(&area);
  if (track_height <= 1) return 0;
  const int radius = kVerticalSliderRadius;
  const int min_center_y = area.y1 + radius;
  const int max_center_y = area.y2 - radius + 1;
  const int off_threshold_y = max_center_y + kBrightnessOffDragThreshold;

  if (point.y <= min_center_y) return 100;
  if (point.y > off_threshold_y) return 0;
  if (point.y > max_center_y) return 1;

  const int usable_range = max_center_y - min_center_y;
  if (usable_range <= 0) return 100;

  const float progress = static_cast<float>(point.y - min_center_y) /
                         static_cast<float>(usable_range);
  int value = 100 - static_cast<int>(lroundf(progress * 99.0f));
  if (value < 1) value = 1;
  if (value > 100) value = 100;
  return static_cast<uint8_t>(value);
}

static uint16_t temperature_from_point(const lv_area_t& area,
                                       const lv_point_t& point,
                                       uint16_t min_kelvin,
                                       uint16_t max_kelvin) {
  const int track_height = lv_area_get_height(&area);
  if (track_height <= 1) return min_kelvin;
  normalize_color_temp_range(min_kelvin, max_kelvin);

  const int half_handle = kTempHandleHeight / 2;
  const int min_center_y = area.y1 + half_handle;
  const int max_center_y = area.y2 - half_handle + 1;
  int center_y = point.y;
  if (center_y < min_center_y) center_y = min_center_y;
  if (center_y > max_center_y) center_y = max_center_y;

  float ratio = 0.0f;
  const int usable_range = max_center_y - min_center_y;
  if (usable_range > 0) {
    ratio = static_cast<float>(center_y - min_center_y) /
            static_cast<float>(usable_range);
  }

  return clamp_color_temp_kelvin_to_range(
      static_cast<int>(lroundf(min_kelvin + (ratio * (max_kelvin - min_kelvin)))),
      min_kelvin,
      max_kelvin);
}

static bool ensure_color_field_buffer(LightPopupContext* ctx) {
  if (!ctx) return false;
  if (ctx->color_field_buf) return true;
  ctx->color_field_stride = lv_draw_buf_width_to_stride(kColorFieldWidth, LV_COLOR_FORMAT_ARGB8888);
  const size_t bytes = static_cast<size_t>(ctx->color_field_stride) *
                       static_cast<size_t>(kColorFieldHeight);
  ctx->color_field_buf = static_cast<uint8_t*>(
      heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!ctx->color_field_buf) {
    ctx->color_field_buf = static_cast<uint8_t*>(
        heap_caps_aligned_alloc(64, bytes, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  }
  return ctx->color_field_buf != nullptr;
}

static void render_color_field(LightPopupContext* ctx) {
  if (!ctx || !ctx->color_field_canvas) return;
  if (!ensure_color_field_buffer(ctx)) return;

  lv_canvas_set_buffer(ctx->color_field_canvas,
                       ctx->color_field_buf,
                       kColorFieldWidth,
                       kColorFieldHeight,
                       LV_COLOR_FORMAT_ARGB8888);

  const float cx = (kColorFieldWidth - 1) * 0.5f;
  const float cy = (kColorFieldHeight - 1) * 0.5f;
  const float radius = (kColorFieldWidth - 2) * 0.5f;
  const float aa_width = 2.0f;

  for (int y = 0; y < kColorFieldHeight; ++y) {
    lv_color32_t* row = reinterpret_cast<lv_color32_t*>(ctx->color_field_buf + (y * ctx->color_field_stride));
    for (int x = 0; x < kColorFieldWidth; ++x) {
      const float dx = x - cx;
      const float dy = cy - y;
      const float dist = sqrtf((dx * dx) + (dy * dy));
      if (dist > radius) {
        row[x] = lv_color32_make(0, 0, 0, 0);
        continue;
      }
      float angle = atan2f(dy, dx) * 180.0f / kPi;
      if (angle < 0.0f) angle += 360.0f;
      const uint16_t hue = static_cast<uint16_t>(angle);
      const uint8_t sat = static_cast<uint8_t>(lroundf((dist / radius) * 100.0f));
      const lv_color_t color = lv_color_hsv_to_rgb(hue, sat, 100);
      lv_opa_t opa = LV_OPA_COVER;
      if (dist > (radius - aa_width)) {
        const float t = (radius - dist) / aa_width;
        const float clamped = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        opa = static_cast<lv_opa_t>(lroundf(clamped * 255.0f));
      }
      row[x] = lv_color_to_32(color, opa);
    }
  }

  lv_obj_invalidate(ctx->color_field_canvas);
  ctx->color_field_ready = true;
}

#if defined(DEVICE_S3_LARGE_PANEL)
// Drawing the field takes a moment, so a closed popup keeps it until a camera
// needs its 260 KB of PSRAM (PR #206). The next
// opening in color mode draws it again (apply_mode_visibility).
static void release_color_field(LightPopupContext* ctx) {
  if (!ctx || !ctx->color_field_buf) return;
  if (ctx->color_field_canvas) {
    lv_image_cache_drop(lv_image_get_src(ctx->color_field_canvas));
    lv_image_set_src(ctx->color_field_canvas, nullptr);
  }
  heap_caps_free(ctx->color_field_buf);
  ctx->color_field_buf = nullptr;
  ctx->color_field_ready = false;
}
#endif

static void update_color_field_cursor(LightPopupContext* ctx) {
  if (!ctx || !ctx->color_field_ready || !ctx->color_field_cursor || !ctx->color_field_frame) return;
  uint16_t display_hue = ctx->hue;
  uint8_t display_sat = ctx->sat;
  if (ctx->supports_temperature && ctx->use_color_temperature) {
    const lv_color_hsv_t hsv = lv_color_to_hsv(color_from_temperature_kelvin(ctx->color_temp_kelvin));
    display_hue = normalize_hue(static_cast<int>(hsv.h));
    display_sat = hsv.s;
  }
  const float cx = (kColorFieldWidth - 1) * 0.5f;
  const float cy = (kColorFieldHeight - 1) * 0.5f;
  const float radius = (kColorFieldWidth - 2) * 0.5f;
  const float angle = (static_cast<float>(display_hue) * kPi) / 180.0f;
  const float sat_radius = (static_cast<float>(display_sat) / 100.0f) * radius;
  const int frame_x = lv_obj_get_x(ctx->color_field_frame);
  const int frame_y = lv_obj_get_y(ctx->color_field_frame);
  const int x = frame_x + static_cast<int>(lroundf(cx + cosf(angle) * sat_radius));
  const int y = frame_y + static_cast<int>(lroundf(cy - sinf(angle) * sat_radius));
  lv_obj_set_pos(ctx->color_field_cursor,
                 x - (kColorFieldCursorSize / 2),
                 y - (kColorFieldCursorSize / 2));
  const uint32_t display_rgb = (ctx->supports_temperature && ctx->use_color_temperature)
                                   ? (lv_color_to_u32(color_from_temperature_kelvin(ctx->color_temp_kelvin)) & 0xFFFFFF)
                                   : color_from_hsv(display_hue, display_sat, 100);
  lv_obj_set_style_bg_color(ctx->color_field_cursor, lv_color_hex(display_rgb), 0);
}

static bool is_simple_switch_popup(const LightPopupContext* ctx) {
  return ctx && !ctx->supports_brightness && !ctx->supports_color && !ctx->supports_temperature;
}

static const char* get_switch_slider_icon_name(const LightPopupContext* ctx) {
  if (!ctx) return "power";
  return ctx->is_on ? "power" : "circle-outline";
}

static void update_top_value_label(LightPopupContext* ctx) {
  if (!ctx || !ctx->top_value_label) return;
  if (!ctx->available) {
    value_unit::show(ctx->top_value_label, ctx->top_value_unit, get_unavailable_text(), String());
    return;
  }
  if (!ctx->is_on || (ctx->supports_brightness && ctx->val == 0)) {
    value_unit::show(ctx->top_value_label, ctx->top_value_unit, get_off_text(), String());
    return;
  }
  if (ctx->supports_brightness) {
    update_value_label(ctx->top_value_label, ctx->top_value_unit, ctx->val, "%");
    return;
  }
  value_unit::show(ctx->top_value_label, ctx->top_value_unit, get_on_text(), String());
}

static void update_temperature_value_label(LightPopupContext* ctx) {
  if (!ctx || !ctx->temp_value_label) return;
  update_value_label(ctx->temp_value_label, ctx->temp_value_unit, static_cast<int>(ctx->color_temp_kelvin), "K");
}

static bool is_visible_obj(lv_obj_t* obj) {
  return obj && !lv_obj_has_flag(obj, LV_OBJ_FLAG_HIDDEN);
}

static uint32_t get_preview_icon_rgb(const LightPopupContext* ctx) {
  if (!ctx || !ctx->available || !ctx->is_on) return tone_color::off_icon();
  if (ctx->supports_temperature && ctx->use_color_temperature) {
    return lv_color_to_u32(color_from_temperature_kelvin(ctx->color_temp_kelvin)) & 0xFFFFFF;
  }
  if (ctx->supports_color) {
    return color_from_hsv(ctx->hue, ctx->sat, 100);
  }
  return kDefaultColor;
}

// The header icon of a light that is on: exactly its power button's color
// (tone_color::light_icon, white = the icon grey); off and unavailable keep
// their greys.
static uint32_t shown_icon_rgb(const LightPopupContext* ctx, uint32_t rgb) {
  return ctx->available && ctx->is_on ? tone_color::light_icon(rgb) : rgb;
}

// The color the header icon shows, the one its circle is computed for.
static uint32_t header_icon_rgb(const LightPopupContext* ctx, uint32_t icon_rgb) {
  return ctx->keep_icon_white && ctx->available ? 0xFFFFFF : icon_rgb;
}

// The popup's controls look like the tile's (user 2026-10-01): the
// brightness and switch track, the selected mode button and every press show
// the header circle's color (popup_shell_control_fill), the neutral step for
// an off light or a white icon. The card stays neutral: tinting it restyled
// the whole popup on every step of a dragged color.
// They are computed for the color the header icon shows (shown_icon_rgb, the
// one apply_header_disc_tint reads): the raw light color made a white
// light's controls grey under a tinted circle (#130, user 2026-10-26).
static void control_fill(const LightPopupContext* ctx, uint32_t icon_rgb, lv_color_t& color, lv_opa_t& opa) {
  popup_nav_style::fill(popup_surface::card(ctx->card_bg), lv_color_hex(shown_icon_rgb(ctx, header_icon_rgb(ctx, icon_rgb))),
                        color, opa);
}

// The mode buttons follow the circle color whenever the icon color changes:
// on/off (blue-grey to grey and back), a state update, a dragged color or
// Kelvin value. A drag step (`live`) recolors only the visible fill of the
// selected button: the others rest transparent and a pressed color is not
// visible, and every restyled button is one more area the panel redraws per
// step (b157 restyled all three in both states and the color wheel
// stuttered). The rest follows once the finger lifts. Only a change touches
// their style.
static void follow_mode_button_fill(LightPopupContext* ctx, uint32_t icon_rgb, bool live = false) {
  lv_color_t color;
  lv_opa_t opa;
  control_fill(ctx, icon_rgb, color, opa);
  lv_obj_t* selected = ctx->mode == LightPopupMode::Color         ? ctx->color_button
                       : ctx->mode == LightPopupMode::Temperature ? ctx->temperature_button
                                                                  : ctx->brightness_button;
  for (lv_obj_t* button : {ctx->brightness_button, ctx->color_button, ctx->temperature_button}) {
    if (!button || (live && button != selected)) continue;
    for (const lv_style_selector_t selector : {static_cast<lv_style_selector_t>(LV_PART_MAIN),
                                               static_cast<lv_style_selector_t>(LV_PART_MAIN | LV_STATE_PRESSED)}) {
      if (live && selector != LV_PART_MAIN) continue;
      lv_style_value_t value;
      if (lv_obj_get_local_style_prop(button, LV_STYLE_BG_COLOR, &value, selector) != LV_STYLE_RES_FOUND ||
          !lv_color_eq(value.color, color)) {
        lv_obj_set_style_bg_color(button, color, selector);
      }
    }
  }
}

// The power button's glyph: in the light theme always the text color (user
// 2026-10-10: "einfach nur schwarz"); in the dark theme, while on, a mark on
// the accent (dark on a light accent, else the card's cut-out or white).
static lv_color_t power_glyph_color(const LightPopupContext* ctx, uint32_t accent, bool on) {
  if (ui_theme::light() || !on) return lv_color_hex(ui_theme::text());
  return lv_color_hex(tone_color::mark_on(accent, lv_color_to_u32(popup_surface::card(ctx->card_bg))));
}

static void update_header_and_power_visuals(LightPopupContext* ctx, uint32_t icon_rgb) {
  if (!ctx) return;
  const bool visual_on = ctx->available && ctx->is_on;
  if (ctx->icon_label) {
    lv_obj_set_style_text_color(
        ctx->icon_label,
        lv_color_hex(shown_icon_rgb(ctx, ctx->keep_icon_white && ctx->available ? 0xFFFFFF : icon_rgb)),
        0);
  }
  if (ctx->power_button) {
    if (visual_on) {
      // On: the light color (a white light in light grey on the light card,
      // tone_color::light_accent); the theme's press darkening stays.
      const lv_color_t power_color = lv_color_hex(tone_color::light_accent(icon_rgb));
      popup_nav_style::set_bg(ctx->power_button, power_color, LV_OPA_COVER, LV_PART_MAIN);
      popup_nav_style::set_bg(ctx->power_button, power_color, LV_OPA_COVER, LV_PART_MAIN | LV_STATE_PRESSED);
      lv_obj_remove_local_style_prop(ctx->power_button, LV_STYLE_COLOR_FILTER_OPA, LV_PART_MAIN | LV_STATE_PRESSED);
      lv_obj_remove_local_style_prop(ctx->power_button, LV_STYLE_RECOLOR_OPA, LV_PART_MAIN | LV_STATE_PRESSED);
    } else {
      // Off: only a press shows, in the control fill.
      lv_color_t fill;
      lv_opa_t fill_opa;
      control_fill(ctx, icon_rgb, fill, fill_opa);
      popup_nav_style::style_press_fill(ctx->power_button, fill, fill_opa);
      popup_nav_style::set_bg(ctx->power_button, fill, LV_OPA_TRANSP, LV_PART_MAIN);
    }
    follow_mode_button_fill(ctx, icon_rgb);
    lv_obj_set_style_border_width(ctx->power_button, 0, 0);
    lv_obj_set_style_border_width(ctx->power_button, 0, LV_STATE_PRESSED);
    lv_obj_set_style_border_opa(ctx->power_button, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_opa(ctx->power_button, LV_OPA_TRANSP, LV_STATE_PRESSED);
  }
  if (ctx->power_button_icon) {
    const lv_color_t glyph_color = power_glyph_color(ctx, tone_color::light_accent(icon_rgb), visual_on);
    lv_obj_set_style_text_color(ctx->power_button_icon, glyph_color, 0);
    lv_obj_set_style_text_color(ctx->power_button_icon, glyph_color, LV_STATE_PRESSED);
  }
}

static void update_live_accent_visuals(LightPopupContext* ctx,
                                       uint32_t icon_rgb) {
  if (!ctx || !ctx->available) return;
  if (ctx->user_dragging) {
    const uint32_t now = millis();
    if (ctx->accent_ms && now - ctx->accent_ms < kAccentDragMs) return;
    ctx->accent_ms = now;
  } else {
    // A release: tile and card take the choice at once (never under a
    // finger: recoloring the card redraws the whole popup).
    tile_icon_source::preview_popup_tile_icon(icon_rgb);
  }
  if (ctx->icon_label && !ctx->keep_icon_white) {
    // Exactly the power button's color (tone_color::light_icon).
    lv_obj_set_style_text_color(ctx->icon_label, lv_color_hex(shown_icon_rgb(ctx, icon_rgb)), 0);
  }
  if (ctx->power_button && ctx->is_on) {
    const uint32_t accent = tone_color::light_accent(icon_rgb);
    const lv_color_t power_color = lv_color_hex(accent);
    lv_obj_set_style_bg_color(ctx->power_button, power_color, 0);
    lv_obj_set_style_bg_color(
        ctx->power_button, power_color, LV_STATE_PRESSED);
    // A dragged color can cross from a light to a dark accent.
    if (ctx->power_button_icon) {
      const lv_color_t glyph = power_glyph_color(ctx, accent, true);
      if (!lv_color_eq(lv_obj_get_style_text_color(ctx->power_button_icon, LV_PART_MAIN), glyph)) {
        lv_obj_set_style_text_color(ctx->power_button_icon, glyph, 0);
        lv_obj_set_style_text_color(ctx->power_button_icon, glyph, LV_STATE_PRESSED);
      }
    }
  }
  follow_mode_button_fill(ctx, icon_rgb, true);
}

static lv_color_t brightness_dash_color(const LightPopupContext* ctx);

// The switch like the Switch tile's bar: the track in the control fill; on,
// the thumb in the light color with the power symbol in the tile's card
// color; off, the thumb one step above the track with the symbol in the grey
// of an off icon (tone_color::switch_thumb_off, off_icon).
static void update_switch_slider_visuals(LightPopupContext* ctx, uint32_t icon_rgb, bool invalidate) {
  if (!ctx || !ctx->val_slider || !ctx->val_cap) return;

  ctx->brightness_draw_active = false;
  ctx->brightness_draw_center_y = -1;
  lv_color_t track;
  lv_opa_t track_opa;
  control_fill(ctx, icon_rgb, track, track_opa);
  const uint32_t accent = tone_color::light_accent(icon_rgb);
  const lv_color_t thumb_color =
      ctx->is_on ? lv_color_hex(accent)
                 : lv_color_hex(tone_color::switch_thumb_off(lv_color_to_u32(track) & 0xFFFFFF));

  lv_obj_set_style_bg_color(ctx->val_slider, track, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(ctx->val_slider, track_opa, LV_PART_MAIN);
  lv_obj_set_style_border_width(ctx->val_slider, 0, LV_PART_MAIN);

  if (ctx->val_fill) {
    lv_obj_add_flag(ctx->val_fill, LV_OBJ_FLAG_HIDDEN);
  }
  if (ctx->val_dash) {
    lv_obj_add_flag(ctx->val_dash, LV_OBJ_FLAG_HIDDEN);
  }

  constexpr int kSwitchThumbHeight = kVerticalSliderHeight / 2;
  const int thumb_y = ctx->is_on ? 0 : (kVerticalSliderHeight - kSwitchThumbHeight);
  lv_obj_clear_flag(ctx->val_cap, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_pos(ctx->val_cap, 0, thumb_y);
  lv_obj_set_size(ctx->val_cap, kVerticalSliderWidth, kSwitchThumbHeight);
  lv_obj_set_style_radius(ctx->val_cap, kVerticalSliderRadius, 0);
  lv_obj_set_style_bg_color(ctx->val_cap, thumb_color, 0);
  lv_obj_set_style_bg_opa(ctx->val_cap, LV_OPA_COVER, 0);

  if (ctx->val_switch_icon) {
    lv_obj_clear_flag(ctx->val_switch_icon, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_color(
        ctx->val_switch_icon,
        ctx->is_on ? lv_color_hex(tone_color::mark_on(accent, lv_color_to_u32(brightness_dash_color(ctx))))
                   : lv_color_hex(tone_color::off_icon()),
        0);
    lv_label_set_text(ctx->val_switch_icon, getMdiChar(get_switch_slider_icon_name(ctx)).c_str());
    lv_obj_center(ctx->val_switch_icon);
  }

  lv_obj_move_foreground(ctx->val_cap);
  if (invalidate) lv_obj_invalidate(ctx->val_slider);
}

static void update_brightness_slider_visuals(LightPopupContext* ctx, uint32_t icon_rgb, bool invalidate) {
  if (!ctx || !ctx->val_slider) return;
  if (is_simple_switch_popup(ctx)) {
    update_switch_slider_visuals(ctx, icon_rgb, invalidate);
    return;
  }
  // The track like the Switch tile's bar (control_fill), the fill in the
  // light color.
  lv_color_t track;
  lv_opa_t track_opa;
  control_fill(ctx, icon_rgb, track, track_opa);
  lv_obj_set_style_bg_color(ctx->val_slider, track, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(ctx->val_slider, track_opa, LV_PART_MAIN);
  lv_obj_set_style_border_width(ctx->val_slider, 0, LV_PART_MAIN);
  ctx->brightness_draw_color = tone_color::light_accent(icon_rgb);
  if (ctx->val_fill) {
    lv_obj_add_flag(ctx->val_fill, LV_OBJ_FLAG_HIDDEN);
  }
  if (ctx->val_cap) {
    lv_obj_add_flag(ctx->val_cap, LV_OBJ_FLAG_HIDDEN);
  }
  if (ctx->val_dash) {
    lv_obj_add_flag(ctx->val_dash, LV_OBJ_FLAG_HIDDEN);
  }
  if (ctx->val_switch_icon) {
    lv_obj_add_flag(ctx->val_switch_icon, LV_OBJ_FLAG_HIDDEN);
  }
  update_brightness_fill(ctx);
  if (invalidate) lv_obj_invalidate(ctx->val_slider);
}

static int brightness_center_y_for_value(int track_height, uint8_t value) {
  if (track_height <= 1 || value == 0) return -1;

  const int min_center_y = kVerticalSliderRadius;
  const int max_center_y = track_height - kVerticalSliderRadius;
  const int usable_range = max_center_y - min_center_y;
  if (value >= 100 || usable_range <= 0) return min_center_y;
  if (value <= 1) return max_center_y;

  const float progress = static_cast<float>(100 - value) / 99.0f;
  return min_center_y +
         static_cast<int>(lroundf(progress * static_cast<float>(usable_range)));
}

static void invalidate_brightness_change(LightPopupContext* ctx,
                                         bool old_active,
                                         int old_center_y,
                                         bool new_active,
                                         int new_center_y) {
  if (!ctx || !ctx->val_slider) return;

  lv_area_t slider_area;
  lv_obj_get_coords(ctx->val_slider, &slider_area);
  const int track_height = lv_area_get_height(&slider_area);
  if (track_height <= 0) return;

  int local_y1 = 0;
  int local_y2 = track_height - 1;
  if (old_active && new_active) {
    const int upper_center =
        old_center_y < new_center_y ? old_center_y : new_center_y;
    const int lower_center =
        old_center_y > new_center_y ? old_center_y : new_center_y;
    local_y1 = upper_center - kVerticalSliderRadius;
    local_y2 = lower_center + kVerticalSliderRadius - 1;
  } else if (old_active) {
    local_y1 = old_center_y - kVerticalSliderRadius;
  } else if (new_active) {
    local_y1 = new_center_y - kVerticalSliderRadius;
  }

  if (local_y1 < 0) local_y1 = 0;
  if (local_y2 >= track_height) local_y2 = track_height - 1;

  lv_area_t dirty = {
      slider_area.x1,
      static_cast<lv_coord_t>(slider_area.y1 + local_y1),
      slider_area.x2,
      static_cast<lv_coord_t>(slider_area.y1 + local_y2),
  };
  lv_obj_invalidate_area(ctx->val_slider, &dirty);
}

static void update_brightness_fill(LightPopupContext* ctx) {
  if (!ctx || !ctx->val_slider) return;

  lv_area_t track_area;
  lv_obj_get_coords(ctx->val_slider, &track_area);
  const int track_height = lv_area_get_height(&track_area);
  if (track_height <= 1) return;

  const uint8_t value = (ctx->is_on || ctx->val > 0) ? ctx->val : 0;
  const bool new_active = value > 0;
  const lv_point_t finger = {track_area.x1, track_area.y1 + ctx->brightness_finger_y};
  const bool at_finger = new_active && ctx->brightness_finger_y >= kVerticalSliderRadius &&
                         ctx->brightness_finger_y <= track_height - kVerticalSliderRadius &&
                         brightness_value_from_point(track_area, finger) == value;
  const int new_center_y =
      !new_active ? -1 : at_finger ? ctx->brightness_finger_y : brightness_center_y_for_value(track_height, value);
  const bool old_active = ctx->brightness_draw_active;
  const int old_center_y = ctx->brightness_draw_center_y;

  if (old_active == new_active && old_center_y == new_center_y) return;

  ctx->brightness_draw_active = new_active;
  ctx->brightness_draw_center_y = static_cast<int16_t>(new_center_y);
  invalidate_brightness_change(
      ctx, old_active, old_center_y, new_active, new_center_y);
}

// The brightness handle line: the popup card's color, like the handle line
// of the tile on its card.
static lv_color_t brightness_dash_color(const LightPopupContext* ctx) { return popup_surface::card(ctx->card_bg); }

static void on_brightness_slider_draw(lv_event_t* e) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  if (lv_event_get_code(e) != LV_EVENT_DRAW_MAIN) return;
  LightPopupContext* ctx =
      static_cast<LightPopupContext*>(lv_event_get_user_data(e));
  if (!ctx || !ctx->val_slider || is_simple_switch_popup(ctx) ||
      !ctx->brightness_draw_active || ctx->brightness_draw_center_y < 0) {
    return;
  }

  lv_layer_t* layer = lv_event_get_layer(e);
  if (!layer) return;

  lv_area_t slider_area;
  lv_obj_get_coords(ctx->val_slider, &slider_area);
  const lv_coord_t center_y = static_cast<lv_coord_t>(
      slider_area.y1 + ctx->brightness_draw_center_y);
  const lv_color_t fill_color =
      lv_color_hex(ctx->brightness_draw_color);

  lv_draw_rect_dsc_t rect_dsc;
  lv_draw_rect_dsc_init(&rect_dsc);
  rect_dsc.base.layer = layer;
  rect_dsc.bg_color = fill_color;
  rect_dsc.bg_opa = LV_OPA_COVER;
  rect_dsc.border_opa = LV_OPA_TRANSP;

  // Draw one compound fill with fixed radii:
  //   1. the moving top cap contributes only its upper half,
  //   2. a square middle section hides all internal rounded corners,
  //   3. the fixed bottom cap contributes only its lower half.
  // This keeps both outer radii stable at every brightness value.
  lv_area_t top_cap_area = {
      slider_area.x1,
      static_cast<lv_coord_t>(center_y - kVerticalSliderRadius),
      slider_area.x2,
      static_cast<lv_coord_t>(center_y + kVerticalSliderRadius - 1),
  };
  rect_dsc.radius = kVerticalSliderRadius;
  lv_draw_rect(layer, &rect_dsc, &top_cap_area);

  const lv_coord_t bottom_center_y = static_cast<lv_coord_t>(
      slider_area.y2 - kVerticalSliderRadius + 1);
  lv_area_t bottom_cap_area = {
      slider_area.x1,
      static_cast<lv_coord_t>(bottom_center_y - kVerticalSliderRadius),
      slider_area.x2,
      static_cast<lv_coord_t>(bottom_center_y + kVerticalSliderRadius - 1),
  };
  lv_draw_rect(layer, &rect_dsc, &bottom_cap_area);

  lv_area_t middle_area = {
      slider_area.x1,
      center_y,
      slider_area.x2,
      bottom_center_y,
  };
  rect_dsc.radius = 0;
  lv_draw_rect(layer, &rect_dsc, &middle_area);

  lv_draw_rect_dsc_t dash_dsc;
  lv_draw_rect_dsc_init(&dash_dsc);
  dash_dsc.base.layer = layer;
  // The notch is read at draw time, so a new card color needs no rebuild; a
  // mark on the fill (dark on a light fill, else the card's cut-out or white).
  dash_dsc.bg_color =
      lv_color_hex(tone_color::notch_on(ctx->brightness_draw_color, lv_color_to_u32(brightness_dash_color(ctx))));
  dash_dsc.bg_opa = LV_OPA_COVER;
  dash_dsc.border_opa = LV_OPA_TRANSP;
  dash_dsc.radius = LV_RADIUS_CIRCLE;

  const lv_coord_t dash_x1 = static_cast<lv_coord_t>(
      slider_area.x1 + ((lv_area_get_width(&slider_area) -
                         kBrightnessDashWidth) /
                        2));
  const lv_coord_t dash_y1 = static_cast<lv_coord_t>(
      center_y - (kBrightnessDashHeight / 2));
  lv_area_t dash_area = {
      dash_x1,
      dash_y1,
      static_cast<lv_coord_t>(dash_x1 + kBrightnessDashWidth - 1),
      static_cast<lv_coord_t>(dash_y1 + kBrightnessDashHeight - 1),
  };
  lv_draw_rect(layer, &dash_dsc, &dash_area);
}

static void update_temperature_slider_visuals(LightPopupContext* ctx, bool invalidate) {
  if (!ctx || !ctx->temp_slider || !ctx->supports_temperature) return;
  lv_obj_set_style_bg_color(
      ctx->temp_slider,
      color_from_temperature_kelvin(ctx->min_color_temp_kelvin),
      LV_PART_MAIN);
  lv_obj_set_style_bg_grad_color(
      ctx->temp_slider,
      color_from_temperature_kelvin(ctx->max_color_temp_kelvin),
      LV_PART_MAIN);
  lv_obj_set_style_bg_grad_dir(ctx->temp_slider, LV_GRAD_DIR_VER, LV_PART_MAIN);
  lv_obj_set_style_bg_opa(ctx->temp_slider, LV_OPA_COVER, LV_PART_MAIN);
  update_temperature_handle(ctx);
  if (invalidate) lv_obj_invalidate(ctx->temp_slider);
}

static void update_temperature_handle(LightPopupContext* ctx) {
  if (!ctx || !ctx->temp_slider || !ctx->temp_slider_handle || !ctx->temp_slider_wrap) return;

  lv_area_t track_area;
  lv_area_t wrap_area;
  lv_obj_get_coords(ctx->temp_slider, &track_area);
  lv_obj_get_coords(ctx->temp_slider_wrap, &wrap_area);

  const int track_height = lv_area_get_height(&track_area);
  if (track_height <= 1) return;

  if (!ctx->use_color_temperature) {
    lv_obj_add_flag(ctx->temp_slider_handle, LV_OBJ_FLAG_HIDDEN);
    return;
  }

  lv_obj_clear_flag(ctx->temp_slider_handle, LV_OBJ_FLAG_HIDDEN);
  const lv_color_t handle_color = color_from_temperature_kelvin(ctx->color_temp_kelvin);
  lv_obj_set_style_bg_color(ctx->temp_slider_handle, handle_color, 0);
  // Its notch is a mark on it: dark on the light Kelvin colors in the light
  // theme, the card's cut-out in the dark one (tone_color::mark_on).
  if (ctx->temp_handle_dash) {
    // The Kelvin knob's line: dark on the light knob (user 2026-10-10).
    const lv_color_t notch = lv_color_hex(tone_color::mark_on(
        lv_color_to_u32(handle_color) & 0xFFFFFF, lv_color_to_u32(popup_surface::card(ctx->card_bg))));
    if (!lv_color_eq(lv_obj_get_style_bg_color(ctx->temp_handle_dash, LV_PART_MAIN), notch)) {
      lv_obj_set_style_bg_color(ctx->temp_handle_dash, notch, 0);
    }
  }

  float ratio = get_color_temp_ratio(ctx->color_temp_kelvin,
                                     ctx->min_color_temp_kelvin,
                                     ctx->max_color_temp_kelvin);

  const int center_x = track_area.x1 + (lv_area_get_width(&track_area) / 2);
  const int half_handle = kTempHandleHeight / 2;
  const int min_center_y = track_area.y1 + half_handle;
  const int max_center_y = track_area.y2 - half_handle + 1;
  const int usable_range = max_center_y - min_center_y;
  int center_y = min_center_y;
  if (usable_range > 0) {
    center_y += static_cast<int>(lroundf(ratio * static_cast<float>(usable_range)));
  }
  const int local_x = center_x - wrap_area.x1 - (kTempHandleWidth / 2);
  const int local_y = center_y - wrap_area.y1 - (kTempHandleHeight / 2);

  lv_obj_set_pos(ctx->temp_slider_handle, local_x, local_y);
}

static bool is_mode_available(const LightPopupContext* ctx, LightPopupMode mode) {
  if (!ctx || !ctx->is_light) return false;
  switch (mode) {
    case LightPopupMode::Brightness: return ctx->supports_brightness;
    case LightPopupMode::Color: return ctx->supports_color;
    case LightPopupMode::Temperature: return ctx->supports_temperature;
  }
  return false;
}

static void set_control_disabled(lv_obj_t* object, bool disabled) {
  if (!object) return;
  if (disabled) {
    lv_obj_add_state(object, LV_STATE_DISABLED);
  } else {
    lv_obj_clear_state(object, LV_STATE_DISABLED);
  }
}

// A mode button: the selected one and a press show the control fill
// (control_fill) without the theme's darkening.
static void style_control_button(lv_obj_t* button,
                                 lv_obj_t* icon,
                                 bool active,
                                 bool enabled,
                                 uint32_t card,
                                 lv_color_t fill,
                                 lv_opa_t fill_opa) {
  if (!button) return;
  auto apply_selector = [&](lv_style_selector_t selector, bool pressed) {
    const lv_opa_t bg_opa = enabled && (active || pressed) ? fill_opa : static_cast<lv_opa_t>(LV_OPA_TRANSP);
    popup_nav_style::set_bg(button, fill, bg_opa, selector);
    popup_nav_style::no_press_filter(button, selector);
    lv_obj_set_style_border_width(button, 0, selector);
    lv_obj_set_style_border_opa(button, LV_OPA_TRANSP, selector);
    lv_obj_set_style_outline_width(button, 0, selector);
    lv_obj_set_style_shadow_width(button, 0, selector);
    lv_obj_set_style_shadow_opa(button, LV_OPA_TRANSP, selector);
    lv_obj_set_style_anim_time(button, 0, selector);
    lv_obj_set_style_transform_width(button, 0, selector);
    lv_obj_set_style_transform_height(button, 0, selector);
    lv_obj_set_style_translate_y(button, 0, selector);
  };
  apply_selector(0, false);
  apply_selector(LV_STATE_PRESSED, true);
  if (icon) {
    // A disabled button has no fill, so its icon is a lighter step of the card.
    const lv_color_t disabled_color = popup_surface::lighter(card, popup_surface::kDisabled);
    lv_obj_set_style_text_color(
        icon,
        enabled ? lv_color_hex(ui_theme::text()) : disabled_color,
        0);
    lv_obj_set_style_text_color(
        icon,
        enabled ? lv_color_hex(ui_theme::text()) : disabled_color,
        LV_STATE_PRESSED);
  }
}

static lv_obj_t* get_control_button_slot(lv_obj_t* button) {
  return button;
}

static void apply_mode_visibility(LightPopupContext* ctx) {
  if (!ctx) return;
  const bool show_switch_slider = is_simple_switch_popup(ctx);
  const bool show_controls_row = !show_switch_slider;
  const uint8_t available_mode_count =
      (ctx->supports_brightness ? 1 : 0) +
      (ctx->supports_color ? 1 : 0) +
      (ctx->supports_temperature ? 1 : 0);
  const bool show_mode_buttons = show_controls_row && ctx->is_light && available_mode_count > 1;
  const bool show_brightness =
      show_switch_slider || (ctx->is_light && ctx->mode == LightPopupMode::Brightness && ctx->supports_brightness);
  const bool show_color = ctx->is_light && ctx->mode == LightPopupMode::Color && ctx->supports_color;
  const bool show_temperature = ctx->is_light && ctx->mode == LightPopupMode::Temperature && ctx->supports_temperature;
  const bool show_brightness_button = show_mode_buttons && ctx->supports_brightness;
  const bool show_color_button = show_mode_buttons && ctx->supports_color;
  const bool show_temperature_button = show_mode_buttons && ctx->supports_temperature;

  if (ctx->brightness_panel) {
    if (show_brightness) lv_obj_clear_flag(ctx->brightness_panel, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(ctx->brightness_panel, LV_OBJ_FLAG_HIDDEN);
  }
  if (ctx->color_panel) {
#if defined(DEVICE_S3_LARGE_PANEL)
    if (show_color && !ctx->color_field_ready) render_color_field(ctx);
#endif
    if (show_color) lv_obj_clear_flag(ctx->color_panel, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(ctx->color_panel, LV_OBJ_FLAG_HIDDEN);
  }
  if (ctx->temperature_panel) {
    if (show_temperature) lv_obj_clear_flag(ctx->temperature_panel, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(ctx->temperature_panel, LV_OBJ_FLAG_HIDDEN);
  }
  if (ctx->main_panel) {
    lv_obj_clear_flag(ctx->main_panel, LV_OBJ_FLAG_HIDDEN);
  }
  if (ctx->controls_row) {
    if (show_controls_row) lv_obj_clear_flag(ctx->controls_row, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(ctx->controls_row, LV_OBJ_FLAG_HIDDEN);
  }
  if (ctx->brightness_button) {
    lv_obj_t* slot = get_control_button_slot(ctx->brightness_button);
    if (slot) {
      if (show_brightness_button) lv_obj_clear_flag(slot, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(slot, LV_OBJ_FLAG_HIDDEN);
    }
  }
  if (ctx->color_button) {
    lv_obj_t* slot = get_control_button_slot(ctx->color_button);
    if (slot) {
      if (show_color_button) lv_obj_clear_flag(slot, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(slot, LV_OBJ_FLAG_HIDDEN);
    }
  }
  if (ctx->temperature_button) {
    lv_obj_t* slot = get_control_button_slot(ctx->temperature_button);
    if (slot) {
      if (show_temperature_button) lv_obj_clear_flag(slot, LV_OBJ_FLAG_HIDDEN);
      else lv_obj_add_flag(slot, LV_OBJ_FLAG_HIDDEN);
    }
  }

  lv_color_t fill;
  lv_opa_t fill_opa;
  control_fill(ctx, get_preview_icon_rgb(ctx), fill, fill_opa);
  style_control_button(ctx->brightness_button,
                       ctx->brightness_button_icon,
                       ctx->mode == LightPopupMode::Brightness,
                       ctx->available && ctx->is_light &&
                           ctx->supports_brightness,
                       ctx->card_bg, fill, fill_opa);
  style_control_button(ctx->color_button,
                       ctx->color_button_icon,
                       ctx->mode == LightPopupMode::Color,
                       ctx->available && ctx->is_light &&
                           ctx->supports_color,
                       ctx->card_bg, fill, fill_opa);
  style_control_button(ctx->temperature_button,
                       ctx->temperature_button_icon,
                       ctx->mode == LightPopupMode::Temperature,
                       ctx->available && ctx->is_light &&
                           ctx->supports_temperature,
                       ctx->card_bg, fill, fill_opa);
  set_control_disabled(ctx->power_button, !ctx->available);
  set_control_disabled(
      ctx->brightness_button,
      !ctx->available || !ctx->is_light || !ctx->supports_brightness);
  set_control_disabled(
      ctx->color_button,
      !ctx->available || !ctx->is_light || !ctx->supports_color);
  set_control_disabled(
      ctx->temperature_button,
      !ctx->available || !ctx->is_light || !ctx->supports_temperature);
  set_control_disabled(ctx->val_slider, !ctx->available);
  set_control_disabled(
      ctx->color_field_frame,
      !ctx->available || !ctx->supports_color);
  set_control_disabled(
      ctx->temp_slider,
      !ctx->available || !ctx->supports_temperature);
}

static void set_mode(LightPopupContext* ctx, LightPopupMode mode) {
  if (!ctx || !ctx->available || !is_mode_available(ctx, mode)) return;
  ctx->mode = mode;
  apply_mode_visibility(ctx);
  update_preview(ctx);
}

static void publish_light_popup(LightPopupContext* ctx) {
  if (!ctx || !ctx->available || !ctx->entity_id.length()) return;
  if (!ctx->is_light) {
    mqttPublishSwitchCommand(ctx->entity_id.c_str(), ctx->is_on ? "on" : "off");
    return;
  }
  if (!ctx->is_on) {
    mqttPublishLightCommand(ctx->entity_id.c_str(), "off", -1, false, 0, -1);
    return;
  }

  const int brightness = ctx->supports_brightness ? ctx->val : -1;
  const bool has_color = ctx->supports_color && !ctx->use_color_temperature;
  const uint32_t rgb = has_color ? color_from_hsv(ctx->hue, ctx->sat, 100) : 0;
  const int color_temp_kelvin =
      (ctx->supports_temperature && ctx->use_color_temperature) ? ctx->color_temp_kelvin : -1;
  mqttPublishLightCommand(ctx->entity_id.c_str(), "on", brightness, has_color, rgb, color_temp_kelvin);
}

static void sync_bound_tile_from_popup(LightPopupContext* ctx) {
  if (!ctx || !ctx->available || !ctx->has_tile_ref ||
      ctx->tile_index >= TILES_PER_GRID) {
    return;
  }
  String payload;
  if (!ctx->is_light) {
    payload = ctx->is_on ? "on" : "off";
  } else {
    payload.reserve(120);
    payload = "{\"state\":\"";
    payload += ctx->is_on ? "on" : "off";
    payload += "\"";
    if (ctx->supports_brightness) {
      payload += ",\"brightness_pct\":";
      payload += String(ctx->is_on ? ctx->val : 0);
    }
    if (ctx->supports_temperature && ctx->use_color_temperature) {
      payload += ",\"color_temp_kelvin\":";
      payload += String(ctx->color_temp_kelvin);
    } else if (ctx->supports_color) {
      payload += ",\"hs_color\":[";
      payload += String(ctx->hue);
      payload += ",";
      payload += String(ctx->sat);
      payload += "]";
    }
    payload += "}";
  }
  update_switch_tile_state(static_cast<GridType>(ctx->tile_grid), ctx->tile_index, payload.c_str());
}

// The tile the popup was opened from keeps the popup's on/off and level
// against Home Assistant's echoes while the popup changes them
// (switch_tile_hold_from_popup).
static void hold_bound_tile(LightPopupContext* ctx, bool released) {
  if (!ctx || !ctx->available || !ctx->has_tile_ref || ctx->tile_index >= TILES_PER_GRID) return;
  const bool level = ctx->is_light && ctx->supports_brightness;
  const uint8_t value = level ? (ctx->is_on ? ctx->val : 0) : (ctx->is_on ? 1 : 0);
  switch_tile_hold_from_popup(static_cast<GridType>(ctx->tile_grid), ctx->tile_index, value, level, released);
}

static bool can_live_publish(const LightPopupContext* ctx) {
  if (!ctx || !ctx->available || !ctx->user_dragging || !ctx->drag_moved ||
      !ctx->is_light || !ctx->entity_id.length()) {
    return false;
  }
  return !ctx->card || !lv_obj_has_flag(ctx->card, LV_OBJ_FLAG_HIDDEN);
}

static void publish_brightness(LightPopupContext* ctx);
static void publish_color(LightPopupContext* ctx);
static void publish_color_temperature(LightPopupContext* ctx);

static LightPublishKind publish_kind_for(LightPopupMode mode) {
  switch (mode) {
    case LightPopupMode::Brightness:
      return LightPublishKind::Brightness;
    case LightPopupMode::Color:
      return LightPublishKind::Color;
    case LightPopupMode::Temperature:
      return LightPublishKind::Temperature;
  }
  return LightPublishKind::State;
}

static void publish_kind(LightPopupContext* ctx, LightPublishKind kind) {
  switch (kind) {
    case LightPublishKind::Brightness:
      publish_brightness(ctx);
      break;
    case LightPublishKind::Color:
      publish_color(ctx);
      break;
    case LightPublishKind::Temperature:
      publish_color_temperature(ctx);
      break;
    case LightPublishKind::State:
      publish_light_popup(ctx);
      break;
  }
}

// One number per sent slider value, so a release can skip repeating the
// value its gesture already sent. State is never treated as a repeat.
static uint32_t publish_signature(const LightPopupContext* ctx,
                                  LightPublishKind kind) {
  switch (kind) {
    case LightPublishKind::Brightness:
      return 0x10000000u | (ctx->is_on ? ctx->val : 0u);
    case LightPublishKind::Color:
      return 0x20000000u | (static_cast<uint32_t>(ctx->hue) << 8) | ctx->sat;
    case LightPublishKind::Temperature:
      return 0x30000000u | ctx->color_temp_kelvin;
    case LightPublishKind::State:
      break;
  }
  return 0;
}

static void send_paced(LightPopupContext* ctx, LightPublishKind kind) {
  publish_kind(ctx, kind);
  ctx->pacer.sent(millis(), publish_signature(ctx, kind));
}

static void cancel_pending_live_publish(LightPopupContext* ctx) {
  if (!ctx) return;
  if (ctx->live_publish_timer) {
    lv_timer_delete(ctx->live_publish_timer);
    ctx->live_publish_timer = nullptr;
  }
  ctx->live_publish_pending = false;
}

static void cancel_pending_final_publish(LightPopupContext* ctx) {
  if (!ctx) return;
  if (ctx->final_publish_timer) {
    lv_timer_delete(ctx->final_publish_timer);
    ctx->final_publish_timer = nullptr;
  }
  ctx->final_publish_pending = false;
}

// A final value waiting for its command gap goes out at once when the popup
// closes or switches entity; it is never dropped.
static void flush_pending_final_publish(LightPopupContext* ctx) {
  if (!ctx) return;
  const bool pending = ctx->final_publish_pending;
  const LightPublishKind kind = ctx->final_publish_kind;
  cancel_pending_final_publish(ctx);
  if (pending) send_paced(ctx, kind);
}

static void final_publish_timer_cb(lv_timer_t* timer) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  LightPopupContext* ctx =
      static_cast<LightPopupContext*>(lv_timer_get_user_data(timer));
  if (!ctx) return;
  if (ctx->final_publish_timer == timer) {
    ctx->final_publish_timer = nullptr;
  }
  if (!ctx->final_publish_pending) return;
  ctx->final_publish_pending = false;
  send_paced(ctx, ctx->final_publish_kind);
}

// Release, tap and button path (GitHub issue #11): the final value always
// goes out, at least one pacer interval after the previous command, and is
// skipped when the gesture already sent exactly this value.
static void commit_paced(LightPopupContext* ctx, LightPublishKind kind) {
  if (!ctx) return;
  cancel_pending_live_publish(ctx);
  hold_bound_tile(ctx, true);
  sync_bound_tile_from_popup(ctx);
  const bool repeat = kind != LightPublishKind::State &&
                      ctx->pacer.final_redundant(publish_signature(ctx, kind));
  ctx->pacer.end_gesture();
  if (repeat) return;

  // A different kind already waiting: one State command carries both.
  if (ctx->final_publish_pending && ctx->final_publish_kind != kind) {
    kind = LightPublishKind::State;
  }
  const uint32_t wait = ctx->pacer.wait(millis());
  if (wait == 0) {
    cancel_pending_final_publish(ctx);
    send_paced(ctx, kind);
    return;
  }
  ctx->final_publish_kind = kind;
  ctx->final_publish_pending = true;
  if (ctx->final_publish_timer) return;
  ctx->final_publish_timer = lv_timer_create(final_publish_timer_cb, wait, ctx);
  if (ctx->final_publish_timer) {
    lv_timer_set_repeat_count(ctx->final_publish_timer, 1);
    return;
  }
  // LVGL timer allocation failed: send now rather than lose the value.
  ctx->final_publish_pending = false;
  send_paced(ctx, kind);
}

static void commit_popup_state(LightPopupContext* ctx) {
  if (!ctx) return;
  if (!ctx->available) return;
  commit_paced(ctx, LightPublishKind::State);
}

static void live_publish_timer_cb(lv_timer_t* timer) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  LightPopupContext* ctx =
      static_cast<LightPopupContext*>(lv_timer_get_user_data(timer));
  if (!ctx) return;
  if (ctx->live_publish_timer == timer) {
    ctx->live_publish_timer = nullptr;
  }
  if (!ctx->live_publish_pending) return;

  const LightPopupMode mode = ctx->pending_live_publish_mode;
  ctx->live_publish_pending = false;
  if (!can_live_publish(ctx)) return;

  send_paced(ctx, publish_kind_for(mode));
}

static void schedule_live_publish(LightPopupContext* ctx,
                                  LightPopupMode mode) {
  if (!can_live_publish(ctx)) return;
  const uint32_t wait = ctx->pacer.wait(millis());
  if (wait == 0) {
    cancel_pending_live_publish(ctx);
    send_paced(ctx, publish_kind_for(mode));
    return;
  }

  // Preserve the newest value instead of dropping it inside the pacing
  // window. The one-shot timer publishes the current context value at the
  // next allowed instant, even when the finger has stopped at an endpoint.
  ctx->pending_live_publish_mode = mode;
  ctx->live_publish_pending = true;
  if (ctx->live_publish_timer) return;

  ctx->live_publish_timer =
      lv_timer_create(live_publish_timer_cb, wait, ctx);
  if (ctx->live_publish_timer) {
    lv_timer_set_repeat_count(ctx->live_publish_timer, 1);
    return;
  }

  // Extremely unlikely LVGL timer-allocation failure: skip this live value;
  // the paced final publish on release still sends the current value.
  ctx->live_publish_pending = false;
}

static void publish_brightness(LightPopupContext* ctx) {
  if (!ctx || !ctx->available || !ctx->is_light ||
      !ctx->supports_brightness ||
      !ctx->entity_id.length()) {
    return;
  }
  if (!ctx->is_on || ctx->val == 0) {
    mqttPublishLightCommand(
        ctx->entity_id.c_str(), "off", -1, false, 0, -1);
    return;
  }
  mqttPublishLightCommand(
      ctx->entity_id.c_str(), "on", ctx->val, false, 0, -1);
}

static void commit_brightness(LightPopupContext* ctx) {
  commit_paced(ctx, LightPublishKind::Brightness);
}

static void maybe_live_publish_brightness(LightPopupContext* ctx) {
  schedule_live_publish(ctx, LightPopupMode::Brightness);
}

static void publish_color(LightPopupContext* ctx) {
  if (!ctx || !ctx->available || !ctx->is_light || !ctx->supports_color ||
      !ctx->entity_id.length()) {
    return;
  }
  mqttPublishLightCommand(
      ctx->entity_id.c_str(),
      "on",
      -1,
      true,
      color_from_hsv(ctx->hue, ctx->sat, 100),
      -1);
}

static void commit_color(LightPopupContext* ctx) {
  commit_paced(ctx, LightPublishKind::Color);
}

static void maybe_live_publish_color(LightPopupContext* ctx) {
  schedule_live_publish(ctx, LightPopupMode::Color);
}

static void publish_color_temperature(LightPopupContext* ctx) {
  if (!ctx || !ctx->available || !ctx->is_light ||
      !ctx->supports_temperature ||
      !ctx->entity_id.length()) {
    return;
  }
  mqttPublishLightCommand(
      ctx->entity_id.c_str(),
      "on",
      -1,
      false,
      0,
      static_cast<int>(ctx->color_temp_kelvin));
}

static void commit_color_temperature(LightPopupContext* ctx) {
  commit_paced(ctx, LightPublishKind::Temperature);
}

static void maybe_live_publish_color_temperature(LightPopupContext* ctx) {
  schedule_live_publish(ctx, LightPopupMode::Temperature);
}

static void update_preview(LightPopupContext* ctx) {
  if (!ctx) return;
  const uint32_t icon_rgb = get_preview_icon_rgb(ctx);
  update_header_and_power_visuals(ctx, icon_rgb);
  if (is_visible_obj(ctx->brightness_panel)) {
    update_brightness_slider_visuals(ctx, icon_rgb, true);
  }
  update_top_value_label(ctx);
  if (is_visible_obj(ctx->val_value)) {
    update_value_label(ctx->val_value, ctx->val_value_unit, ctx->val, "%");
  }
  if (is_visible_obj(ctx->temperature_panel)) {
    update_temperature_slider_visuals(ctx, true);
    if (is_visible_obj(ctx->temp_value_label)) {
      update_temperature_value_label(ctx);
    }
  }
  if (is_visible_obj(ctx->color_panel)) {
    update_color_field_cursor(ctx);
  }
}

static lv_obj_t* create_color_field_panel(lv_obj_t* parent,
                                          lv_obj_t** frame_out,
                                          lv_obj_t** canvas_out,
                                          lv_obj_t** cursor_out) {
  lv_obj_t* wrap = lv_obj_create(parent);
  lv_obj_set_size(wrap, LV_PCT(100), kColorFieldWrapHeight);
  lv_obj_set_style_bg_opa(wrap, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(wrap, 0, 0);
  lv_obj_set_style_pad_all(wrap, 0, 0);
  lv_obj_set_layout(wrap, LV_LAYOUT_FLEX);
  lv_obj_set_flex_flow(wrap, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(wrap, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_add_flag(wrap, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

  lv_obj_t* frame = lv_obj_create(wrap);
  lv_obj_set_size(frame, kColorFieldWidth, kColorFieldHeight);
  lv_obj_set_style_bg_opa(frame, LV_OPA_TRANSP, 0);
  lv_obj_set_style_radius(frame, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_border_width(frame, 0, 0);
  lv_obj_set_style_pad_all(frame, 0, 0);
  lv_obj_set_style_clip_corner(frame, false, 0);
  lv_obj_clear_flag(frame, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(frame, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(frame, LV_OBJ_FLAG_OVERFLOW_VISIBLE);

  lv_obj_t* canvas = lv_canvas_create(frame);
  lv_obj_set_size(canvas, kColorFieldWidth, kColorFieldHeight);
  lv_obj_center(canvas);
  lv_obj_clear_flag(canvas, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_t* cursor = lv_obj_create(wrap);
  lv_obj_set_size(cursor, kColorFieldCursorSize, kColorFieldCursorSize);
  lv_obj_set_style_radius(cursor, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(cursor, LV_OPA_COVER, 0);
  // Exactly the dark theme's cursor in both themes (user 2026-10-10): a white
  // ring around the picked color.
  lv_obj_set_style_bg_color(cursor, lv_color_hex(ui_theme::kDark.icon), 0);
  lv_obj_set_style_border_width(cursor, 3, 0);
  lv_obj_set_style_border_color(cursor, lv_color_hex(ui_theme::kDark.text), 0);
  lv_obj_set_style_outline_width(cursor, 1, 0);
  lv_obj_set_style_outline_color(cursor, lv_color_hex(0x111111), 0);
  lv_obj_set_style_shadow_width(cursor, 12, 0);
  lv_obj_set_style_shadow_opa(cursor, LV_OPA_30, 0);
  lv_obj_set_style_shadow_color(cursor, lv_color_black(), 0);
  lv_obj_add_flag(cursor, LV_OBJ_FLAG_IGNORE_LAYOUT);
  lv_obj_clear_flag(cursor, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(cursor, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scrollbar_mode(cursor, LV_SCROLLBAR_MODE_OFF);
  lv_obj_move_foreground(cursor);

  if (frame_out) *frame_out = frame;
  if (canvas_out) *canvas_out = canvas;
  if (cursor_out) *cursor_out = cursor;
  return wrap;
}

static lv_obj_t* create_vertical_slider_panel(lv_obj_t* parent,
                                              lv_obj_t** slider_out,
                                              lv_obj_t** fill_out,
                                              lv_obj_t** cap_out,
                                              lv_obj_t** dash_out,
                                              lv_obj_t** switch_icon_out,
                                              lv_obj_t** value_out,
                                              bool warm_style) {
  lv_obj_t* panel = lv_obj_create(parent);
  lv_obj_set_size(panel, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_opa(panel, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(panel, 0, 0);
  lv_obj_set_style_pad_all(panel, 0, 0);
  lv_obj_set_layout(panel, LV_LAYOUT_FLEX);
  lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(panel, kVerticalValueLabelPadTop, 0);
  lv_obj_clear_flag(panel, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scrollbar_mode(panel, LV_SCROLLBAR_MODE_OFF);

  lv_obj_t* slider = lv_obj_create(panel);
  lv_obj_set_size(slider, kVerticalSliderWidth, kVerticalSliderHeight);
  lv_obj_set_style_radius(slider, kVerticalSliderRadius, 0);
  lv_obj_set_style_pad_all(slider, 0, 0);
  lv_obj_set_style_clip_corner(slider, true, 0);
  lv_obj_set_style_border_width(slider, 0, 0);
  lv_obj_clear_flag(slider, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(slider, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(slider, LV_OBJ_FLAG_PRESS_LOCK);
  lv_obj_set_ext_click_area(slider, 24);

  if (warm_style) {
    lv_obj_set_style_bg_color(slider, lv_color_hex(kTempWarmColor), 0);
    lv_obj_set_style_bg_grad_color(slider, lv_color_hex(kTempCoolColor), 0);
    lv_obj_set_style_bg_grad_dir(slider, LV_GRAD_DIR_VER, 0);
    lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, 0);
  } else {
    lv_obj_set_style_bg_color(slider, lv_color_hex(kDefaultColor), 0);
    lv_obj_set_style_bg_opa(slider, LV_OPA_30, 0);
  }

  lv_obj_t* fill = nullptr;
  lv_obj_t* cap = nullptr;
  lv_obj_t* dash = nullptr;
  lv_obj_t* switch_icon = nullptr;
  if (!warm_style) {
    fill = lv_obj_create(slider);
    lv_obj_set_style_radius(fill, 0, 0);
    lv_obj_set_style_bg_color(fill, lv_color_hex(kDefaultColor), 0);
    lv_obj_set_style_bg_opa(fill, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(fill, 0, 0);
    lv_obj_set_style_pad_all(fill, 0, 0);
    lv_obj_set_style_shadow_width(fill, 0, 0);
    lv_obj_add_flag(fill, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_clear_flag(fill, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(fill, LV_OBJ_FLAG_SCROLLABLE);

    cap = lv_obj_create(slider);
    lv_obj_set_size(cap, kVerticalSliderWidth, kVerticalSliderRadius * 2);
    lv_obj_set_style_radius(cap, kVerticalSliderRadius, 0);
    lv_obj_set_style_bg_color(cap, lv_color_hex(kDefaultColor), 0);
    lv_obj_set_style_bg_opa(cap, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(cap, 0, 0);
    lv_obj_set_style_pad_all(cap, 0, 0);
    lv_obj_set_style_shadow_width(cap, 0, 0);
    lv_obj_add_flag(cap, LV_OBJ_FLAG_IGNORE_LAYOUT);
    lv_obj_clear_flag(cap, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(cap, LV_OBJ_FLAG_SCROLLABLE);

    // Card-colored by apply_card_cutouts().
    dash = lv_obj_create(cap);
    lv_obj_set_size(dash, kBrightnessDashWidth, kBrightnessDashHeight);
    lv_obj_set_style_radius(dash, LV_RADIUS_CIRCLE, 0);
    lv_obj_set_style_bg_opa(dash, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(dash, 0, 0);
    lv_obj_set_style_shadow_width(dash, 0, 0);
    lv_obj_clear_flag(dash, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(dash, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_pos(
        dash,
        (kVerticalSliderWidth - kBrightnessDashWidth) / 2,
        kVerticalSliderRadius - (kBrightnessDashHeight / 2));

    switch_icon = lv_label_create(cap);
    lv_obj_set_style_text_font(switch_icon, FONT_MDI_ICONS, 0);
    popup_layout::applyIconScale(switch_icon);
    lv_obj_set_style_text_color(switch_icon, lv_color_hex(ui_theme::text()), 0);
    lv_label_set_text(switch_icon, "");
    lv_obj_center(switch_icon);
    lv_obj_add_flag(switch_icon, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(switch_icon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_clear_flag(switch_icon, LV_OBJ_FLAG_SCROLLABLE);
  }

  lv_obj_t* value = lv_label_create(panel);
  lv_obj_set_style_text_font(value, popup_layout::font24(), 0);
  lv_obj_set_style_text_color(value, lv_color_hex(ui_theme::text()), 0);
  lv_label_set_text(value, "");
  lv_obj_add_flag(value, LV_OBJ_FLAG_HIDDEN);

  if (slider_out) *slider_out = slider;
  if (fill_out) *fill_out = fill;
  if (cap_out) *cap_out = cap;
  if (dash_out) *dash_out = dash;
  if (switch_icon_out) *switch_icon_out = switch_icon;
  if (value_out) *value_out = value;
  return panel;
}

static lv_obj_t* create_temperature_panel(lv_obj_t* parent,
                                          lv_obj_t** wrap_out,
                                          lv_obj_t** slider_out,
                                          lv_obj_t** handle_out,
                                          lv_obj_t** dash_out,
                                          lv_obj_t** value_out) {
  lv_obj_t* panel = lv_obj_create(parent);
  lv_obj_set_size(panel, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_bg_opa(panel, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(panel, 0, 0);
  lv_obj_set_style_pad_all(panel, 0, 0);
  lv_obj_set_layout(panel, LV_LAYOUT_FLEX);
  lv_obj_set_flex_flow(panel, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(panel, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(panel, kVerticalValueLabelPadTop, 0);

  lv_obj_t* wrap = lv_obj_create(panel);
  lv_obj_set_size(wrap, kTempWrapWidth, kTempWrapHeight);
  lv_obj_set_style_bg_opa(wrap, LV_OPA_TRANSP, 0);
  lv_obj_set_style_radius(wrap, kVerticalSliderRadius, 0);
  lv_obj_set_style_border_width(wrap, 0, 0);
  lv_obj_set_style_pad_all(wrap, 0, 0);
  lv_obj_set_style_clip_corner(wrap, true, 0);
  lv_obj_clear_flag(wrap, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scrollbar_mode(wrap, LV_SCROLLBAR_MODE_OFF);
  lv_obj_clear_flag(wrap, LV_OBJ_FLAG_CLICKABLE);

  lv_obj_t* slider = lv_obj_create(wrap);
  lv_obj_set_size(slider, kVerticalSliderWidth, kVerticalSliderHeight);
  lv_obj_center(slider);
  lv_obj_set_style_radius(slider, kVerticalSliderRadius, 0);
  lv_obj_set_style_bg_color(slider, lv_color_hex(kTempWarmColor), 0);
  lv_obj_set_style_bg_grad_color(slider, lv_color_hex(kTempCoolColor), 0);
  lv_obj_set_style_bg_grad_dir(slider, LV_GRAD_DIR_VER, 0);
  lv_obj_set_style_bg_opa(slider, LV_OPA_COVER, 0);
  lv_obj_set_style_pad_all(slider, 0, 0);
  lv_obj_set_style_border_width(slider, 0, 0);
  lv_obj_clear_flag(slider, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(slider, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_add_flag(slider, LV_OBJ_FLAG_PRESS_LOCK);
  lv_obj_set_ext_click_area(slider, 24);

  lv_obj_t* handle = lv_obj_create(wrap);
  lv_obj_set_size(handle, kTempHandleWidth, kTempHandleHeight);
  lv_obj_set_style_bg_color(handle, lv_color_hex(kTempWarmColor), 0);
  lv_obj_set_style_bg_opa(handle, LV_OPA_COVER, 0);
  lv_obj_set_style_radius(handle, kTempHandleRadius, 0);
  lv_obj_set_style_border_width(handle, 0, 0);
  lv_obj_set_style_outline_width(handle, 0, 0);
  lv_obj_set_style_shadow_width(handle, 18, 0);
  lv_obj_set_style_shadow_color(handle, lv_color_black(), 0);
  lv_obj_set_style_shadow_opa(handle, LV_OPA_20, 0);
  lv_obj_set_style_shadow_ofs_x(handle, 0, 0);
  lv_obj_set_style_shadow_ofs_y(handle, 0, 0);
  lv_obj_add_flag(handle, LV_OBJ_FLAG_IGNORE_LAYOUT);
  lv_obj_clear_flag(handle, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(handle, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scrollbar_mode(handle, LV_SCROLLBAR_MODE_OFF);
  lv_obj_move_foreground(handle);

  // Card-colored by apply_card_cutouts().
  lv_obj_t* dash = lv_obj_create(handle);
  lv_obj_set_size(dash, kTempHandleDashWidth, kTempHandleDashHeight);
  lv_obj_set_style_radius(dash, LV_RADIUS_CIRCLE, 0);
  lv_obj_set_style_bg_opa(dash, LV_OPA_COVER, 0);
  lv_obj_set_style_border_width(dash, 0, 0);
  lv_obj_set_style_shadow_width(dash, 0, 0);
  lv_obj_clear_flag(dash, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_scrollbar_mode(dash, LV_SCROLLBAR_MODE_OFF);
  lv_obj_center(dash);

  lv_obj_t* value = lv_label_create(panel);
  lv_obj_set_style_text_font(value, popup_layout::font24(), 0);
  lv_obj_set_style_text_color(value, lv_color_hex(ui_theme::text()), 0);
  lv_label_set_text(value, "");
  lv_obj_add_flag(value, LV_OBJ_FLAG_HIDDEN);

  if (wrap_out) *wrap_out = wrap;
  if (slider_out) *slider_out = slider;
  if (handle_out) *handle_out = handle;
  if (dash_out) *dash_out = dash;
  if (value_out) *value_out = value;
  return panel;
}

static lv_obj_t* create_control_icon_button(lv_obj_t* parent, const char* icon_name, lv_obj_t** icon_out) {
  lv_obj_t* btn = lv_button_create(parent);
  lv_obj_set_size(btn, kControlButtonSize, kControlButtonSize);
  lv_obj_set_style_radius(btn, LV_RADIUS_CIRCLE, 0);
  // The fill follows the circle color (style_control_button,
  // update_header_and_power_visuals).
  lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, 0);
  lv_obj_set_style_bg_opa(btn, LV_OPA_TRANSP, LV_STATE_PRESSED);
  lv_obj_set_style_border_width(btn, 0, 0);
  lv_obj_set_style_border_width(btn, 0, LV_STATE_PRESSED);
  lv_obj_set_style_border_opa(btn, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_opa(btn, LV_OPA_TRANSP, LV_STATE_PRESSED);
  lv_obj_set_style_pad_all(btn, 0, 0);
  lv_obj_set_style_anim_time(btn, 0, 0);
  lv_obj_set_style_anim_time(btn, 0, LV_STATE_PRESSED);
  lv_obj_set_style_shadow_width(btn, 0, 0);
  lv_obj_set_style_shadow_width(btn, 0, LV_STATE_PRESSED);
  lv_obj_set_style_shadow_opa(btn, LV_OPA_TRANSP, 0);
  lv_obj_set_style_shadow_opa(btn, LV_OPA_TRANSP, LV_STATE_PRESSED);
  lv_obj_set_style_transform_width(btn, 0, 0);
  lv_obj_set_style_transform_width(btn, 0, LV_STATE_PRESSED);
  lv_obj_set_style_transform_height(btn, 0, 0);
  lv_obj_set_style_transform_height(btn, 0, LV_STATE_PRESSED);
  lv_obj_set_style_translate_y(btn, 0, 0);
  lv_obj_set_style_translate_y(btn, 0, LV_STATE_PRESSED);
  lv_obj_clear_flag(btn, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_add_flag(btn, LV_OBJ_FLAG_PRESS_LOCK);
  lv_obj_set_ext_click_area(btn, kControlButtonTouchPadX);

  lv_obj_t* icon = lv_label_create(btn);
  lv_obj_set_style_text_font(icon, FONT_MDI_ICONS, 0);
  popup_layout::applyIconScale(icon);
  lv_obj_set_style_text_color(icon, lv_color_hex(ui_theme::text()), 0);
  lv_obj_set_style_text_color(icon, lv_color_hex(ui_theme::text()), LV_STATE_PRESSED);
  lv_label_set_text(icon, getMdiChar(icon_name).c_str());
  lv_obj_center(icon);

  if (icon_out) *icon_out = icon;
  return btn;
}

// Resident notches on the accent handles are card-colored cut-outs. The
// brightness notch reads the card color while it is drawn instead.
static void apply_card_cutouts(LightPopupContext* ctx) {
  if (!ctx) return;
  const lv_color_t cutout = popup_surface::card(ctx->card_bg);
  if (ctx->val_dash) lv_obj_set_style_bg_color(ctx->val_dash, cutout, 0);
  if (ctx->temp_handle_dash) lv_obj_set_style_bg_color(ctx->temp_handle_dash, cutout, 0);
}

// The card is the current background of the tile that opened the popup (own
// color or rules tint). Only an opening changes it; state updates keep the
// color of the last opening.
static void apply_card_color(LightPopupContext* ctx, uint32_t bg_color) {
  const uint32_t color = popup_surface::card_or_default(bg_color);
  if (!ctx || !ctx->card || color == ctx->card_bg) return;
  ctx->card_bg = color;
  lv_obj_set_style_bg_color(ctx->card, lv_color_hex(color), 0);
  apply_card_cutouts(ctx);
  // The resident content still carries surfaces derived from the previous
  // card. Hide it until the full apply re-derives them, like a cold opening.
  ctx->body_ready = false;
}

}  // namespace

// While open, the popup follows its tile's current background (a rules tint
// that changes with the entity state); tile_icon_source calls this.
void light_popup_follow_tile_color(uint32_t bg_color) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  LightPopupContext* ctx = g_light_popup_ctx;
  if (!ctx || !ctx->card || lv_obj_has_flag(ctx->card, LV_OBJ_FLAG_HIDDEN)) return;
  const uint32_t color = popup_surface::card_or_default(bg_color);
  if (color == ctx->card_bg) return;
  ctx->card_bg = color;
  lv_obj_set_style_bg_color(ctx->card, lv_color_hex(color), 0);
  apply_card_cutouts(ctx);
  apply_mode_visibility(ctx);
  update_preview(ctx);
}

namespace {

static void apply_init_to_context(LightPopupContext* ctx, const LightPopupInit& init,
                                  bool apply_content = true) {
  if (!ctx) return;
  if (!ctx->entity_id.equalsIgnoreCase(init.entity_id)) {
    ctx->body_ready = false;
    cancel_pending_live_publish(ctx);
    flush_pending_final_publish(ctx);
    ctx->pacer.end_gesture();
  }
  ctx->suppress_events = true;
  if (apply_content) update_popup_language(ctx);
  ctx->entity_id = init.entity_id;
  ctx->switch_drag_dirty = false;
  ctx->available = init.available;
  if (!ctx->available) {
    ctx->user_dragging = false;
    cancel_pending_live_publish(ctx);
    cancel_pending_final_publish(ctx);
    ctx->last_user_action_ms = 0;
    ctx->block_remote_until_ms = 0;
  }
  ctx->supports_color = init.supports_color;
  ctx->supports_brightness = init.supports_brightness || init.supports_color;
  ctx->supports_temperature = init.supports_temperature;
  ctx->is_light = init.is_light;
  ctx->keep_icon_white = init.keep_icon_white;
  ctx->has_tile_ref = init.has_tile_ref;
  ctx->tile_grid = init.tile_grid;
  ctx->tile_index = init.tile_index;
  if (init.has_state) ctx->is_on = init.is_on;

  if (ctx->supports_color) {
    uint16_t h = ctx->hue;
    uint8_t s = ctx->sat;
    if (get_init_hs(init, h, s)) {
      ctx->hue = normalize_hue(static_cast<int>(h));
      ctx->sat = s;
      ctx->use_color_temperature = false;
    }
  } else {
    ctx->hue = 0;
    ctx->sat = 0;
  }

  if (ctx->supports_temperature) {
    ctx->min_color_temp_kelvin = init.min_color_temp_kelvin;
    ctx->max_color_temp_kelvin = init.max_color_temp_kelvin;
    normalize_color_temp_range(ctx->min_color_temp_kelvin, ctx->max_color_temp_kelvin);
    if (init.has_color_temp) {
      ctx->color_temp_kelvin = clamp_color_temp_kelvin_to_range(
          init.color_temp_kelvin, ctx->min_color_temp_kelvin, ctx->max_color_temp_kelvin);
      ctx->use_color_temperature = !init.has_hs && !init.has_color;
    } else {
      ctx->color_temp_kelvin = clamp_color_temp_kelvin_to_range(
        ctx->color_temp_kelvin, ctx->min_color_temp_kelvin, ctx->max_color_temp_kelvin);
    }
  } else {
    ctx->color_temp_kelvin = 4000;
    ctx->min_color_temp_kelvin = 2000;
    ctx->max_color_temp_kelvin = 6535;
    ctx->use_color_temperature = false;
  }
  if (ctx->supports_temperature && !ctx->supports_color) {
    ctx->use_color_temperature = true;
  }

  if (ctx->supports_brightness) {
    if (init.has_brightness) {
      ctx->val = init.brightness_pct;
    } else if (init.has_state && !ctx->is_on) {
      ctx->val = 0;
    }
  } else {
    ctx->val = 0;
  }
  if (ctx->val > 0) ctx->last_brightness = ctx->val;
  if (!ctx->is_on && ctx->supports_brightness) ctx->val = 0;

  if (ctx->title_label) hometiles_title::set(ctx->title_label, init.title.c_str());
  if (ctx->icon_label) {
    String icon_char;
    if (init.icon_name.length() > 0) icon_char = getMdiChar(init.icon_name);
    else if (ctx->is_light) icon_char = getMdiChar("lightbulb");
    else icon_char = getMdiChar("toggle-switch-variant");
    lv_label_set_text(ctx->icon_label, icon_char.c_str());
  }
  if (!apply_content) {
    lv_obj_set_style_text_color(ctx->icon_label, lv_color_hex(shown_icon_rgb(ctx,
        ctx->keep_icon_white && ctx->available ? 0xFFFFFF : get_preview_icon_rgb(ctx))), 0);
    // The reused buttons show this light's circle color in the first frame.
    follow_mode_button_fill(ctx, get_preview_icon_rgb(ctx));
    ctx->suppress_events = false;
    return;
  }
  popup_layout::alignHeader(ctx->card, ctx->title_label, ctx->icon_label);
  if (!ctx->is_light) {
    ctx->mode = LightPopupMode::Brightness;
  } else if (!is_mode_available(ctx, ctx->mode)) {
    if (ctx->use_color_temperature && ctx->supports_temperature) ctx->mode = LightPopupMode::Temperature;
    else if (ctx->supports_color) ctx->mode = LightPopupMode::Color;
    else if (ctx->supports_brightness) ctx->mode = LightPopupMode::Brightness;
    else if (ctx->supports_temperature) ctx->mode = LightPopupMode::Temperature;
  } else if (ctx->use_color_temperature && ctx->mode == LightPopupMode::Color && ctx->supports_temperature) {
    ctx->mode = LightPopupMode::Temperature;
  }

  apply_mode_visibility(ctx);
  update_preview(ctx);
  ctx->body_ready = true;
  ctx->suppress_events = false;
}

static void on_power_button_click(lv_event_t* e) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
  LightPopupContext* ctx = static_cast<LightPopupContext*>(lv_event_get_user_data(e));
  if (!ctx || ctx->suppress_events || !ctx->available) return;
  mark_user_action(ctx);

  if (ctx->is_on) {
    if (ctx->supports_brightness && ctx->val > 0) {
      ctx->last_brightness = ctx->val;
      ctx->val = 0;
    }
    ctx->is_on = false;
  } else {
    ctx->is_on = true;
    if (ctx->supports_brightness && ctx->val == 0) {
      ctx->val = ctx->last_brightness > 0 ? ctx->last_brightness : 100;
    }
  }

  update_preview(ctx);
  commit_popup_state(ctx);
}

static void apply_switch_slider_point(LightPopupContext* ctx, const lv_point_t& point) {
  if (!ctx || !ctx->available || !ctx->val_slider ||
      !is_simple_switch_popup(ctx)) {
    return;
  }

  lv_area_t area;
  lv_obj_get_coords(ctx->val_slider, &area);
  const int center_y = area.y1 + (lv_area_get_height(&area) / 2);
  const bool next_is_on = point.y < center_y;
  if (next_is_on == ctx->is_on) return;

  mark_user_action(ctx);
  ctx->is_on = next_is_on;
  ctx->switch_drag_dirty = true;
  update_preview(ctx);
}

static void on_switch_slider_event(lv_event_t* e) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  LightPopupContext* ctx = static_cast<LightPopupContext*>(lv_event_get_user_data(e));
  if (!ctx || ctx->suppress_events || !ctx->available ||
      !is_simple_switch_popup(ctx)) {
    return;
  }

  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_PRESSED) {
    ctx->user_dragging = true;
    ctx->switch_drag_dirty = false;
    ctx->pacer.begin_gesture();
  } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
    ctx->user_dragging = false;
  } else if (code != LV_EVENT_PRESSING) {
    return;
  }

  lv_indev_t* indev = lv_indev_get_act();
  if (indev) {
    lv_point_t point;
    lv_indev_get_point(indev, &point);
    apply_switch_slider_point(ctx, point);
  }

  if ((code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) && ctx->switch_drag_dirty) {
    commit_popup_state(ctx);
    ctx->switch_drag_dirty = false;
  } else if (code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST) {
    ctx->pacer.end_gesture();
  }
}

static void on_mode_brightness_click(lv_event_t* e) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
  set_mode(static_cast<LightPopupContext*>(lv_event_get_user_data(e)), LightPopupMode::Brightness);
}

static void on_mode_color_click(lv_event_t* e) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
  set_mode(static_cast<LightPopupContext*>(lv_event_get_user_data(e)), LightPopupMode::Color);
}

static void on_mode_temperature_click(lv_event_t* e) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  if (lv_event_get_code(e) != LV_EVENT_CLICKED) return;
  set_mode(static_cast<LightPopupContext*>(lv_event_get_user_data(e)), LightPopupMode::Temperature);
}

static void apply_brightness_point(LightPopupContext* ctx, const lv_point_t& point, bool commit) {
  if (!ctx || !ctx->available || !ctx->val_slider ||
      !ctx->supports_brightness) {
    return;
  }

  lv_area_t area;
  lv_obj_get_coords(ctx->val_slider, &area);
  const uint8_t value = brightness_value_from_point(area, point);
  ctx->brightness_finger_y = static_cast<int16_t>(LV_CLAMP(-1, point.y - area.y1, INT16_MAX));
  const bool next_is_on = value > 0;
  if (value == ctx->val && next_is_on == ctx->is_on) {
    update_brightness_fill(ctx);
    mark_user_action(ctx);
    if (commit) commit_brightness(ctx);
    return;
  }

  const bool was_on = ctx->is_on;
  ctx->val = value;
  ctx->is_on = next_is_on;
  if (value > 0) ctx->last_brightness = value;

  mark_user_action(ctx);
  update_top_value_label(ctx);
  const uint32_t icon_rgb = get_preview_icon_rgb(ctx);
  if (was_on != ctx->is_on) {
    update_brightness_slider_visuals(ctx, icon_rgb, true);
  } else {
    update_brightness_fill(ctx);
  }
  if (was_on != ctx->is_on) {
    update_header_and_power_visuals(ctx, icon_rgb);
  }

  if (commit) {
    commit_brightness(ctx);
  } else {
    hold_bound_tile(ctx, false);
    maybe_live_publish_brightness(ctx);
  }
}

// Diagnostics for the color wheel and the Kelvin/brightness sliders: one line per drag
// when the finger lifts, with the handler time per step and LVGL's frames
// (render time and dirty areas), so a stutter shows where the time goes.
struct DragTiming {
  lv_display_t* display = nullptr;
  uint32_t start_ms = 0, steps = 0, handler_us = 0, handler_max_us = 0;
  uint32_t frame_start_us = 0, frame_areas = 0, frames = 0, render_us = 0, render_max_us = 0;
  // The longest gap between two frames: time the loop spent elsewhere.
  uint32_t areas = 0, areas_max = 0, last_ready_us = 0, gap_max_us = 0;
};
static DragTiming g_drag_timing;

static void drag_render_event(lv_event_t* e) {
  DragTiming& timing = g_drag_timing;
  if (!timing.display) return;
  const lv_event_code_t code = lv_event_get_code(e);
  if (code == LV_EVENT_REFR_START) {
    timing.frame_start_us = micros();
    timing.frame_areas = timing.display->inv_p;
    if (timing.frame_areas && timing.last_ready_us) {
      const uint32_t gap = timing.frame_start_us - timing.last_ready_us;
      if (gap > timing.gap_max_us) timing.gap_max_us = gap;
    }
  } else if (code == LV_EVENT_REFR_READY && timing.frame_areas) {
    const uint32_t elapsed = micros() - timing.frame_start_us;
    ++timing.frames;
    timing.render_us += elapsed;
    if (elapsed > timing.render_max_us) timing.render_max_us = elapsed;
    timing.areas += timing.frame_areas;
    if (timing.frame_areas > timing.areas_max) timing.areas_max = timing.frame_areas;
    timing.frame_areas = 0;
    timing.last_ready_us = micros();
  }
}

static void start_drag_timing(lv_obj_t* obj) {
  DragTiming& timing = g_drag_timing;
  if (timing.display) lv_display_remove_event_cb_with_user_data(timing.display, drag_render_event, &timing);
  timing = {};
  timing.display = obj ? lv_obj_get_display(obj) : nullptr;
  if (!timing.display) return;
  timing.start_ms = millis();
  lv_display_add_event_cb(timing.display, drag_render_event, LV_EVENT_ALL, &timing);
}

static void note_drag_step(uint32_t started_us) {
  DragTiming& timing = g_drag_timing;
  if (!timing.display) return;
  const uint32_t elapsed = micros() - started_us;
  ++timing.steps;
  timing.handler_us += elapsed;
  if (elapsed > timing.handler_max_us) timing.handler_max_us = elapsed;
}

static void finish_drag_timing(const char* what) {
  DragTiming& timing = g_drag_timing;
  if (!timing.display) return;
  lv_display_remove_event_cb_with_user_data(timing.display, drag_render_event, &timing);
  const uint32_t steps = timing.steps ? timing.steps : 1;
  const uint32_t frames = timing.frames ? timing.frames : 1;
  const uint32_t areas10 = timing.areas * 10 / frames;
  Serial.printf("[LightPopup] %s drag: %lums, steps=%lu (avg %luus, max %luus), frames=%lu (avg %luus, max %luus), "
                "areas avg %lu.%lu max %lu, gap max %luus\n",
                what, static_cast<unsigned long>(millis() - timing.start_ms), static_cast<unsigned long>(timing.steps),
                static_cast<unsigned long>(timing.handler_us / steps), static_cast<unsigned long>(timing.handler_max_us),
                static_cast<unsigned long>(timing.frames), static_cast<unsigned long>(timing.render_us / frames),
                static_cast<unsigned long>(timing.render_max_us), static_cast<unsigned long>(areas10 / 10),
                static_cast<unsigned long>(areas10 % 10), static_cast<unsigned long>(timing.areas_max),
                static_cast<unsigned long>(timing.gap_max_us));
  timing = {};
}

// A slider press: remember where it started; live commands wait for a
// drag (kDragThreshold), so a tap sends one command on release.
static void begin_slider_gesture(LightPopupContext* ctx) {
  ctx->user_dragging = true;
  ctx->drag_moved = false;
  ctx->pacer.begin_gesture();
  lv_indev_t* indev = lv_indev_get_act();
  if (indev) lv_indev_get_point(indev, &ctx->press_point);
}

static void note_slider_movement(LightPopupContext* ctx, const lv_point_t& point) {
  if (ctx->drag_moved || !ctx->user_dragging) return;
  const int dx = point.x - ctx->press_point.x;
  const int dy = point.y - ctx->press_point.y;
  if (dx * dx + dy * dy >= kDragThreshold * kDragThreshold) ctx->drag_moved = true;
}

static void on_brightness_track_event(lv_event_t* e) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  LightPopupContext* ctx = static_cast<LightPopupContext*>(lv_event_get_user_data(e));
  if (!ctx || ctx->suppress_events || !ctx->available ||
      !ctx->supports_brightness) {
    return;
  }

  const lv_event_code_t code = lv_event_get_code(e);
  const bool release = code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST;
  if (code == LV_EVENT_PRESSED) {
    begin_slider_gesture(ctx);
    start_drag_timing(ctx->card);
  } else if (release) {
    ctx->user_dragging = false;
  } else if (code != LV_EVENT_PRESSING) {
    return;
  }

  lv_indev_t* indev = lv_indev_get_act();
  if (!indev) {
    if (release) {
      commit_brightness(ctx);
      finish_drag_timing("Brightness");
    }
    return;
  }

  lv_point_t point;
  lv_indev_get_point(indev, &point);
  note_slider_movement(ctx, point);
  const uint32_t step_us = micros();
  apply_brightness_point(ctx, point, release);
  if (!release) {
    note_drag_step(step_us);
  } else {
    finish_drag_timing("Brightness");
  }
}

static void apply_temperature_point(LightPopupContext* ctx, const lv_point_t& point, bool commit) {
  if (!ctx || !ctx->available || !ctx->temp_slider ||
      !ctx->supports_temperature) {
    return;
  }
  const bool was_on = ctx->is_on;
  bool restored_brightness = false;

  lv_area_t area;
  lv_obj_get_coords(ctx->temp_slider, &area);
  const uint16_t next_color_temp_kelvin = temperature_from_point(
      area, point, ctx->min_color_temp_kelvin, ctx->max_color_temp_kelvin);
  const bool value_changed =
      next_color_temp_kelvin != ctx->color_temp_kelvin ||
      !ctx->use_color_temperature || !ctx->is_on;
  if (!value_changed) {
    mark_user_action(ctx);
    if (commit) commit_color_temperature(ctx);
    return;
  }
  ctx->color_temp_kelvin = next_color_temp_kelvin;
  ctx->use_color_temperature = true;
  ctx->is_on = true;
  if (ctx->supports_brightness && ctx->val == 0) {
    ctx->val = ctx->last_brightness > 0 ? ctx->last_brightness : 100;
    restored_brightness = true;
  }
  mark_user_action(ctx);
  update_temperature_handle(ctx);
  const uint32_t icon_rgb = get_preview_icon_rgb(ctx);
  if (was_on != ctx->is_on || restored_brightness) {
    update_top_value_label(ctx);
    update_header_and_power_visuals(ctx, icon_rgb);
  } else {
    update_live_accent_visuals(ctx, icon_rgb);
  }
  if ((was_on != ctx->is_on || restored_brightness) &&
      is_visible_obj(ctx->brightness_panel)) {
    update_brightness_slider_visuals(ctx, icon_rgb, true);
  }
  if (!commit) maybe_live_publish_color_temperature(ctx);
  if (commit) commit_color_temperature(ctx);
}

static void on_temp_track_event(lv_event_t* e) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  LightPopupContext* ctx = static_cast<LightPopupContext*>(lv_event_get_user_data(e));
  if (!ctx || ctx->suppress_events || !ctx->available ||
      !ctx->supports_temperature) {
    return;
  }
  const lv_event_code_t code = lv_event_get_code(e);
  const bool release = code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST;

  if (code == LV_EVENT_PRESSED) {
    begin_slider_gesture(ctx);
    ctx->accent_ms = 0;
    start_drag_timing(ctx->card);
    popup_shell_hold_close_fill(true);
  } else if (release) {
    ctx->user_dragging = false;
    popup_shell_hold_close_fill(false);
  } else if (code != LV_EVENT_PRESSING) {
    return;
  }

  lv_indev_t* indev = lv_indev_get_act();
  if (!indev) {
    if (release) {
      commit_color_temperature(ctx);
      update_live_accent_visuals(ctx, get_preview_icon_rgb(ctx));
      follow_mode_button_fill(ctx, get_preview_icon_rgb(ctx));
      finish_drag_timing("Kelvin");
    }
    return;
  }

  lv_point_t point;
  lv_indev_get_point(indev, &point);
  note_slider_movement(ctx, point);
  const uint32_t step_us = micros();
  apply_temperature_point(ctx, point, release);
  if (!release) {
    note_drag_step(step_us);
  } else {
    update_live_accent_visuals(ctx, get_preview_icon_rgb(ctx));
    follow_mode_button_fill(ctx, get_preview_icon_rgb(ctx));
    finish_drag_timing("Kelvin");
  }
}

static void apply_color_field_point(LightPopupContext* ctx,
                                    lv_obj_t* frame,
                                    const lv_point_t& point,
                                    bool commit) {
  if (!ctx || !ctx->available || !frame || !ctx->supports_color) return;
  const bool was_on = ctx->is_on;
  bool restored_brightness = false;
  lv_area_t area;
  lv_obj_get_coords(frame, &area);

  int x = point.x - area.x1;
  int y = point.y - area.y1;
  if (x < 0) x = 0;
  if (x >= kColorFieldWidth) x = kColorFieldWidth - 1;
  if (y < 0) y = 0;
  if (y >= kColorFieldHeight) y = kColorFieldHeight - 1;

  const float cx = (kColorFieldWidth - 1) * 0.5f;
  const float cy = (kColorFieldHeight - 1) * 0.5f;
  const float radius = (kColorFieldWidth - 2) * 0.5f;
  float dx = x - cx;
  float dy = cy - y;
  float dist = sqrtf((dx * dx) + (dy * dy));
  if (dist > radius && dist > 0.0f) {
    const float scale = radius / dist;
    dx *= scale;
    dy *= scale;
    dist = radius;
  }

  float angle = atan2f(dy, dx) * 180.0f / kPi;
  if (angle < 0.0f) angle += 360.0f;
  const uint16_t next_hue =
      normalize_hue(static_cast<int>(lroundf(angle)));
  const uint8_t next_sat =
      static_cast<uint8_t>(lroundf((dist / radius) * 100.0f));
  const bool value_changed =
      next_hue != ctx->hue || next_sat != ctx->sat ||
      ctx->use_color_temperature || !ctx->is_on;
  if (!value_changed) {
    mark_user_action(ctx);
    if (commit) commit_color(ctx);
    return;
  }
  ctx->hue = next_hue;
  ctx->sat = next_sat;
  ctx->use_color_temperature = false;

  if (ctx->supports_brightness && !ctx->is_on) {
    ctx->is_on = true;
    if (ctx->val == 0) {
      ctx->val = ctx->last_brightness > 0 ? ctx->last_brightness : 100;
      restored_brightness = true;
    }
  }

  mark_user_action(ctx);
  const uint32_t icon_rgb = get_preview_icon_rgb(ctx);
  if (was_on != ctx->is_on || restored_brightness) {
    update_top_value_label(ctx);
    update_header_and_power_visuals(ctx, icon_rgb);
  } else {
    update_live_accent_visuals(ctx, icon_rgb);
  }
  if (is_visible_obj(ctx->color_panel)) {
    update_color_field_cursor(ctx);
  }
  if ((was_on != ctx->is_on || restored_brightness) &&
      is_visible_obj(ctx->brightness_panel)) {
    update_brightness_slider_visuals(ctx, icon_rgb, true);
  }
  if (!commit) maybe_live_publish_color(ctx);
  if (commit) commit_color(ctx);
}

static void on_color_field_event(lv_event_t* e) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  LightPopupContext* ctx = static_cast<LightPopupContext*>(lv_event_get_user_data(e));
  if (!ctx || ctx->suppress_events || !ctx->available ||
      !ctx->color_field_ready) {
    return;
  }
  lv_event_code_t code = lv_event_get_code(e);
  const bool release = code == LV_EVENT_RELEASED || code == LV_EVENT_PRESS_LOST;
  if (code == LV_EVENT_PRESSED) {
    begin_slider_gesture(ctx);
    ctx->accent_ms = 0;
    start_drag_timing(ctx->card);
    popup_shell_hold_close_fill(true);
  } else if (release) {
    ctx->user_dragging = false;
    popup_shell_hold_close_fill(false);
  } else if (code != LV_EVENT_PRESSING) {
    return;
  }

  lv_indev_t* indev = lv_indev_get_act();
  if (!indev) {
    if (release) {
      commit_color(ctx);
      update_live_accent_visuals(ctx, get_preview_icon_rgb(ctx));
      follow_mode_button_fill(ctx, get_preview_icon_rgb(ctx));
      finish_drag_timing("Color");
    }
    return;
  }
  lv_point_t point;
  lv_indev_get_point(indev, &point);
  lv_obj_t* target = static_cast<lv_obj_t*>(lv_event_get_target(e));
  note_slider_movement(ctx, point);
  const uint32_t step_us = micros();
  apply_color_field_point(ctx, target, point, release);
  if (!release) {
    note_drag_step(step_us);
  } else {
    update_live_accent_visuals(ctx, get_preview_icon_rgb(ctx));
    follow_mode_button_fill(ctx, get_preview_icon_rgb(ctx));
    finish_drag_timing("Color");
  }
}

static void on_overlay_delete(lv_event_t* e) {
  if (lv_event_get_code(e) != LV_EVENT_DELETE) return;
  LightPopupContext* ctx = static_cast<LightPopupContext*>(lv_event_get_user_data(e));
  if (!ctx) return;
  cancel_pending_live_publish(ctx);
  flush_pending_final_publish(ctx);
  if (ctx->color_field_buf) {
    heap_caps_free(ctx->color_field_buf);
    ctx->color_field_buf = nullptr;
  }
  if (g_light_popup_ctx == ctx) g_light_popup_ctx = nullptr;
  delete ctx;
}

}  // namespace

lv_color_t light_color_from_temperature_kelvin(uint16_t kelvin) {
  return color_from_temperature_kelvin(kelvin);
}

static void finish_light_popup_open(const LightPopupInit& init) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  if (!g_light_popup_ctx) return;
  apply_init_to_context(g_light_popup_ctx, init);
}

static void prepare_light_popup_open(const LightPopupInit& init) {
  auto* ctx = g_light_popup_ctx;
  // Before the first frame: the reused card takes the opening tile's color.
  apply_card_color(ctx, init.bg_color);
  const bool keep_visible = ctx->body_ready && ctx->entity_id == init.entity_id;
  apply_init_to_context(ctx, init, false);
  if (!defer_popup_body(ctx->card, ctx->title_label, ctx->icon_label,
                        ctx->close_button, init, finish_light_popup_open, keep_visible))
    apply_init_to_context(ctx, init);
}

void show_light_popup(const LightPopupInit& init) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  hide_pin_popup();
  hide_camera_popup();
  if (!init.entity_id.length()) return;
  hide_cover_popup();
  hide_climate_popup();
  hide_sensor_popup();
  hide_weather_popup();
  hide_energy_popup();
  hide_media_popup();
  hide_device_popup();
  hide_vacuum_popup();
  hide_calendar_popup();

  if (g_light_popup_ctx && g_light_popup_ctx->overlay && g_light_popup_ctx->card) {
    prepare_light_popup_open(init);
    lv_obj_clear_flag(g_light_popup_ctx->card, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(g_light_popup_ctx->overlay, LV_OBJ_FLAG_CLICKABLE);

    if (g_light_popup_ctx && g_light_popup_ctx->card) viewNavigationPopupShown(g_light_popup_ctx->card, init.entity_id.c_str());
    show_popup_shell(g_light_popup_ctx->overlay, g_light_popup_ctx->card, g_light_popup_ctx->title_label, g_light_popup_ctx->icon_label, g_light_popup_ctx->close_button);
    return;
  }

  LightPopupContext* ctx = new LightPopupContext();
  g_light_popup_ctx = ctx;
  ctx->card_bg = popup_surface::card_or_default(init.bg_color);

  const auto parts = create_popup_body(on_close_click, ctx, ctx->card_bg);
  ctx->overlay = parts.overlay;
  ctx->card = parts.card;
  ctx->title_label = parts.title;
  ctx->icon_label = parts.icon;
  ctx->close_button = parts.close;
  lv_obj_t* overlay = parts.overlay;
  lv_obj_t* card = parts.card;
  lv_obj_t* title = parts.title;
  lv_obj_t* icon = parts.icon;
  lv_obj_t* close_btn = parts.close;
  hometiles_title::set(parts.title, init.title.c_str());
  if (init.icon_name.length() > 0)
    lv_label_set_text(parts.icon, getMdiChar(init.icon_name).c_str());

  lv_obj_t* value_box = lv_obj_create(card);
  lv_obj_remove_style_all(value_box);
  lv_obj_set_size(value_box, LV_PCT(100), popup_layout::kValueHeight);
  lv_obj_align(
      value_box, LV_ALIGN_TOP_MID, 0,
      popup_layout::kValueY - kContentLiftY);
  lv_obj_set_style_bg_opa(value_box, LV_OPA_TRANSP, 0);
  lv_obj_set_layout(value_box, LV_LAYOUT_FLEX);
  lv_obj_set_flex_flow(value_box, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(value_box, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(value_box, LV_OBJ_FLAG_CLICKABLE);
  lv_obj_clear_flag(value_box, LV_OBJ_FLAG_SCROLLABLE);

  ctx->top_value_label = lv_label_create(value_box);
  ctx->top_value_unit = nullptr;
  ctx->val_value_unit = nullptr;
  ctx->temp_value_unit = nullptr;
  lv_obj_set_width(ctx->top_value_label, LV_PCT(100));
  lv_obj_set_height(ctx->top_value_label, kTopValueHeight);
  lv_obj_set_style_text_align(ctx->top_value_label, LV_TEXT_ALIGN_CENTER, 0);
  lv_obj_set_style_text_font(ctx->top_value_label, popup_layout::font40(), 0);
  lv_obj_set_style_text_color(ctx->top_value_label, lv_color_hex(ui_theme::text()), 0);
  lv_obj_set_style_translate_y(ctx->top_value_label, popup_layout::kLargeValueTextOffsetY, 0);
  lv_obj_set_style_pad_bottom(ctx->top_value_label, kTopValueBottomPad, 0);
  lv_label_set_text(ctx->top_value_label, "");

  ctx->main_panel = lv_obj_create(card);
  lv_obj_set_size(ctx->main_panel, LV_PCT(100), kMainPanelHeight);
  lv_obj_align(
      ctx->main_panel, LV_ALIGN_TOP_MID, 0,
      popup_layout::kBodyY - kContentLiftY);
  lv_obj_set_style_bg_opa(ctx->main_panel, LV_OPA_TRANSP, 0);
  lv_obj_set_style_border_width(ctx->main_panel, 0, 0);
  lv_obj_set_style_pad_all(ctx->main_panel, 0, 0);
  lv_obj_clear_flag(ctx->main_panel, LV_OBJ_FLAG_SCROLLABLE);

  ctx->brightness_panel =
      create_vertical_slider_panel(ctx->main_panel,
                                   &ctx->val_slider,
                                   &ctx->val_fill,
                                   &ctx->val_cap,
                                   &ctx->val_dash,
                                   &ctx->val_switch_icon,
                                   &ctx->val_value,
                                   false);
  lv_obj_add_event_cb(
      ctx->val_slider, on_brightness_slider_draw, LV_EVENT_DRAW_MAIN, ctx);
  ctx->color_panel = create_color_field_panel(ctx->main_panel,
                                              &ctx->color_field_frame,
                                              &ctx->color_field_canvas,
                                              &ctx->color_field_cursor);
  ctx->temperature_panel = create_temperature_panel(ctx->main_panel,
                                                    &ctx->temp_slider_wrap,
                                                    &ctx->temp_slider,
                                                    &ctx->temp_slider_handle,
                                                    &ctx->temp_handle_dash,
                                                    &ctx->temp_value_label);
  apply_card_cutouts(ctx);
  render_color_field(ctx);

  ctx->controls_row = lv_obj_create(card);
  lv_obj_set_height(ctx->controls_row, kControlButtonTouchHeight);
  lv_obj_set_width(ctx->controls_row, LV_SIZE_CONTENT);
  lv_obj_align(ctx->controls_row, LV_ALIGN_BOTTOM_MID, 0, -popup_layout::kNavBottomInset);
  lv_obj_set_style_bg_opa(ctx->controls_row, LV_OPA_TRANSP, 0);
  lv_obj_set_style_radius(ctx->controls_row, 0, 0);
  lv_obj_set_style_border_width(ctx->controls_row, 0, 0);
  lv_obj_set_style_pad_left(ctx->controls_row, kControlsRowPadX, 0);
  lv_obj_set_style_pad_right(ctx->controls_row, kControlsRowPadX, 0);
  lv_obj_set_style_pad_top(ctx->controls_row, 0, 0);
  lv_obj_set_style_pad_bottom(ctx->controls_row, 0, 0);
  lv_obj_set_style_pad_column(ctx->controls_row, kControlsRowGap, 0);
  lv_obj_set_layout(ctx->controls_row, LV_LAYOUT_FLEX);
  lv_obj_set_flex_flow(ctx->controls_row, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(ctx->controls_row, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_clear_flag(ctx->controls_row, LV_OBJ_FLAG_SCROLLABLE);

  ctx->power_button = create_control_icon_button(ctx->controls_row, "power", &ctx->power_button_icon);
  ctx->brightness_button = create_control_icon_button(ctx->controls_row, "brightness-6", &ctx->brightness_button_icon);
  ctx->color_button = create_control_icon_button(ctx->controls_row, "palette", &ctx->color_button_icon);
  ctx->temperature_button =
      create_control_icon_button(ctx->controls_row, "temperature-kelvin", &ctx->temperature_button_icon);

  lv_obj_move_foreground(icon);
  lv_obj_move_foreground(title);
  lv_obj_move_foreground(close_btn);

  apply_init_to_context(ctx, init);

  lv_obj_add_event_cb(ctx->power_button, on_power_button_click, LV_EVENT_CLICKED, ctx);
  lv_obj_add_event_cb(ctx->brightness_button, on_mode_brightness_click, LV_EVENT_CLICKED, ctx);
  lv_obj_add_event_cb(ctx->color_button, on_mode_color_click, LV_EVENT_CLICKED, ctx);
  lv_obj_add_event_cb(ctx->temperature_button, on_mode_temperature_click, LV_EVENT_CLICKED, ctx);
  drag_frames::attach(ctx->val_slider);
  lv_obj_add_event_cb(ctx->val_slider, on_brightness_track_event, LV_EVENT_PRESSED, ctx);
  lv_obj_add_event_cb(ctx->val_slider, on_brightness_track_event, LV_EVENT_PRESSING, ctx);
  lv_obj_add_event_cb(ctx->val_slider, on_brightness_track_event, LV_EVENT_RELEASED, ctx);
  lv_obj_add_event_cb(ctx->val_slider, on_brightness_track_event, LV_EVENT_PRESS_LOST, ctx);
  lv_obj_add_event_cb(ctx->val_slider, on_switch_slider_event, LV_EVENT_PRESSED, ctx);
  lv_obj_add_event_cb(ctx->val_slider, on_switch_slider_event, LV_EVENT_PRESSING, ctx);
  lv_obj_add_event_cb(ctx->val_slider, on_switch_slider_event, LV_EVENT_RELEASED, ctx);
  lv_obj_add_event_cb(ctx->val_slider, on_switch_slider_event, LV_EVENT_PRESS_LOST, ctx);
  drag_frames::attach(ctx->temp_slider);
  lv_obj_add_event_cb(ctx->temp_slider, on_temp_track_event, LV_EVENT_PRESSED, ctx);
  lv_obj_add_event_cb(ctx->temp_slider, on_temp_track_event, LV_EVENT_PRESSING, ctx);
  lv_obj_add_event_cb(ctx->temp_slider, on_temp_track_event, LV_EVENT_RELEASED, ctx);
  lv_obj_add_event_cb(ctx->temp_slider, on_temp_track_event, LV_EVENT_PRESS_LOST, ctx);
  if (ctx->color_field_frame) {
    drag_frames::attach(ctx->color_field_frame);
    lv_obj_add_event_cb(ctx->color_field_frame, on_color_field_event, LV_EVENT_PRESSED, ctx);
    lv_obj_add_event_cb(ctx->color_field_frame, on_color_field_event, LV_EVENT_PRESSING, ctx);
    lv_obj_add_event_cb(ctx->color_field_frame, on_color_field_event, LV_EVENT_RELEASED, ctx);
    lv_obj_add_event_cb(ctx->color_field_frame, on_color_field_event, LV_EVENT_PRESS_LOST, ctx);
  }
  lv_obj_add_event_cb(overlay, on_overlay_click, LV_EVENT_CLICKED, ctx);
  lv_obj_add_event_cb(overlay, on_overlay_delete, LV_EVENT_DELETE, ctx);

  if (g_light_popup_ctx && g_light_popup_ctx->card) viewNavigationPopupShown(g_light_popup_ctx->card, init.entity_id.c_str());
  show_popup_shell(g_light_popup_ctx->overlay, g_light_popup_ctx->card, g_light_popup_ctx->title_label, g_light_popup_ctx->icon_label, g_light_popup_ctx->close_button);
}

// State updates never recolor the card: the popup keeps the background of
// the tile it was opened from, so init.bg_color is ignored here.
void update_light_popup(const LightPopupInit& init) {
  const ui_theme::SurfaceScope popup_scope = popup_surface::scope();
  if (!g_light_popup_ctx || !g_light_popup_ctx->overlay || !g_light_popup_ctx->card) return;
  if (!g_light_popup_ctx->entity_id.length()) return;
  if (!g_light_popup_ctx->entity_id.equalsIgnoreCase(init.entity_id)) return;
  if (lv_obj_has_flag(g_light_popup_ctx->card, LV_OBJ_FLAG_HIDDEN)) return;
  // Several tiles may intentionally reference the same entity. Only the tile
  // that opened the popup may refresh its context; otherwise every duplicate
  // repeats the same work and the last one silently replaces the binding.
  if (g_light_popup_ctx->has_tile_ref && init.has_tile_ref &&
      (g_light_popup_ctx->tile_grid != init.tile_grid ||
       g_light_popup_ctx->tile_index != init.tile_index)) {
    return;
  }
  const bool next_available = init.available;
  if (next_available != g_light_popup_ctx->available) {
    apply_init_to_context(g_light_popup_ctx, init);
    return;
  }
  if (should_block_remote_update(g_light_popup_ctx)) return;
  if (time_window::active(g_light_popup_ctx->block_remote_until_ms, millis(),
                          kRemoteBlockMs)) {
    return;
  }
  if ((millis() - g_light_popup_ctx->last_user_action_ms) < 4000 &&
      !is_remote_update_close(g_light_popup_ctx, init)) {
    return;
  }
  apply_init_to_context(g_light_popup_ctx, init);
}

void preload_light_popup() {
  const ui_theme::SurfaceScope popup_scope = popup_surface::theme_scope();
  if (g_light_popup_ctx && g_light_popup_ctx->overlay && g_light_popup_ctx->card) return;
  LightPopupInit init;
  init.entity_id = "__preload__";
  init.title = "";
  init.icon_name = "lightbulb";
  init.is_light = true;
  init.supports_color = true;
  init.supports_brightness = true;
  init.supports_temperature = true;
  init.has_state = true;
  init.is_on = false;
  show_light_popup(init);
  if (g_light_popup_ctx && g_light_popup_ctx->card && g_light_popup_ctx->overlay) {
    hide_popup_shell(g_light_popup_ctx->card);
    cancel_popup_open(g_light_popup_ctx->card);
    lv_obj_add_flag(g_light_popup_ctx->card, LV_OBJ_FLAG_HIDDEN);
    lv_obj_clear_flag(g_light_popup_ctx->overlay, LV_OBJ_FLAG_CLICKABLE);
  }
}

void hide_light_popup() {
  if (!g_light_popup_ctx || !g_light_popup_ctx->card || !g_light_popup_ctx->overlay) return;
  g_light_popup_ctx->user_dragging = false;
  cancel_pending_live_publish(g_light_popup_ctx);
  flush_pending_final_publish(g_light_popup_ctx);
  hide_popup_shell(g_light_popup_ctx->card);
  cancel_popup_open(g_light_popup_ctx->card);
  lv_obj_add_flag(g_light_popup_ctx->card, LV_OBJ_FLAG_HIDDEN);
  lv_obj_clear_flag(g_light_popup_ctx->overlay, LV_OBJ_FLAG_CLICKABLE);
}

#if defined(DEVICE_S3_LARGE_PANEL)
void light_popup_release_memory() {
  LightPopupContext* ctx = g_light_popup_ctx;
  if (ctx && ctx->card && lv_obj_has_flag(ctx->card, LV_OBJ_FLAG_HIDDEN)) release_color_field(ctx);
}
#endif
