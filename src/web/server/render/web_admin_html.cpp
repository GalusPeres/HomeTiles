#include "src/types/value/value_control.h"
#include "src/web/server/web_admin.h"
#include "src/web/server/web_admin_utils.h"
#include "src/web/server/render/tile_icon_colors_html.h"
#include <WiFi.h>
#include <math.h>
#include <stdlib.h>
#include <nvs.h>
#include <nvs_flash.h>
#include "src/audio/audio_out.h"
#include "src/core/config/config_manager.h"
#include "src/network/bridge/ha_bridge_config.h"
#include "src/network/network_manager.h"
#include "src/network/secure/command_channel.h"
#include "src/network/transport/network_transport.h"
#include "src/network/transport/usb_ethernet_backend.h"
#include "src/web/server/render/web_admin_scripts.h"
#include "src/web/server/render/web_admin_html.h"
#include "src/web/server/auth/web_admin_auth.h"
#include "src/web/server/render/web_admin_styles.h"
#include "src/web/server/assets/web_admin_fonts.h"
#include "src/web/server/handlers/web_admin_tile_helpers.h"
#include "src/tiles/config/tile_config.h"
#include "src/tiles/config/tile_layouts.h"
#include "src/types/types_registry.h"
#include "src/core/diagnostics/crash_log.h"
#include "src/core/firmware/firmware_version.h"
#include "src/core/i18n/i18n.h"
#include "src/devices/device.h"
#include "src/types/calendar/calendar_model.h"
#include "src/types/clock/clock_format.h"
#include "src/types/clock/web_html.h"
#include "src/types/binary_sensor/renderer.h"
#include "src/tiles/icons/mdi_icons.h"
#include "src/tiles/icons/mdi_icon_store.h"
#include "src/tiles/runtime/tile_icon_disc.h"
#include "src/ui/screensaver/screensaver_tile_look.h"
#include "src/ui/screensaver/screensaver_config.h"
#include "src/core/config/swipe_gestures.h"
#include "src/ui/tabs/settings/settings_model.h"
#include "src/ui/tabs/tiles/home_bar.h"
#include "src/audio/speaker.h"
#include "src/ui/timers/voice_timers.h"
#include "src/video/local_camera/local_camera.h"
#include "src/video/local_camera/local_camera_stream_contract.h"
#include <cstring>

namespace {

static String buildTimezoneOptionsHtml(const char* selected_code,
                                       const i18n::LocaleProfile& profile) {
  const char* selected = (selected_code && selected_code[0]) ? selected_code : "berlin";
  String html;
  html.reserve(2048);
  uint8_t current_group = 255;
  for (size_t i = 0; i < i18n::kTimezoneOptionCount; ++i) {
    const i18n::TimezoneOptionInfo& option = i18n::timezone_option(i);
    if (option.group != current_group) {
      if (current_group != 255) html += "</optgroup>";
      current_group = option.group;
      html += "<optgroup label=\"";
      html += profile.timezone_group_labels[current_group];
      html += "\">";
    }
    html += "<option value=\"";
    html += option.code;
    html += "\"";
    if (strcmp(selected, option.code) == 0) html += " selected";
    html += ">";
    html += profile.timezone_labels[i];
    html += "</option>";
  }
  if (current_group != 255) html += "</optgroup>";
  return html;
}

static String buildGlobalTimeFormatOptionsHtml(uint8_t selected_format, const i18n::Strings& tr) {
  selected_format = clock_tile::normalize_time_format(selected_format);
  String html;
  html.reserve(192);
  html += "<option value=\"0\"";
  if (selected_format == clock_tile::TIME_FORMAT_AUTO) html += " selected";
  html += ">";
  html += tr.format_auto_language;
  html += "</option>";
  html += "<option value=\"1\"";
  if (selected_format == clock_tile::TIME_FORMAT_24H) html += " selected";
  html += ">";
  html += tr.format_24_hour;
  html += "</option>";
  html += "<option value=\"2\"";
  if (selected_format == clock_tile::TIME_FORMAT_12H) html += " selected";
  html += ">";
  html += tr.format_12_hour;
  html += "</option>";
  return html;
}

static String buildGlobalDateFormatOptionsHtml(uint8_t selected_format, const i18n::Strings& tr) {
  selected_format = clock_tile::normalize_date_format(selected_format);
  String html;
  html.reserve(224);
  html += "<option value=\"0\"";
  if (selected_format == clock_tile::DATE_FORMAT_AUTO) html += " selected";
  html += ">";
  html += tr.format_auto_language;
  html += "</option>";
  html += "<option value=\"1\"";
  if (selected_format == clock_tile::DATE_FORMAT_DMY) html += " selected";
  html += ">DD.MM.YYYY</option>";
  html += "<option value=\"2\"";
  if (selected_format == clock_tile::DATE_FORMAT_MDY) html += " selected";
  html += ">MM/DD/YYYY</option>";
  html += "<option value=\"3\"";
  if (selected_format == clock_tile::DATE_FORMAT_YMD) html += " selected";
  html += ">YYYY/MM/DD</option>";
  return html;
}

// The first day of the week, the Calendar tile's choices (types/calendar
// web.cpp): Automatic names the language's day, then Monday, Sunday and
// Saturday (tm_wday values; Automatic is calendar_model::kWeekStartAuto).
static String buildWeekStartOptionsHtml(uint8_t selected, const char* language) {
  selected = calendar_model::normalize_week_start(selected);
  const i18n::LocaleProfile& loc = i18n::locale(language);
  String html;
  html.reserve(256);
  auto append = [&](uint8_t value, const char* label) {
    html += "<option value=\"";
    html += String(value);
    html += "\"";
    if (value == selected) html += " selected";
    html += ">";
    appendHtmlEscaped(html, label);
    html += "</option>";
  };
  String automatic = i18n::calendar_label(language, i18n::CalendarLabel::Automatic);
  automatic += " (";
  automatic += loc.weekday_names[loc.first_weekday <= 6 ? loc.first_weekday : 1];
  automatic += ")";
  append(calendar_model::kWeekStartAuto, automatic.c_str());
  append(1, loc.weekday_names[1]);
  append(0, loc.weekday_names[0]);
  append(6, loc.weekday_names[6]);
  return html;
}

}  // namespace

// One image-control slider: translated label, range, current value. The
// number is rendered untranslated; data-unit adds "%" for percent controls.
static void appendLocalCameraImageSlider(String& html, const char* key,
                                         const char* label, int min_value,
                                         int max_value, int value,
                                         const char* unit) {
  html += R"html(
<label class="local-camera-slider" for="local_camera_)html";
  html += key;
  html += R"html("><span>)html";
  appendHtmlEscaped(html, label);
  html += R"html(</span><input type="range" id="local_camera_)html";
  html += key;
  html += R"html(" data-image-key=")html";
  html += key;
  html += R"html(" data-unit=")html";
  html += unit;
  html += R"html(" min=")html";
  html += String(min_value);
  html += R"html(" max=")html";
  html += String(max_value);
  html += R"html(" step="1" value=")html";
  html += String(value);
  html += R"html(" data-saved=")html";
  html += String(value);
  html += R"html(" oninput="localCameraImageInput(this)" onchange="localCameraImageChange(this)"><output id="local_camera_)html";
  html += key;
  html += R"html(_value">)html";
  html += String(value);
  html += unit;
  html += R"html(</output></label>)html";
}

// One Custom stream mode slider (frames per second or JPEG quality), laid
// out like the image sliders; saved through /api/local-camera on release.
static void appendLocalCameraCustomSlider(String& html, const char* key,
                                          const char* label, int min_value,
                                          int max_value, int value) {
  html += R"html(
<label class="local-camera-slider" for="local_camera_custom_)html";
  html += key;
  html += R"html("><span>)html";
  appendHtmlEscaped(html, label);
  html += R"html(</span><input type="range" id="local_camera_custom_)html";
  html += key;
  html += R"html(" data-custom-key=")html";
  html += key;
  html += R"html(" min=")html";
  html += String(min_value);
  html += R"html(" max=")html";
  html += String(max_value);
  html += R"html(" step="1" value=")html";
  html += String(value);
  html += R"html(" data-saved=")html";
  html += String(value);
  html += R"html(" oninput="localCameraCustomInput(this)" onchange="localCameraCustomChange(this)"><output id="local_camera_custom_)html";
  html += key;
  html += R"html(_value">)html";
  html += String(value);
  html += R"html(</output></label>)html";
}

static const char* localCameraStateText(const char* state,
                                        const i18n::Strings& tr) {
  if (!state) return tr.local_camera_status_error;
  if (strcmp(state, "disabled") == 0) return tr.local_camera_status_disabled;
  if (strcmp(state, "probing") == 0) return tr.local_camera_status_probing;
  if (strcmp(state, "ready") == 0) return tr.local_camera_status_ready;
  if (strcmp(state, "not_found") == 0) return tr.local_camera_status_not_found;
  return tr.local_camera_status_error;
}

// Built-in camera opt-in. Rendered only on the exact camera profile; the
// toggle and the live-stream mode save immediately through /api/local-camera
// and are not part of the /mqtt settings form (no name attributes). All state
// texts come from the central translations and travel as data attributes for
// the status line; stream mode names are untranslated technical values.
static void appendLocalCameraSettingsHtml(String& html, const i18n::Strings& tr) {
  if (!local_camera::supported() || !Device::kCapabilities.has_builtin_camera) {
    return;
  }
  const char* state = local_camera::stateName();
  html += R"html(
<div class="settings-section" id="local_camera_section">
<div class="section-title">)html";
  appendHtmlEscaped(html, tr.local_camera_section);
  html += R"html(</div>
<div class="settings-grid">
<div class="settings-full">
<label class="settings-checkbox">
<input type="checkbox" id="local_camera_enabled" onchange="saveLocalCameraEnabled(this.checked)")html";
  if (local_camera::enabled()) html += " checked";
  html += R"html(>
<span>)html";
  appendHtmlEscaped(html, tr.local_camera_enable);
  html += R"html(</span>
</label>
<div class="settings-note">)html";
  appendHtmlEscaped(html, tr.local_camera_note);
  html += R"html(</div>
<div id="local_camera_status" class="settings-note" data-state=")html";
  html += state;
  html += R"html(" data-label=")html";
  appendHtmlEscaped(html, tr.local_camera_status_label);
  html += R"html(" data-state-disabled=")html";
  appendHtmlEscaped(html, tr.local_camera_status_disabled);
  html += R"html(" data-state-probing=")html";
  appendHtmlEscaped(html, tr.local_camera_status_probing);
  html += R"html(" data-state-ready=")html";
  appendHtmlEscaped(html, tr.local_camera_status_ready);
  html += R"html(" data-state-not-found=")html";
  appendHtmlEscaped(html, tr.local_camera_status_not_found);
  html += R"html(" data-state-error=")html";
  appendHtmlEscaped(html, tr.local_camera_status_error);
  html += R"html(">)html";
  appendHtmlEscaped(html, tr.local_camera_status_label);
  html += ": ";
  appendHtmlEscaped(html, localCameraStateText(state, tr));
  html += R"html(</div>
</div>
<div class="local-camera-group" id="local_camera_stream">
<div class="network-settings-heading">)html";
  // Two columns: the live stream (mode, Custom sliders) on the left, the
  // experimental indicator on the right, the collapsed Advanced block below
  // over the full width. Narrow screens stack them (.settings-grid).
  appendHtmlEscaped(html, tr.local_camera_stream_section);
  html += R"html(</div>
<div>
<label for="local_camera_stream_mode">)html";
  appendHtmlEscaped(html, tr.local_camera_stream_mode);
  html += R"html(:</label>
<select id="local_camera_stream_mode" onchange="saveLocalCameraStreamMode(this.value)">)html";
  const uint8_t selected_mode = local_camera::streamMode();
  html += R"html(
<option value="0")html";
  if (selected_mode == local_camera_stream::kModeAuto) html += " selected";
  html += ">";
  appendHtmlEscaped(html, tr.local_camera_stream_mode_auto);
  html += "</option>";
  for (const local_camera_stream::ModeEntry& mode : local_camera_stream::kModes) {
    char label[48];
    if (!local_camera_stream::formatModeLabel(label, sizeof(label), mode,
                                              local_camera::imageWidth(),
                                              local_camera::imageHeight())) {
      continue;
    }
    html += R"html(
<option value=")html";
    html += String(static_cast<unsigned>(mode.id));
    html += "\"";
    if (mode.id == selected_mode) html += " selected";
    html += ">";
    html += label;
    html += "</option>";
  }
  html += R"html(
<option value=")html";
  html += String(static_cast<unsigned>(local_camera_stream::kModeCustom));
  html += "\"";
  if (selected_mode == local_camera_stream::kModeCustom) html += " selected";
  html += ">";
  appendHtmlEscaped(html, tr.local_camera_stream_mode_custom);
  html += R"html(</option>
</select>
</div>
<div class="local-camera-custom" id="local_camera_custom" data-mode=")html";
  // Custom mode: frames per second and JPEG quality, shown only while the
  // Custom mode is selected; the resolution stays the full image.
  html += String(static_cast<unsigned>(local_camera_stream::kModeCustom));
  html += "\"";
  if (selected_mode != local_camera_stream::kModeCustom) html += " hidden";
  html += ">";
  const local_camera_stream::CustomMode custom = local_camera::customMode();
  appendLocalCameraCustomSlider(html, "fps", tr.local_camera_custom_fps,
                                local_camera_stream::kCustomMinFps,
                                local_camera_stream::kCustomMaxFps, custom.fps);
  appendLocalCameraCustomSlider(html, "quality", tr.local_camera_custom_quality,
                                local_camera_stream::kCustomMinQuality,
                                local_camera_stream::kMaxQuality, custom.quality);
  html += R"html(
</div>
</div>
<div class="local-camera-group local-camera-indicator" id="local_camera_indicator">
<div class="network-settings-heading">)html";
  // Indicator style (experimental): the line checkbox switches the whole
  // indicator, the pill checkbox only applies while the line is shown.
  appendHtmlEscaped(html, tr.local_camera_indicator_section);
  html += R"html(</div>
<label class="settings-checkbox">
<input type="checkbox" id="local_camera_indicator_line" onchange="saveLocalCameraIndicator()")html";
  const local_camera::IndicatorStyle indicator = local_camera::indicatorStyle();
  if (indicator != local_camera::IndicatorStyle::None) html += " checked";
  html += R"html(>
<span>)html";
  appendHtmlEscaped(html, tr.local_camera_indicator_line);
  html += R"html(</span>
</label>
<label class="settings-checkbox">
<input type="checkbox" id="local_camera_indicator_pill" onchange="saveLocalCameraIndicator()")html";
  if (indicator != local_camera::IndicatorStyle::Line) html += " checked";
  if (indicator == local_camera::IndicatorStyle::None) html += " disabled";
  html += R"html(>
<span>)html";
  appendHtmlEscaped(html, tr.local_camera_indicator_pill);
  html += R"html(</span>
</label>
<div class="settings-note">)html";
  appendHtmlEscaped(html, tr.local_camera_indicator_note);
  html += R"html(</div>
</div>
<details class="settings-full local-camera-advanced" id="local_camera_advanced">
<summary class="network-settings-heading">)html";
  // Fine-tuning controls, collapsed by default: rotation and mirror (left),
  // red/blue swap (right), the image controls below. Every control keeps
  // saving immediately through /api/local-camera.
  appendHtmlEscaped(html, tr.local_camera_advanced);
  html += R"html(</summary>
<div class="settings-grid">
<div class="local-camera-group" id="local_camera_orientation">
<div>
<label for="local_camera_rotation">)html";
  // One rotation for every layout (an upright one adds its quarter turn).
  appendHtmlEscaped(html, tr.local_camera_rotation);
  html += R"html(:</label>
<select id="local_camera_rotation" onchange="saveLocalCameraRotation(this.value)">)html";
  const uint8_t rotation = local_camera::rotation();
  for (uint8_t turns = 0; turns <= local_camera_contract::kRotationMax; ++turns) {
    html += R"html(
<option value=")html";
    html += String(static_cast<unsigned>(turns));
    html += "\"";
    if (turns == rotation) html += " selected";
    html += ">";
    // Clockwise degrees: untranslated numbers.
    html += String(static_cast<unsigned>(turns) * 90u);
    html += "\xC2\xB0</option>";
  }
  html += R"html(
</select>
</div>
<label class="settings-checkbox">
<input type="checkbox" id="local_camera_mirror" onchange="saveLocalCameraMirror(this.checked)")html";
  if (local_camera::mirror()) html += " checked";
  html += R"html(>
<span>)html";
  appendHtmlEscaped(html, tr.local_camera_mirror);
  html += R"html(</span>
</label>
</div>
<div class="local-camera-group" id="local_camera_color">
<label class="settings-checkbox">
<input type="checkbox" id="local_camera_rb_swap" onchange="saveLocalCameraRbSwap(this.checked)")html";
  if (local_camera::redBlueSwap()) html += " checked";
  html += R"html(>
<span>)html";
  appendHtmlEscaped(html, tr.local_camera_rb_swap);
  html += R"html(</span>
</label>
<div class="settings-note">)html";
  appendHtmlEscaped(html, tr.local_camera_rb_swap_note);
  html += R"html(</div>
</div>
<div class="settings-full local-camera-image" id="local_camera_image">
<div class="network-settings-heading">)html";
  appendHtmlEscaped(html, tr.local_camera_image_section);
  html += R"html(</div>)html";
  // Live controls: saved through /api/local-camera while dragging (debounced)
  // and on release; the camera applies them with the next frame.
  const local_camera_contract::ImageSettings image = local_camera::imageSettings();
  using local_camera_contract::kImageAdjustMax;
  using local_camera_contract::kImageAdjustMin;
  appendLocalCameraImageSlider(html, "brightness", tr.local_camera_brightness,
                               kImageAdjustMin, kImageAdjustMax, image.brightness, "");
  appendLocalCameraImageSlider(html, "contrast", tr.local_camera_contrast,
                               kImageAdjustMin, kImageAdjustMax, image.contrast, "");
  appendLocalCameraImageSlider(html, "saturation", tr.local_camera_saturation,
                               local_camera_contract::kSaturationMin,
                               local_camera_contract::kSaturationMax, image.saturation, "%");
  appendLocalCameraImageSlider(html, "red", tr.local_camera_red,
                               kImageAdjustMin, kImageAdjustMax, image.red, "%");
  appendLocalCameraImageSlider(html, "blue", tr.local_camera_blue,
                               kImageAdjustMin, kImageAdjustMax, image.blue, "%");
  appendLocalCameraImageSlider(html, "gain", tr.local_camera_gain,
                               local_camera_contract::kGainLimitMin,
                               local_camera_contract::kGainLimitMax, image.gain, "%");
  html += R"html(
<div class="settings-actions local-camera-image-actions">
<button type="button" class="btn btn-secondary" id="local_camera_image_reset" onclick="resetLocalCameraImage()">)html";
  appendHtmlEscaped(html, tr.local_camera_image_reset);
  html += R"html(</button>
</div>
</div>
</div>
</details>
</div>
</div>
)html";
}

// A square or upright screen (the shown layout's): its preview keeps its
// size and the Settings slot stands beside it (admin.css .compact-grid).
static bool previewSlotsBeside() {
  return grid_layout::screen_w() <= grid_layout::screen_h();
}

// Helper function to generate tile tab HTML (unified for all folders)
static void appendTileTabHTML(
    String& html,
    uint16_t folder_id,
    const FolderEntry& folder,
    const TileGridConfig& grid,
    const std::function<String(const String&, uint8_t)>& formatSensorValue,
    const String& navigateOptionsHtml,
    bool screensaver_mode = false
) {
  const auto& tr = i18n::strings(configManager.getConfig().language);
  String tab_id = screensaver_mode ? String("screensaver")
                                   : String("folder") + String(folder_id);

  html += R"html(
<!-- Tile Folder -->
<div id="tab-tiles-)html";
  html += tab_id;
  html += R"html(" class="tab-content tile-tab" data-tab-id=")html";
  html += tab_id;
  html += R"html(" data-folder-id=")html";
  html += String(folder_id);
  html += R"html(" data-folder-parent=")html";
  html += String(folder.parent_id);
  html += R"html(" data-folder-name=")html";
  appendHtmlEscaped(html, folder.name);
  html += R"html(" data-folder-icon=")html";
  appendHtmlEscaped(html, folder.icon_name);
  if (screensaver_mode) html += R"html(" data-screensaver-grid="1)html";
  html += R"html(">
<div class="tile-editor">
<div class="tile-editor-main">
)html";
  html += R"html(<div class="tile-grid-scroll">
<!-- Grid Preview -->
<div class="tile-grid)html";
  if (screensaver_mode) {
    html += " screensaver-tile-grid\" data-ss-theme=\"";
    html += String(screensaverConfig.get().theme);
  } else if (configManager.getConfig().tile_borders) {
    html += " tiles-bordered";
  }
  // The head shows with a bar layout (the layout window shows it too).
  if (!screensaver_mode && grid_layout::head_bar()) html += " head-bar-grid";
  html += R"html(" id=")html";
  html += tab_id;
  html += R"html(Grid">
)html";
  if (!screensaver_mode) {
    // The head bar's head over the grid's top margin (home_bar.cpp): the
    // page's circle and name, the time, and in a folder the way back under
    // the name.
    // Hidden without a bar layout; the layout window shows it.
    const bool home = folder_id == 0;  // the root folder (TileConfig)
    // Home and its pages: the dots under the name (home_bar.cpp).
    const int page = tile_layouts::page_number(folder_id);
    const String icon = home ? normalizeMdiIconName(String(home_bar::home_icon()))
                             : normalizeMdiIconName(folder.icon_name[0] ? String(folder.icon_name) : String("folder"));
    char time_text[8];
    home_bar::format_time(time_text, sizeof(time_text));
    const uint8_t time_format = clock_tile::resolve_time_format(
        clock_tile::TIME_FORMAT_AUTO, configManager.getConfig().global_time_format,
        configManager.getConfig().language);
    uint16_t pages[tile_layouts::kMaxPages];
    const size_t page_count = tile_layouts::pages(pages);
    // The dots under the name from two pages on, like the panel's head
    // (home_bar.cpp create_nav; admin.css .has-dots).
    const bool dots = page >= 0 && page_count > 0;
    html += "<div class=\"head-bar-preview";
    // Home's own title and icon follow the head bar tab (display-borders.js).
    if (home) html += " home-head";
    if (dots) html += " has-dots\" style=\"--head-dots-n:" + String(page_count + 1);
    html += "\" aria-hidden=\"true\"><span class=\"head-disc\"><i class=\"mdi mdi-";
    appendHtmlEscaped(html, icon);
    html += "\"></i></span><span class=\"head-title\">";
    appendHtmlEscaped(html, home ? String(home_bar::home_title(tr.home)) : !folder.name[0] ? String(tr.home) : String(folder.name));
    html += "</span>";
    if (dots) {
      html += "<span class=\"head-dots\">";
      for (int i = 0; i <= static_cast<int>(page_count); ++i) html += i == page ? "<i class=\"on\"></i>" : "<i></i>";
      html += "</span>";
    }
    // A folder's way back under its name, the pill with its parent's name
    // (home_bar.cpp create_back_pill). Every folder carries it: admin.css
    // shows it only without the dots, so a page that leaves Home's fields
    // has it at once (page-fields.js).
    if (!home) {
      const FolderEntry* parent = folder.parent_id ? tileConfig.getFolder(folder.parent_id) : nullptr;
      html += "<span class=\"head-back\"><i class=\"mdi mdi-chevron-left\"></i><b>";
      appendHtmlEscaped(html, parent && parent->name[0] ? String(parent->name) : String(home_bar::home_title(tr.home)));
      html += "</b></span>";
    }
    // Without the time (Global tab "Kopfleiste") its place stays empty.
    html += configManager.getConfig().head_clock ? "<span class=\"head-time\" data-hour12=\""
                                                 : "<span class=\"head-time is-off\" data-hour12=\"";
    html += time_format == clock_tile::TIME_FORMAT_12H ? "1" : "0";
    html += "\">";
    // Fixed-width digits like the panel's head (tabular_digits, .tnum).
    for (const char* c = time_text; *c; ++c) {
      if (*c >= '0' && *c <= '9') {
        html += "<span class=\"tnum\">";
        html += *c;
        html += "</span>";
      } else {
        html += *c;
      }
    }
    // No button on any level (user 2026-12-07: the gear went into the
    // panel's status card, status_menu.h; 2026-12-08: a folder has no X, its
    // way back is on the left). The hidden gear keeps the time at the
    // screen's right (admin.css).
    html += "</span><span class=\"head-button head-gear is-off\"><i class=\"mdi mdi-cog\"></i></span></div>\n";
  }

  if (screensaver_mode) {
    html += R"html(            <div class="screensaver-grid-image-frame">
<img id="screensaverPreviewImage" class="screensaver-grid-image" alt="" draggable="false" hidden>
</div>
<div id="screensaverClock" class="screensaver-grid-clock">
<div id="screensaverClockTime">--:--</div>
<div id="screensaverClockDate">--.--.----</div>
<span class="screensaver-clock-resize-handle" title="Resize"></span>
</div>
)html";
  }

  // Generate tiles
  for (size_t i = 0; i < TILES_PER_GRID; ++i) {
    const Tile& tile = grid.tiles[i];
    String cssClass = "tile";
    String tileStyle = "";
    const TileTypeDescriptor* type_desc = get_tile_type_descriptor(tile.type);
    const char* type_css = type_desc ? type_desc->css_class : nullptr;
    // The page's grid: the active layout's (an upright one has more rows);
    // the screensaver's stored grid until the page loads its shown one.
    const float place_cols = screensaver_mode ? GRID_COLS : tilePlaceCols();
    const float place_rows = screensaver_mode ? GRID_ROWS : tilePlaceRows();
    float col = (tile.col < place_cols) ? tile.col : 0;
    float row = (tile.row < place_rows) ? tile.row : 0;
    float span_w = (tile.span_w < 0.5f) ? 1 : tile.span_w;
    float span_h = (tile.span_h < 0.5f) ? 1 : tile.span_h;
    clamp_media_tile_layout(tile.type, col, row, span_w, span_h, place_cols, place_rows);
    if (screensaver_mode && GRID_ROWS > 1 && row < GRID_ROWS - 2) {
      row = GRID_ROWS - 2;
    }
    if (span_w > place_cols - col) span_w = place_cols - col;
    if (span_h > place_rows - row) span_h = place_rows - row;

    if (!tileBorderEnabled(tile)) cssClass += " tile-border-hidden";
    if (type_css && type_css[0]) {
      cssClass += " ";
      cssClass += type_css;
    } else if (tile.type == TILE_EMPTY) {
      cssClass += " empty";
    }

    // A tile with an icon takes its color from the icon (tileTypeKeepsOwnColor):
    // it starts on the theme's card like a tile without an own color.
    // A screensaver tile's own card color (Background Custom,
    // screensaver_tile_look.h) replaces the theme's card.
    const bool own_card = screensaver_mode && screensaver_tile_look::has_card_color(tile);
    const uint32_t card_color = own_card ? screensaver_tile_look::card_rgb(tile) : 0;
    if (tile.type != TILE_EMPTY && !own_card &&
        (tileBgColorFollowsDefault(tile.bg_color) || !tileTypeKeepsOwnColor(tile.type)) &&
        tile_type_follows_default_tile_color(tile.type)) {
      // Tiles without their own color follow the global default tile color
      // through one CSS variable, so the preview repaints them live.
      if (screensaver_mode) {
        tileStyle = "background:color-mix(in srgb,var(--tile-card) ";
        tileStyle += String(screensaver_tile_look::fill_opacity(
                                screensaverConfig.get().tile_opacity, tile) * 100.0f / 255.0f, 2);
        tileStyle += "%,transparent)";
      } else {
        tileStyle = "background:var(--tile-card)";
      }
    } else if (tile.type != TILE_EMPTY) {
      uint32_t bg_color = own_card ? card_color
                          : tileBgColorIsSet(tile) ? tileBgColorRgb(tile)
                                                   : (type_desc ? type_desc->default_bg_color : 0);
      if (bg_color == 0 && !own_card) bg_color = 0x353535;
      char colorHex[10];
      if (screensaver_mode) {
        // The global fill opacity scaled by the tile's own Opacity.
        snprintf(colorHex, sizeof(colorHex), "#%06X%02X",
                 (unsigned int)bg_color,
                 static_cast<unsigned int>(screensaver_tile_look::fill_opacity(
                     screensaverConfig.get().tile_opacity, tile)));
      } else {
        snprintf(colorHex, sizeof(colorHex), "#%06X", (unsigned int)bg_color);
      }
      tileStyle = "background:";
      tileStyle += colorHex;
    }

    tileStyle += ";grid-column:";
    tileStyle += String(static_cast<unsigned>(col + 1));
    tileStyle += " / span ";
    tileStyle += String(static_cast<unsigned>(span_w));
    tileStyle += ";grid-row:";
    tileStyle += String(static_cast<unsigned>(row + 1));
    tileStyle += " / span ";
    tileStyle += String(static_cast<unsigned>(span_h));
    tileStyle += ";";
    if (screensaver_mode && tile.type == TILE_EMPTY &&
        row < (GRID_ROWS > 1 ? GRID_ROWS - 2 : 0)) {
      tileStyle += "display:none;";
    }
    // A fully transparent screensaver card casts no shadow
    // (apply_slot_tile_shadows).
    if (screensaver_mode && tile.type != TILE_EMPTY &&
        (screensaver_tile_look::fill_opacity(screensaverConfig.get().tile_opacity, tile) == 0 ||
         !tile.ss_fill)) {
      cssClass += " screensaver-bg-clear";
    }
    // Per-tile screensaver look (image_screensaver.cpp apply_slot_look).
    if (screensaver_mode && tile.type != TILE_EMPTY) {
      if (!tile.ss_fill) {
        cssClass += " ss-no-fill tile-border-hidden";
        tileStyle += "background:transparent;";
      }
      if (!tile.ss_show_icon) cssClass += " ss-icon-hidden";
      if (screensaver_tile_look::has_text_color(tile)) {
        cssClass += " ss-text-colored";
        tileStyle += "--ss-text-color:";
        tileStyle += screensaver_tile_look::format_color(tile.ss_text_color);
        tileStyle += ";";
      }
    }

    // No place in the active layout (tile_layouts.h): not shown, no room
    // taken; the layout window places it.
    if (!screensaver_mode && tile.layout_hidden) {
      cssClass += " tile-unplaced";
      tileStyle += "display:none;";
    }
    if (tile_geometry::fraction_bits(col, row, span_w, span_h)) {
      cssClass += " fractional-tile";
      tileStyle += ";--tile-col:" + String(col) + ";--tile-row:" + String(row) +
                   ";--tile-w:" + String(span_w) + ";--tile-h:" + String(span_h) +
                   ";grid-column:auto;grid-row:auto";
    }
    if (tile_geometry::compact(tile.type, span_w, span_h) &&
        (tile.type == TILE_BINARY_SENSOR || span_h == 0.5f || tile.sensor_display_mode == 0)) {
      cssClass += " sensor-compact";
      if (span_h == 0.5f) cssClass += " sensor-half";
    }
    if (tile_geometry::compact_clock(tile.type, span_w, span_h)) {
      cssClass += " clock-compact";
    } else if (tile.type == TILE_CLOCK &&
               (tile.title.length() || normalizeMdiIconName(tile.icon_name).length())) {
      // A title or icon moves the clock down (clock/renderer.cpp).
      cssClass += " clock-has-header";
    }
    if (tile_geometry::compact_icon_title(tile.type, span_w, span_h)) {
      cssClass += " sensor-compact sensor-half compact-title-only";
    }
    if (tile_geometry::compact_switch(tile.type, span_w, span_h) ||
        tile_geometry::compact_cover(tile.type, span_w, span_h) ||
        tile_geometry::compact_device_control(tile.type, span_w, span_h) ||
        tile_geometry::compact_calendar(tile.type, span_w, span_h) ||
        tile_geometry::compact_climate(tile.type, span_w, span_h) ||
        tile_geometry::compact_editable(tile.type, span_w, span_h)) {
      cssClass += " sensor-compact sensor-half";
    }
    html += "<div class=\"";
    html += cssClass;
    html += "\" data-index=\"";
    html += String(i);
    html += "\" data-col=\"";
    html += String(col);
    html += "\" data-row=\"";
    html += String(row);
    html += "\" data-span-w=\"";
    html += String(span_w);
    html += "\" data-span-h=\"";
    html += String(span_h);
    html += "\" data-type=\"";
    html += String(static_cast<unsigned>(tile.type));
    // Every circle shows in its icon's color (user 2026-10-11: no circle
    // options); the stored per-tile disc fields are no longer drawn.
    html += "\" data-icon-disc=\"0\" data-icon-glow=\"1";

    // A PIN-protected Folder or Settings tile shows a lock in its icon
    // (navigate renderer, previewTileLocked in the browser).
    const bool tile_locked =
        (tile.type == TILE_SETTINGS && configManager.getConfig().settings_pin_enabled) ||
        (tile.type == TILE_FOLDER && tileConfig.isFolderPinEnabled(getNavigateTargetId(tile)));
    if (tile.type == TILE_FOLDER) {
      html += "\" data-navigate-target=\"";
      html += String(getNavigateTargetId(tile));
      html += "\" data-folder-pin-enabled=\"";
      html += tile_locked ? "1" : "0";
    }
    html += "\" draggable=\"true\" id=\"";
    html += tab_id;
    html += "-tile-";
    html += String(i);
    html += "\" style=\"";
    html += tileStyle;
    // The grid is the primary control of the editor, so every tile is a real
    // button: reachable with Tab, activated by Enter/Space (see enableTileKeys
    // in admin.js) and announced with its title or its localized type name.
    html += "\" role=\"button\" tabindex=\"0\" aria-label=\"";
    appendHtmlEscaped(html, tile.title.length()
                                ? tile.title
                                : String(get_tile_type_localized_label(tile.type)));
    html += "\" onclick=\"selectTile(parseInt(this.dataset.index), '";
    html += tab_id;
    html += "')\" ondblclick=\"openPreviewNavigation(this, '";
    html += tab_id;
    html += "')\">";

    const char* preview_kind = get_tile_type_preview_kind(tile.type);
    const bool binary_sensor_preview =
        preview_kind && strcmp(preview_kind, "binary_sensor") == 0;
    BinarySensorState binary_sensor_state;
    if (binary_sensor_preview && tile.sensor_entity.length()) {
      const String payload =
          haBridgeConfig.findSensorInitialValue(tile.sensor_entity);
      binary_sensor_state = parse_binary_sensor_payload(payload.c_str());
    }

    if (tile.type != TILE_EMPTY) {
      // Icon (optional) - normalize icon name (lowercase, trim, remove mdi: prefix)
      String iconName = tile.icon_name;
      iconName.toLowerCase();
      iconName.trim();
      if (iconName.startsWith("mdi:")) iconName.remove(0, 4);
      else if (iconName.startsWith("mdi-")) iconName.remove(0, 4);

      if (binary_sensor_preview) {
        iconName = binary_sensor_resolve_icon(tile, binary_sensor_state);
      }
      // Scene tiles without an icon use their scene entity's icon, as on the device.
      if (tile.type == TILE_SCENE && !iconName.length() &&
          !isMdiIconDisabled(tile.icon_name) && sceneTarget(tile).length()) {
        const String scene_entity = haBridgeConfig.findSceneEntity(sceneTarget(tile));
        if (scene_entity.length()) {
          iconName = normalizeMdiIconName(haBridgeConfig.findEntityIcon(scene_entity));
        }
      }

      // Without an own icon a protected tile shows the lock as its icon.
      const bool lock_is_icon = tile_locked && !iconName.length();
      if (lock_is_icon) iconName = "lock";
      bool hasIcon = iconName.length() > 0;

      if (hasIcon) {
        html += "<i class=\"mdi mdi-";
        appendHtmlEscaped(html, iconName);
        html += " tile-icon";
        if (binary_sensor_preview &&
            tile_icon_disc::icon_color_tints(binary_sensor_visual_color(binary_sensor_state))) {
          html += " tile-icon-tinted";
        }
        html += "\"";
        if (binary_sensor_preview) {
          char color_hex[8];
          snprintf(color_hex, sizeof(color_hex), "#%06X",
                   static_cast<unsigned>(
                       binary_sensor_visual_color(binary_sensor_state)));
          html += " style=\"color:";
          html += color_hex;
          html += "\"";
        }
        html += ">";
        if (tile_locked && !lock_is_icon) {
          html += "<span class=\"tile-icon-lock mdi mdi-lock\" aria-hidden=\"true\"></span>";
        }
        html += "</i>";
      }

      // Show a title only when one is configured.
      if (tile.title.length()) {
        html += "<div class=\"tile-title\" id=\"";
        html += tab_id;
        html += "-tile-";
        html += String(i);
        html += "-title\">";
        appendTileTitleHtml(html, tile.title);
        html += "</div>";
      }
    }

    // Weather and media tiles get their state from the preview script
    // (applyWeatherPreview, applyMediaPreview) once the values arrive.
    if (preview_kind && strcmp(preview_kind, "sensor") == 0) {
      html += "<div class=\"tile-value\" id=\"";
      html += tab_id;
      html += "-tile-";
      html += String(i);
      html += "-value\">";

      String sensorValue = "--";
      if (tile.sensor_entity.length()) {
        sensorValue = haBridgeConfig.findSensorInitialValue(tile.sensor_entity);
        sensorValue = formatSensorValue(sensorValue, tile.sensor_decimals);
        if (sensorValue.length() == 0) {
          sensorValue = "--";
        }
      }
      appendHtmlEscaped(html, sensorValue);

      if (tile.sensor_unit.length()) {
        html += "<span class=\"tile-unit\">";
        appendHtmlEscaped(html, tile.sensor_unit);
        html += "</span>";
      }
      html += "</div>";
    }
    if (tileTypeIsEditableValue(tile.type)) {
      html += "<div class=\"tile-value tile-editable-value sensor-value-size-";
      html += tile.sensor_value_font == 1 ? "20" : tile.sensor_value_font == 2 ? "24" :
              tile.sensor_value_font == 3 ? "32" : tile.sensor_value_font == 4 ? "40" : "default";
      html += "\">";
      // The unit a step smaller after the number, as the panel shows it.
      const EditableValue editable = parse_editable_value(haBridgeConfig.findEditableValue(tile.sensor_entity));
      appendHtmlEscaped(html, editable_display_number(editable));
      const String editable_unit = editable_display_unit(editable);
      if (editable_unit.length()) {
        html += "<span class=\"tile-unit\">";
        appendHtmlEscaped(html, editable_unit);
        html += "</span>";
      }
      html += "</div>";
    }
    if (binary_sensor_preview) {
      html += "<div class=\"tile-value tile-binary-sensor-value";
      if (tile.sensor_value_font >= 1 && tile.sensor_value_font <= 4) {
        html += " sensor-value-size-";
        html += tile.sensor_value_font == 1 ? "20" : tile.sensor_value_font == 2 ? "24" : tile.sensor_value_font == 3 ? "32" : "40";
      }
      html += "\" id=\"";
      html += tab_id;
      html += "-tile-";
      html += String(i);
      html += "-value\">";
      String state_text = "--";
      if (binary_sensor_state.valid) {
        const String state_name = binary_sensor_state.available
                                      ? String(binary_sensor_state_name(
                                            binary_sensor_state.value))
                                      : String("unavailable");
        state_text = i18n::binary_sensor_state_label(
            configManager.getConfig().language, state_name,
            String(binary_sensor_state.device_class));
      }
      appendHtmlEscaped(html, state_text);
      html += "</div>";
    }

    if (preview_kind && strcmp(preview_kind, "clock") == 0) {
      uint8_t flags = tile.sensor_decimals;
      if (flags == 0xFF) flags = 1;
      flags &= 0x03;
      if (flags == 0) flags = 1;
      // Each line in its stored size with the LVGL line height
      // (getClockPreviewTextStyle in the browser).
      auto append_line = [&html](const char* css_class, uint8_t size, const char* placeholder) {
        char attributes[200];
        snprintf(attributes, sizeof(attributes),
                 "<div class=\"%s\" data-clock-font=\"%u\" style=\"font-size:var(--fs%u);"
                 "line-height:var(--lh%u);top:var(--ldy%u, 0px)\">",
                 css_class, static_cast<unsigned>(size), static_cast<unsigned>(size),
                 static_cast<unsigned>(size), static_cast<unsigned>(size));
        html += attributes;
        html += placeholder;
        html += "</div>";
      };
      if (flags & 1) {
        append_line("tile-clock-time", clock_tile::normalize_font_size(tile.key_code, 40), "--:--");
      }
      if (flags & 2) {
        append_line("tile-clock-date", clock_tile::normalize_date_font_size(tile.key_modifier, 20),
                    "--.--.----");
      }
    }

    html += "</div>";
  }

  html += R"html(
</div>
</div>
)html";
  if (!screensaver_mode && folder_id == 0) {
    const DeviceConfig& cfg = configManager.getConfig();
    const SettingsTileSnapshot& snapshot = cfg.settings_tile_snapshot;
    bool settings_in_grid = false;
    for (size_t i = 0; i < TILES_PER_GRID; ++i) {
      if (grid.tiles[i].type == TILE_SETTINGS) {
        settings_in_grid = true;
        break;
      }
    }
    // The root grid and the parking slot are two views of one tile. Never
    // render the Settings tile in both places, even if a stale runtime cache
    // briefly disagrees with the persisted visibility flag.
    const bool hidden = cfg.settings_tile_hidden && !settings_in_grid;
    const String hidden_title =
        snapshot.valid && snapshot.title[0]
            ? String(snapshot.title)
            : String(tr.tile_type_settings);
    String hidden_icon =
        snapshot.valid && snapshot.icon_name[0]
            ? String(snapshot.icon_name)
            : String("cog");
    hidden_icon.toLowerCase();
    hidden_icon.trim();
    if (hidden_icon.startsWith("mdi:")) hidden_icon.remove(0, 4);
    else if (hidden_icon.startsWith("mdi-")) hidden_icon.remove(0, 4);
    const uint32_t hidden_color =
        snapshot.valid && !tileBgColorFollowsDefault(snapshot.bg_color)
            ? (snapshot.bg_color & TILE_BG_COLOR_RGB_MASK)
            : tileDefaultBgColor();
    char hidden_color_hex[8];
    snprintf(hidden_color_hex, sizeof(hidden_color_hex), "#%06X",
             static_cast<unsigned>(hidden_color));
    // The head bar layouts (user 2026-10-13, build/design-mockups/pages/
    // felder-*.png): Home's five page fields and its Settings field are
    // cells of its grid beside or under the screen, the tiles' size, one
    // word over the page fields. page-fields.js moves these into the grid
    // and places them; the holder keeps the page places (/api/pages).
    const bool page_fields = grid_layout::head_bar();
    if (page_fields) {
      uint16_t pages[tile_layouts::kMaxPages];
      const size_t count = tile_layouts::page_slots(pages);
      html += "<div id=\"pageSlots\" class=\"page-fields\" data-pages=\"";
      for (size_t i = 0; i < count; ++i) {
        if (i) html += ",";
        html += String(pages[i]);
      }
      html += "\"><div class=\"page-fields-label\">";
      appendHtmlEscaped(html, tr.pages_title);
      html += "</div>";
      for (size_t i = 0; i < tile_layouts::kMaxPages; ++i) {
        html += "<div class=\"page-field\" data-slot=\"" + String(i) + "\"></div>";
      }
    } else {
      html += "<div class=\"settings-hidden-parking\">";
    }
    html += "<div id=\"settingsHiddenSlot\" class=\"tile-grid settings-hidden-slot";
    if (configManager.getConfig().tile_borders) html += " tiles-bordered";
    if (hidden) html += " has-tile";
    html += "\"";
    if (page_fields) html += " data-in-grid=\"1\"";
    html += "><div id=\"settingsHiddenTile\" class=\"tile settings-hidden-tile ";
    html += hidden ? "navigate" : "empty";
    html += "\"";
    html += hidden ? " draggable=\"true\"" : " draggable=\"false\"";
    html += " data-hidden=\"" + String(hidden ? "1" : "0") + "\"";
    html += " data-title=\"";
    appendHtmlEscaped(html, hidden_title);
    html += "\" data-icon=\"";
    appendHtmlEscaped(html, hidden_icon);
    html += "\" data-bg-color=\"" + String(snapshot.valid ? snapshot.bg_color : 0) + "\"";
    html += " data-col=\"" + String(snapshot.valid ? snapshot.col : 0) + "\"";
    html += " data-row=\"" + String(snapshot.valid ? snapshot.row : 0) + "\"";
    html += " data-span-w=\"" +
            String(snapshot.valid && snapshot.span_w ? snapshot.span_w : 1) +
            "\" data-span-h=\"" +
            String(snapshot.valid && snapshot.span_h ? snapshot.span_h : 1) +
            "\" style=\"background:" +
            String(hidden ? hidden_color_hex : "transparent") + "\"";
    if (hidden) {
      // A parked Settings tile shows the lock of the Settings PIN too
      // (previewTileLocked in the browser); without an icon the lock is it.
      const bool hidden_locked = cfg.settings_pin_enabled;
      if (hidden_locked && !hidden_icon.length()) hidden_icon = "lock";
      html += "><i class=\"mdi mdi-";
      appendHtmlEscaped(html, hidden_icon);
      html += " tile-icon\">";
      if (hidden_locked && hidden_icon != "lock") {
        html += "<span class=\"tile-icon-lock mdi mdi-lock\" aria-hidden=\"true\"></span>";
      }
      html += "</i><div class=\"tile-title\">";
      appendTileTitleHtml(html, hidden_title);
      html += "</div>";
    } else {
      html += "><i class=\"mdi mdi-tray-arrow-down tile-icon\"></i>";
    }
    html += "</div></div>";
    // The classic layout: beside the slot its drop hint while it is empty,
    // and the tile editing hint the other grids show in their footer.
    if (!page_fields) {
      html += "<div class=\"settings-parking-texts\"><div id=\"settingsHiddenHint\" class=\"settings-hidden-hint";
      if (hidden) html += " is-hidden";
      html += "\">";
      appendHtmlEscaped(html, tr.settings_tile_parking);
      html += "</div><p class=\"hint\">";
      html += tr.admin_tile_hint;
      html += "</p></div>";
    }
    html += "</div>";
  } else if (!screensaver_mode) {
    // A folder shows Delete Folder where Home keeps its Settings parking
    // slot: beside the grid on four-column devices, below it on the others.
    // No editing hint there (user 2026-10-12: the long text annoyed).
    html += "<div class=\"settings-hidden-parking folder-side\"><div class=\"settings-parking-texts\">";
    html += "<button type=\"button\" class=\"btn btn-danger btn-delete-folder\" onclick=\"deleteFolder('";
    html += tab_id;
    html += "')\">";
    html += tr.admin_delete_folder_tab;
    html += "</button></div></div>";
  }
  // The global tile settings moved into the settings panel (its "Global"
  // tab); no page has a footer under the grid (user 2026-10-12: the
  // screensaver's hint stood under an upright preview).
  String global_panel;
  if (!screensaver_mode) {
    // Global display settings in the Tile Settings style: two compact
    // columns, checkboxes like Glow, fields with a small label above them
    // like Column/Row, and the Color field with its reset button.
    const DeviceConfig& display = configManager.getConfig();
    // Tile color, circles and radius are fixed (user 2026-10-11): only the
    // frame lines, the layout and the design stay global.
    const String borders_id = tab_id + "_global_tile_borders";
    const String theme_id = tab_id + "_global_theme";
    global_panel += "<section class=\"global-settings-panel\"><h3>";
    appendHtmlEscaped(global_panel, tr.panel_tab_global);
    global_panel += "</h3><div class=\"global-settings-grid\"><label class=\"inline-checkbox\">"
            "<input class=\"normal-tile-border-toggle\" id=\"" +
            borders_id + "\" type=\"checkbox\" onchange=\"saveNormalTileBorders(this.checked)\"";
    if (display.tile_borders) global_panel += " checked";
    global_panel += "> ";
    appendHtmlEscaped(global_panel, tr.screensaver_tile_border);
    global_panel += "</label>";

    // The layout (grid_layout.h): a field like the tile color, its pen opens
    // the layout window (tiles/layout-window.js).
    {
      const grid_layout::Shown& shown = grid_layout::shown();
      const char* name = grid_layout::active() == grid_layout::Layout::kBar        ? tr.layout_bar
                         : grid_layout::active() == grid_layout::Layout::kPortrait ? tr.layout_portrait
                                                                                   : tr.layout_classic;
      global_panel += "<div class=\"global-settings-field\"><label>";
      appendHtmlEscaped(global_panel, tr.layout_label);
      global_panel += "</label><button type=\"button\" class=\"layout-choice\" onclick=\"openLayoutWindow()\" title=\"";
      appendHtmlEscaped(global_panel, tr.layout_change);
      global_panel += "\"><span class=\"layout-current\">";
      appendHtmlEscaped(global_panel, name);
      global_panel += " · " + String(shown.cols) + " × " + String(shown.rows);
      global_panel += "</span><i class=\"mdi mdi-pencil-outline\"></i></button></div>";
    }
    // The theme (ui_theme.h): the panel switches while running. A segmented
    // choice like Tile | Global (user 2026-10-11): Dark, Light, Automatic
    // (theme_schedule.h: light by day).
    global_panel += "<div class=\"global-settings-field\"><label>";
    appendHtmlEscaped(global_panel, tr.theme_label);
    global_panel += "</label><div class=\"icon-color-segmented choice-row global-theme\" id=\"" + theme_id +
                    "\" role=\"group\">";
    for (uint8_t theme = 0; theme < 3; ++theme) {
      global_panel += "<button type=\"button\" data-theme=\"" + String(theme) + "\" onclick=\"saveTheme('" +
                      String(theme) + "')\"";
      if (display.theme == theme) global_panel += " class=\"active\"";
      global_panel += ">";
      appendHtmlEscaped(global_panel, theme == 2 ? tr.theme_auto : theme ? tr.theme_light : tr.theme_dark);
      global_panel += "</button>";
    }
    global_panel += "</div></div>";
    // The gesture menu (swipe_gestures.h, user 2026-10-11): one action per
    // edge, each action once (tiles/gestures.js swaps on a second use).
    {
      uint8_t actions[swipe_gestures::kEdgeCount];
      swipe_gestures::actions(display, actions);
      const char* edge_labels[swipe_gestures::kEdgeCount] = {tr.edge_left, tr.edge_right, tr.edge_top, tr.edge_bottom};
      const char* action_labels[swipe_gestures::kActionCount] = {tr.icon_disc_off, tr.tile_type_settings, tr.home,
                                                                tr.tile_type_back, tr.panel_tab_screensaver};
      // Top, bottom, left, right: the usual order of a phone's gestures.
      const uint8_t order[swipe_gestures::kEdgeCount] = {2, 3, 0, 1};
      // In the same grid, so every label and field lines up (user
      // 2026-10-11).
      // Its caption like the tile settings' (Farbe, Erweitert; user
      // 2026-10-13).
      global_panel += "<div class=\"gesture-settings\"><div class=\"tile-settings-group\">";
      appendHtmlEscaped(global_panel, tr.swipe_gestures_heading);
      global_panel += "</div>";
      for (const uint8_t edge : order) {
        const String id = tab_id + "_gesture_" + String(edge);
        global_panel += "<div class=\"global-settings-field\"><label for=\"" + id + "\">";
        appendHtmlEscaped(global_panel, edge_labels[edge]);
        global_panel += "</label><select class=\"gesture-edge\" id=\"" + id + "\" data-edge=\"" + String(edge) +
                        "\" data-action=\"" + String(actions[edge]) + "\" onchange=\"saveGestureEdge(this)\">";
        for (uint8_t action = 0; action < swipe_gestures::kActionCount; ++action) {
          global_panel += "<option value=\"" + String(action) + "\"";
          if (actions[edge] == action) global_panel += " selected";
          global_panel += ">";
          appendHtmlEscaped(global_panel, action_labels[action]);
          global_panel += "</option>";
        }
        global_panel += "</select></div>";
      }
      global_panel += "</div>";
    }
    global_panel += "</div></section>\n";
  }
  // The head bar's own tab (user 2026-10-13, mockup build/design-mockups/
  // pages/kopf-tab.png): Home's title and icon like a tile's (Auto: "Home"
  // in the panel's language and the house), then the gear (the Settings
  // tile's own option, kept in step by its class), the time and the pages'
  // overview on the dots, one under the other. The classic layout has no
  // head, so no tab.
  String head_panel;
  if (!screensaver_mode && grid_layout::head_bar()) {
    const DeviceConfig& display = configManager.getConfig();
    const String head_id = tab_id + "_head";
    head_panel += "<section class=\"global-settings-panel\"><h3>";
    appendHtmlEscaped(head_panel, tr.head_bar_heading);
    // Title and Icon as in a tile's head (tiles/tile-head.js): its Auto puts
    // data-auto-title in, the icon list's Automatic is data-auto-icon.
    head_panel += "</h3><div class=\"tile-head-row\"><div><div class=\"tile-title-label\"><label for=\"" + head_id +
                  "_tile_title\">";
    appendHtmlEscaped(head_panel, tr.head_bar_home_title);
    head_panel += "</label><button type=\"button\" class=\"tile-title-auto\" id=\"" + head_id +
                  "_tile_title_auto\" data-auto-title=\"";
    appendHtmlEscaped(head_panel, tr.home);
    head_panel += "\" aria-pressed=\"false\" title=\"";
    appendHtmlEscaped(head_panel, tr.head_bar_home_auto_hint);
    head_panel += "\">";
    appendHtmlEscaped(head_panel, tr.tile_title_auto);
    head_panel += "</button></div><textarea rows=\"1\" maxlength=\"31\" class=\"tile-title-input home-head-title\" "
                  "spellcheck=\"false\" id=\"" + head_id + "_tile_title\" placeholder=\"";
    appendHtmlEscaped(head_panel, tr.home);
    head_panel += "\">";
    appendHtmlEscaped(head_panel, home_bar::home_title(tr.home));
    head_panel += "</textarea></div><div><label for=\"" + head_id + "_tile_icon_picker\">";
    appendHtmlEscaped(head_panel, tr.tile_group_icon);
    head_panel += "</label><input type=\"hidden\" class=\"home-head-icon\" id=\"" + head_id +
                  "_tile_icon\" data-tile-icon data-auto-icon=\"home\" value=\"";
    appendHtmlEscaped(head_panel, display.head_icon);
    head_panel += "\"><button type=\"button\" class=\"tile-icon-picker\" id=\"" + head_id +
                  "_tile_icon_picker\" aria-haspopup=\"listbox\"></button></div></div>";
    const auto head_toggle = [&](const char* name, const char* onchange, bool on, const char* label) {
      head_panel += "<label class=\"folder-pin-toggle\"><input type=\"checkbox\" class=\"";
      head_panel += name;
      head_panel += "\" id=\"" + tab_id + "_" + name + "\" onchange=\"";
      head_panel += onchange;
      head_panel += "\"";
      if (on) head_panel += " checked";
      head_panel += "><span>";
      appendHtmlEscaped(head_panel, label);
      head_panel += "</span></label>";
    };
    head_panel += "<div class=\"head-bar-toggles\">";
    head_toggle("head-bar-clock", "saveHeadSwitch('clock', this.checked)", display.head_clock, tr.head_bar_clock);
    head_toggle("head-bar-overview", "saveHeadSwitch('overview', this.checked)", display.head_overview,
                tr.head_bar_overview);
    // What goes on, in the head (head_stack.h); the camera's green dot is
    // switched on the camera's own page.
    head_toggle("head-bar-messages", "saveHeadSwitch('messages', this.checked)", display.head_messages,
                tr.head_bar_messages);
    if (voice_timers::supported()) {
      head_toggle("head-bar-timers", "saveHeadSwitch('timers', this.checked)", display.head_timers,
                  tr.head_bar_timers);
    }
#if !defined(DEVICE_LAYOUT_480X480)
    if (speaker::micCapability()) {
      head_toggle("head-bar-mic-dot", "saveHeadSwitch('mic-dot', this.checked)", display.head_mic_dot,
                  tr.head_bar_mic_dot);
    }
#endif
    head_panel += "</div></section>\n";
  }
  html += R"html(</div>

<!-- Settings Panel -->
<div class="tile-settings" id=")html";
  html += tab_id;
  html += R"html(Settings" data-pane="global">
)html";
  // Tabs on top of the panel: the selected tile's settings, or the global
  // tile settings; the screensaver page has Tile | Slideshow | Global (user
  // 2026-10-11). Selecting a tile shows its settings again
  // (tiles/settings-pane.js).
  html += "<div class=\"icon-color-segmented choice-row panel-tabs\" role=\"tablist\">";
  html += "<button type=\"button\" data-pane=\"tile\" onclick=\"showSettingsPane('" + tab_id + "','tile')\">";
  appendHtmlEscaped(html, tr.panel_tab_tile);
  if (head_panel.length()) {
    html += "</button><button type=\"button\" data-pane=\"head\" onclick=\"showSettingsPane('" + tab_id + "','head')\">";
    appendHtmlEscaped(html, tr.head_bar_heading);
  }
  html += "</button><button type=\"button\" data-pane=\"global\" onclick=\"showSettingsPane('" + tab_id + "','global')\">";
  appendHtmlEscaped(html, screensaver_mode ? tr.admin_slideshow : tr.panel_tab_global);
  if (screensaver_mode) {
    html += "</button><button type=\"button\" data-pane=\"options\" onclick=\"showSettingsPane('" + tab_id + "','options')\">";
    appendHtmlEscaped(html, tr.panel_tab_global);
  }
  html += "</button></div><p class=\"hint panel-tile-hint\">";
  html += tr.admin_tile_hint;
  html += "</p>";
  if (head_panel.length()) {
    html += "<div class=\"panel-head\">";
    html += head_panel;
    html += "</div>";
  }
  if (!screensaver_mode) {
    html += "<div class=\"panel-global\">";
    html += global_panel;
    html += "</div>";
  }
  if (screensaver_mode) {
    const ScreensaverConfigData& saver = screensaverConfig.get();
    html += "<div class=\"panel-options\"><section class=\"global-settings-panel\"><h3>";
    appendHtmlEscaped(html, tr.panel_tab_global);
    html += "</h3><div class=\"global-settings-grid\"><label class=\"inline-checkbox\">"
            "<input id=\"screensaverTileBorder\" type=\"checkbox\"> ";
    appendHtmlEscaped(html, tr.screensaver_tile_border);
    html += "</label><label class=\"inline-checkbox\"><input id=\"screensaverTileShadow\" type=\"checkbox\"> ";
    appendHtmlEscaped(html, tr.screensaver_tile_shadow);
    html += "</label><div class=\"global-settings-field screensaver-opacity-field\"><label for=\"screensaverTileOpacity\">";
    appendHtmlEscaped(html, tr.screensaver_background_opacity);
    html += "</label><span class=\"screensaver-opacity-control\"><input id=\"screensaverTileOpacity\" type=\"range\" "
            "min=\"0\" max=\"255\" step=\"1\" value=\"";
    html += String(saver.tile_opacity);
    html += "\"><output id=\"screensaverTileOpacityValue\" class=\"global-tile-opacity-value\">";
    html += String((saver.tile_opacity * 100 + 127) / 255);
    html += " %</output></span></div><div class=\"global-settings-field\"><label>";
    appendHtmlEscaped(html, tr.theme_label);
    html += "</label><div class=\"icon-color-segmented choice-row screensaver-theme\" id=\"screensaverTheme\" "
            "role=\"group\">";
    // Dark, Light, Automatic (the panel's design), like the panel's field.
    for (uint8_t theme = 0; theme < 3; ++theme) {
      html += "<button type=\"button\" data-theme=\"" + String(theme) + "\"";
      if (saver.theme == theme) html += " class=\"active\"";
      html += ">";
      appendHtmlEscaped(html, theme == 2 ? tr.theme_auto : theme ? tr.theme_light : tr.theme_dark);
      html += "</button>";
    }
    html += "</div></div></div></section></div>\n";
    // Every pane's heading is its tab's name (user 2026-10-13).
    html += R"html(            <div id="screensaverBackgroundSettings" class="screensaver-background-settings">
<div class="tile-settings-head"><h3 style="margin-top:0;">)html";
    appendHtmlEscaped(html, tr.admin_slideshow);
    html += R"html(</h3></div>
<div class="tile-settings-body">
<div class="screensaver-fixed-type"><label for="screensaverPictureSource">)html";
    html += tr.admin_type;
    html += R"html(</label><select id="screensaverPictureSource"><option value="sd">)html";
    appendHtmlEscaped(html, tr.screensaver_source_sd);
    html += R"html(</option><option value="ha">)html";
    appendHtmlEscaped(html, tr.screensaver_source_ha);
    html += R"html(</option></select></div>
<label class="inline-checkbox"><input id="screensaverUseWallpapers" type="checkbox"> )html";
    html += tr.screensaver_use_wallpapers;
    html += R"html(</label>
<div id="screensaverHaPicture" class="hidden">
<div class="screensaver-fixed-type">)html";
    // A Home Assistant image or camera; the Bridge sends its picture.
    appendEntityPickerField(html, "screensaver", "picture_entity", tr.screensaver_picture_entity, "images");
    html += R"html(</div>
<div class="screensaver-fixed-type"><label for="screensaverPictureFit">)html";
    appendHtmlEscaped(html, tr.screensaver_picture_fit);
    html += R"html(</label><select id="screensaverPictureFit"><option value="fill">)html";
    appendHtmlEscaped(html, tr.screensaver_fit_fill);
    html += R"html(</option><option value="fit">)html";
    appendHtmlEscaped(html, tr.screensaver_fit_contain);
    html += R"html(</option><option value="original">)html";
    appendHtmlEscaped(html, tr.screensaver_fit_original);
    html += R"html(</option></select></div>
<div id="screensaverPictureEveryRow" class="screensaver-fixed-type hidden"><label for="screensaverPictureEvery">)html";
    // A camera's interval; image entities send each new picture at once.
    appendHtmlEscaped(html, tr.screensaver_picture_every);
    html += R"html(</label><input id="screensaverPictureEvery" type="number" min="3" max="60" step="1" value="10"></div>
<p class="hint">)html";
    appendHtmlEscaped(html, tr.screensaver_picture_hint);
    html += R"html(</p>
</div>
<div id="screensaverSdPicture">
<label class="inline-checkbox"><input id="screensaverShuffle" type="checkbox"> )html";
    html += tr.screensaver_shuffle;
    html += R"html(</label>
<div class="screensaver-wallpaper-heading">)html";
    html += tr.screensaver_wallpapers_heading;
    html += R"html(</div>
<div class="screensaver-storage-hint">)html";
    html += tr.screensaver_storage_hint;
    html += R"html(</div>
<div id="screensaverWallpaperList" class="screensaver-wallpaper-list"></div>
<div id="screensaverWallpaperControls" class="screensaver-wallpaper-controls">
<label>)html";
    html += tr.screensaver_duration_seconds;
    html += R"html(</label><input id="screensaverWallpaperDuration" type="number" min="3" max="3600" value="15">
<label>)html";
    html += tr.screensaver_zoom;
    html += R"html(</label><input id="screensaverWallpaperZoom" type="range" min="1000" max="3000" step="25" value="1000">
<div class="screensaver-focus-grid">
<label>)html";
    html += tr.screensaver_focus_x;
    html += R"html(<input id="screensaverFocusX" type="range" min="0" max="1000" value="500"></label>
<label>)html";
    html += tr.screensaver_focus_y;
    html += R"html(<input id="screensaverFocusY" type="range" min="0" max="1000" value="500"></label>
</div>
</div>
</div>
</div>
</div>
<div id="screensaverClockSettings" class="screensaver-background-settings screensaver-clock-settings hidden">
<div class="tile-settings-head"><h3 style="margin-top:0;">)html";
    html += tr.screensaver_clock_heading;
    html += R"html(</h3></div>
<div class="tile-settings-body">
<div class="screensaver-fixed-type"><label>)html";
    html += tr.admin_type;
    html += R"html(</label><input value=")html";
    html += tr.tile_type_clock;
    html += R"html(" disabled></div>
<div class="clock-toggle-row">
<label class="inline-checkbox"><input id="screensaverShowTime" type="checkbox"> )html";
    html += tr.show_time;
    html += R"html(</label>
<label class="inline-checkbox"><input id="screensaverShowDate" type="checkbox"> )html";
    html += tr.show_date;
    html += R"html(</label>
<label class="inline-checkbox"><input id="screensaverShowWeekday" type="checkbox"> )html";
    html += tr.screensaver_show_weekday;
    html += R"html(</label>
<label class="inline-checkbox"><input id="screensaverClockShadow" type="checkbox"> )html";
    html += tr.screensaver_clock_shadow;
    html += R"html(</label>
</div>
<div class="screensaver-clock-fill">
<div class="screensaver-tile-look-text">
<label class="inline-checkbox"><input id="screensaverClockFill" type="checkbox"> )html";
    appendHtmlEscaped(html, tr.screensaver_tile_fill);
    html += R"html(</label>
<input type="color" id="screensaverClockFillColor" value="#000000">
</div>
<label class="screensaver-tile-look-opacity"><span>)html";
    appendHtmlEscaped(html, tr.screensaver_tile_look_opacity);
    html += R"html(</span><input type="range" id="screensaverClockFillOpacity" min="0" max="255" step="1" value="128"><output id="screensaverClockFillOpacityValue">50 %</output></label>
</div>
<div class="screensaver-two-fields">
<label>)html";
    html += tr.time_font_size;
    html += R"html(<select id="screensaverTimeFont"><option>20</option><option>24</option><option>28</option><option>32</option><option>40</option><option selected>48</option><option>56</option><option>64</option><option>72</option><option>80</option><option>96</option></select></label>
<label>)html";
    html += tr.date_font_size;
    html += R"html(<select id="screensaverDateFont"><option>20</option><option>24</option><option selected>28</option><option>32</option><option>40</option><option>48</option><option>56</option><option>64</option><option>72</option></select></label>
<label>)html";
    html += tr.screensaver_time_alignment;
    html += R"html(<select id="screensaverTimeAlignment"><option value="0">)html";
    html += tr.alignment_left;
    html += R"html(</option><option value="1" selected>)html";
    html += tr.alignment_center;
    html += R"html(</option><option value="2">)html";
    html += tr.alignment_right;
    html += R"html(</option></select></label>
<label>)html";
    html += tr.screensaver_date_alignment;
    html += R"html(<select id="screensaverDateAlignment"><option value="0">)html";
    html += tr.alignment_left;
    html += R"html(</option><option value="1" selected>)html";
    html += tr.alignment_center;
    html += R"html(</option><option value="2">)html";
    html += tr.alignment_right;
    html += R"html(</option></select></label>
<label>)html";
    html += tr.time_format_label;
    html += R"html(<select id="screensaverTimeFormat"><option value="0">)html";
    html += tr.format_auto_localization;
    html += R"html(</option><option value="1">24 h</option><option value="2">12 h</option></select></label>
<label>)html";
    html += tr.date_format_label;
    html += R"html(<select id="screensaverDateFormat">)html";
    // The clock tile's formats (21/08/2026, 21.08., 21 August, ...).
    append_clock_date_format_options(html, configManager.getConfig().language);
    html += R"html(</select></label>
</div>
</div>
</div>
)html";
  }
  html += R"html(
<!-- Tile Settings (Visible only when tile selected) -->
<div class="tile-specific-settings hidden">
<div class="tile-settings-head">
<div class="tile-head-top"><h3>)html";
  appendHtmlEscaped(html, tr.panel_tab_tile);
  html += R"html(</h3>
<select id=")html";
  html += tab_id;
  html += R"html(_tile_type" aria-label=")html";
  appendHtmlEscaped(html, tr.admin_type);
  html += R"html(" onchange="updateTileType(')html";
  html += tab_id;
  html += R"html(')">
)html";
  if (screensaver_mode) {
    html += "<option value=\"0\">";
    html += tr.tile_type_empty;
    html += "</option><option value=\"1\">";
    html += tr.tile_type_sensor;
    html += "</option><option value=\"20\">";
    html += i18n::binary_sensor_label(
        configManager.getConfig().language, 0);
    html += "</option><option value=\"21\">";
    html += i18n::locale(configManager.getConfig().language).editable_labels[0];
    html += "</option><option value=\"22\">";
    html += i18n::locale(configManager.getConfig().language).editable_labels[1];
    html += "</option><option value=\"23\">";
    html += i18n::locale(configManager.getConfig().language).editable_labels[2];
    html += "</option><option value=\"14\">";
    html += tr.tile_type_energy;
    html += "</option><option value=\"2\">";
    html += tr.tile_type_scene;
    html += "</option><option value=\"5\">";
    html += tr.tile_type_switch;
    html += "</option><option value=\"15\">";
    html += tr.tile_type_media;
    html += "</option>";
  } else {
    append_tile_type_select_options(html);
  }
  html += R"html(
</select></div>)html";
  // The entity of the shown type right under Type (placeTileEntityField in
  // tiles/entity-picker.js), then title and icon side by side. The head
  // stays while the body scrolls. The icon picker (tiles/tile-head.js) keeps
  // the icon name in the hidden input: empty = the entity's icon, "none" =
  // no icon.
  html += R"html(
<div class="tile-entity-slot" id=")html";
  html += tab_id;
  html += R"html(_tile_entity_slot"></div>
<div class="tile-head-row"><div><div class="tile-title-label"><label for=")html";
  html += tab_id;
  html += R"html(_tile_title">)html";
  appendHtmlEscaped(html, tr.admin_title);
  // Auto: the title is the entity's name from Home Assistant (tile-head.js).
  html += R"html(</label><button type="button" class="tile-title-auto" id=")html";
  html += tab_id;
  html += R"html(_tile_title_auto" aria-pressed="false" title=")html";
  appendHtmlEscaped(html, tr.tile_title_auto_hint);
  html += R"html(">)html";
  appendHtmlEscaped(html, tr.tile_title_auto);
  html += R"html(</button></div><textarea rows="1" class="tile-title-input" spellcheck="false" id=")html";
  html += tab_id;
  html += R"html(_tile_title" placeholder=")html";
  appendHtmlEscaped(html, tr.admin_tile_title_placeholder);
  html += R"html("></textarea></div><div><label for=")html";
  html += tab_id;
  html += R"html(_tile_icon_picker">)html";
  appendHtmlEscaped(html, tr.tile_group_icon);
  html += R"html(</label><input type="hidden" id=")html";
  html += tab_id;
  html += R"html(_tile_icon" data-tile-icon><button type="button" class="tile-icon-picker" id=")html";
  html += tab_id;
  html += R"html(_tile_icon_picker" aria-haspopup="listbox"></button></div></div>
)html";
  // Places for type options that belong elsewhere (data-tile-place,
  // type-selection.js placeTileTypeParts): under Title and Icon, at the top
  // of the settings and in Color.
  html += R"html(<div class="tile-place-slot" id=")html";
  html += tab_id;
  html += R"html(_tile_head_slot"></div>
</div>
<div class="tile-settings-body">
<div class="tile-place-slot" id=")html";
  html += tab_id;
  html += R"html(_tile_top_slot"></div>

<div class="tile-settings-group">)html";
  // Two sections (user 2026-10-11): Color (icon color, tile color, Fill),
  // then Advanced (the type's options); "Icon" and "Tile" apart did not fit.
  appendHtmlEscaped(html, tr.tile_group_color);
  html += R"html(</div>
<div class="tile-place-slot" id=")html";
  html += tab_id;
  html += R"html(_tile_color_slot"></div>
)html";
  // Screensaver tiles group their color in Icon, Background and Text; page
  // tiles keep the one Color section.
  auto append_look_head = [&](const char* suffix, const char* text) {
    if (!screensaver_mode) return;
    html += R"html(<div class="tile-look-head" id=")html";
    html += tab_id;
    html += suffix;
    html += R"html(">)html";
    appendHtmlEscaped(html, text);
    html += "</div>\n";
  };
  append_look_head("_tile_look_icon_head", tr.tile_group_icon);
  append_tile_icon_color_fixed_html(html, tab_id);
  html += R"html(            <div class="tile-icon-disc-fields" id=")html";
  html += tab_id;
  html += R"html(_tile_icon_disc_fields">
)html";
  // Weather only: filled, colored weather icons or the white outlines.
  if (!screensaver_mode) {
    html += R"html(              <label class="inline-checkbox hidden" id=")html";
    html += tab_id;
    html += R"html(_weather_colored_icons_row"><input type="checkbox" id=")html";
    html += tab_id;
    html += R"html(_weather_colored_icons" checked> )html";
    appendHtmlEscaped(html, tr.weather_colored_icons);
    html += R"html(</label>
)html";
  }
  html += R"html(            </div>

)html";
  if (screensaver_mode) {
    html += R"html(<label class="inline-checkbox screensaver-tile-look-icon"><input type="checkbox" id=")html";
    html += tab_id;
    html += R"html(_tile_ss_icon" checked> )html";
    appendHtmlEscaped(html, tr.screensaver_tile_show_icon);
    html += R"html(</label>
)html";
  }
  append_look_head("_tile_look_bg_head", tr.tile_look_group_background);
  html += R"html(<div class="tile-color-label-row no-reset"><span>)html";
  html += tr.admin_color;
  html += R"html(</span></div>
<div class="icon-color-segmented choice-row tile-color-modes" role="group" id=")html";
  html += tab_id;
  html += R"html(_tile_color_modes">)html";
  // Tiles without an icon (Clock, Text, Pixel animation) choose the theme's
  // card or an own color; a tile with an icon takes its color from the icon
  // and only offers "Fill" (user 2026-10-11, tile_icon_colors_html.cpp).
  // Clock and Text also offer Transparent (tileTransparent, user 2026-10-12).
  const struct {
    const char* mode;
    const char* label;
  } tile_color_modes[] = {{"global", tr.tile_color_mode_global},
                          {"transparent", tr.tile_color_mode_transparent},
                          {"custom", tr.tile_color_mode_custom}};
  for (const auto& entry : tile_color_modes) {
    html += R"html(<button type="button" id=")html";
    html += tab_id;
    html += "_tile_color_mode_";
    html += entry.mode;
    html += R"html(" data-tile-color-mode=")html";
    html += entry.mode;
    html += R"html(" onclick="setTileColorMode(')html";
    html += tab_id;
    html += "', '";
    html += entry.mode;
    html += R"html(')">)html";
    appendHtmlEscaped(html, entry.label);
    html += "</button>";
  }
  html += R"html(</div>
<div class="tile-color-row no-reset" id=")html";
  html += tab_id;
  html += R"html(_tile_color_row">
<input type="color" id=")html";
  html += tab_id;
  html += R"html(_tile_color" value="#2A2A2A">
)html";
  // Screensaver tiles share one opacity (screensaver footer, tile_opacity).
  html += R"html(            </div>
)html";
  if (!screensaver_mode) {
    append_tile_color_from_icon_html(html, tab_id);
  } else {
    // Per-tile screensaver look (screensaver_tile_look.h): Background None |
    // Theme | Icon | Custom, the opacity fades only the card; then the text
    // color.
    append_screensaver_tile_background_html(html, tab_id);
    html += R"html(            <div class="screensaver-tile-look">
<input type="checkbox" id=")html";
    html += tab_id;
    html += R"html(_tile_ss_fill" checked hidden>
<label class="screensaver-tile-look-opacity" id=")html";
    html += tab_id;
    html += R"html(_tile_ss_opacity_row"><span>)html";
    appendHtmlEscaped(html, tr.screensaver_tile_look_opacity);
    html += R"html(</span><input type="range" id=")html";
    html += tab_id;
    html += R"html(_tile_ss_opacity" min="0" max="255" step="1" value="255"><output id=")html";
    html += tab_id;
    html += R"html(_tile_ss_opacity_value">100 %</output></label>
</div>
)html";
    append_look_head("_tile_look_text_head", tr.tile_look_group_text);
    html += R"html(<div class="screensaver-tile-look">
<div class="tile-color-label-row"><span>)html";
    appendHtmlEscaped(html, tr.screensaver_tile_text_color);
    html += R"html(</span></div>
<input type="checkbox" id=")html";
    html += tab_id;
    html += R"html(_tile_ss_text_color_on" hidden>
<div class="icon-color-segmented choice-row tile-ss-text-modes" role="group" id=")html";
    html += tab_id;
    html += R"html(_tile_ss_text_modes">)html";
    const struct {
      const char* mode;
      const char* label;
    } text_modes[] = {{"auto", tr.tile_icon_color_auto}, {"custom", tr.tile_color_mode_custom}};
    for (const auto& entry : text_modes) {
      html += R"html(<button type="button" data-ss-text-mode=")html";
      html += entry.mode;
      html += R"html(" aria-pressed="false" onclick="setScreensaverTextColorMode(')html";
      html += tab_id;
      html += "', '";
      html += entry.mode;
      html += R"html(')">)html";
      appendHtmlEscaped(html, entry.label);
      html += "</button>";
    }
    html += R"html(</div>
<div class="tile-color-row no-reset hidden" id=")html";
    html += tab_id;
    html += R"html(_tile_ss_text_color_row"><input type="color" id=")html";
    html += tab_id;
    html += R"html(_tile_ss_text_color" value="#FFFFFF"></div>
</div>
)html";
  }
  // Position and size: dragging and resizing in the grid edit them; the
  // values stay in hidden inputs for drafts, undo, copy and saving.
  html += R"html(
<input type="hidden" id=")html";
  html += tab_id;
  html += R"html(_tile_col" min="1" max=")html";
  html += String(GRID_COLS);
  html += R"html(" step="0.5" value="1">
<input type="hidden" id=")html";
  html += tab_id;
  html += R"html(_tile_row" min=")html";
  html += String(screensaver_mode && GRID_ROWS > 1 ? GRID_ROWS - 1 : 1);
  html += R"html(" max=")html";
  html += String(GRID_ROWS);
  html += R"html(" step="0.5" value="1">
<input type="hidden" id=")html";
  html += tab_id;
  html += R"html(_tile_span_w" min="1" max=")html";
  html += String(GRID_COLS);
  html += R"html(" step="0.5" value="1">
<input type="hidden" id=")html";
  html += tab_id;
  html += R"html(_tile_span_h" min="1" max=")html";
  html += String(GRID_ROWS);
  html += R"html(" step="0.5" value="1">

)html";

  // The type's options; hidden when the type shows none (type-selection.js
  // syncTileAdvancedCaption).
  html += "<div class=\"tile-settings-group\" id=\"" + tab_id + "_tile_group_advanced\">";
  appendHtmlEscaped(html, tr.tile_group_advanced);
  html += "</div>";
  html += "<p class=\"settings-note\" hidden id=\"" + tab_id + "_tile_size_note\">";
  appendHtmlEscaped(html, tr.tile_fractional_type_hint);
  html += "</p>";
            TileTypeWebContext type_ctx;
            type_ctx.tab_id = &tab_id;
            type_ctx.navigate_options_html = &navigateOptionsHtml;
            append_tile_type_fields_html(html, type_ctx);

  html += R"html(
</div><!-- /tile-settings-body -->
<div class="tile-actions">
<button type="button" class="btn" onclick="copyTile(')html";
  html += tab_id;
  html += R"html(')">)html";
  html += tr.admin_copy;
  html += R"html(</button>
<button type="button" class="btn" onclick="pasteTile(')html";
  html += tab_id;
  html += R"html(')">)html";
  html += tr.admin_paste;
  html += R"html(</button>
<button type="button" class="btn btn-danger" onclick="resetTile(')html";
  html += tab_id;
  html += R"html(')">)html";
  html += tr.admin_delete;
  html += R"html(</button>
</div>
</div><!-- /tile-specific-settings -->
</div>
</div>
</div>
)html";
}

static String buildFolderTabButtonHtml(const FolderEntry& entry) {
  const auto& tr = i18n::strings(configManager.getConfig().language);
  String tab_id = "folder" + String(entry.id);
  String icon = String(entry.icon_name);
  String name = String(entry.name);
  icon.trim();
  icon.toLowerCase();
  if (icon.startsWith("mdi:")) icon = icon.substring(4);
  else if (icon.startsWith("mdi-")) icon = icon.substring(4);
  name.trim();
  if (!name.length()) {
    name = (entry.id == 0) ? String(tr.home) : String(tr.folder_prefix) + String(entry.id);
  }

  String html;
  html += R"html(
<button class="tab-btn folder-tab-btn" data-folder-id=")html";
  html += String(entry.id);
  html += R"html(" data-folder-parent=")html";
  html += String(entry.parent_id);
  html += R"html(" data-folder-name=")html";
  appendHtmlEscaped(html, name);
  html += R"html(" data-folder-icon=")html";
  appendHtmlEscaped(html, icon);
  html += R"html(" data-tab-id=")html";
  html += tab_id;
  html += R"html(" data-tab-target="tab-tiles-)html";
  html += tab_id;
  html += R"html(" type="button")html";
  html += R"html( onclick="switchTab('tab-tiles-)html";
  html += tab_id;
  html += R"html(')">
<span class="tab-disc"><i class="mdi mdi-)html";
  html += icon.length() ? icon : String(entry.id == 0 ? "home" : "folder");
  html += R"html("></i></span>
<span class="tab-label">)html";
  appendHtmlEscaped(html, name);
  html += R"html(</span>
</button>
)html";
  return html;
}

bool buildAdminFolderTabFragments(uint16_t folder_id, String& button_html, String& tab_html, String& tab_id) {
  const FolderEntry* folder = tileConfig.getFolder(folder_id);
  if (!folder) return false;

  auto formatSensorValue = [](const String& raw, uint8_t decimals) -> String {
    String v = raw;
    v.trim();
    if (!v.length()) return String("--");
    String lower = v;
    lower.toLowerCase();
    if (lower == "unavailable") return String("--");
    return i18n::format_decimals(configManager.getConfig().language, v, decimals);
  };

  String navigateOptionsHtml;
  for (const auto& entry : tileConfig.getFolders()) {
    if (entry.id == 0) continue;
    String label = String(entry.name);
    label.trim();
    if (!label.length()) {
      label = i18n::strings(configManager.getConfig().language).folder_prefix;
      label += String(entry.id);
    }
    navigateOptionsHtml += "<option value=\"";
    navigateOptionsHtml += String(entry.id);
    navigateOptionsHtml += "\">";
    appendHtmlEscaped(navigateOptionsHtml, label);
    navigateOptionsHtml += "</option>\n";
  }

  // On the heap: a whole folder no longer fits on the task stack.
  TileGridScratch scratch = makeTileGridScratch();
  if (!scratch) return false;
  TileGridConfig& grid = *scratch;
  const uint32_t load_started_ms = millis();
  tileConfig.loadFolderGrid(folder_id, grid);
  WebSendPacer::addStorageMs(millis() - load_started_ms);
  tab_id = "folder" + String(folder_id);
  button_html = buildFolderTabButtonHtml(*folder);
  tab_html = "";
  appendTileTabHTML(tab_html, folder_id, *folder, grid, formatSensorValue,
                    navigateOptionsHtml);
  return true;
}

// The Settings page "Notifications" (settings/notifications.js): where the
// panel's messages come from, its own rules, their sound and how they ask
// for attention. The page's values, the rules and the current messages come
// from /api/notifications; every label is rendered here.
static void appendNotifyNumberOption(String& html, const char* format, int shown, long value) {
  char label[48];
  snprintf(label, sizeof(label), format, shown);
  html += "<option value=\"";
  html += String(value);
  html += "\">";
  appendHtmlEscaped(html, label);
  html += "</option>";
}

static void appendNotificationSettingsHtml(String& html, const i18n::Strings& tr) {
  html += R"html(
<div class="settings-section" id="notifySources">
<div class="section-title">)html";
  appendHtmlEscaped(html, tr.notify_sources_title);
  html += R"html(</div>
<div class="settings-grid">
<div class="settings-full">
<label class="settings-checkbox"><input type="checkbox" id="notifyPanel" data-notify="panel"><span>)html";
  appendHtmlEscaped(html, tr.notify_source_panel);
  html += R"html(</span></label>
<div class="settings-note">)html";
  appendHtmlEscaped(html, tr.notify_source_panel_note);
  html += R"html(</div>
</div>
<div class="settings-full">
<label class="settings-checkbox"><input type="checkbox" id="notifyHa" data-notify="ha"><span>)html";
  appendHtmlEscaped(html, tr.notify_source_ha);
  html += R"html(</span></label>
<div class="settings-note">)html";
  appendHtmlEscaped(html, tr.notify_source_ha_note);
  html += R"html(</div>
</div>
<div class="settings-full">
<label class="settings-checkbox"><input type="checkbox" id="notifyRulesOn" data-notify="rules_on"><span>)html";
  appendHtmlEscaped(html, tr.notify_rules_title);
  html += R"html(</span></label>
</div>
</div>
</div>
<div class="settings-section" id="notifyRulesSection">
<div class="section-title">)html";
  appendHtmlEscaped(html, tr.notify_rules_title);
  html += R"html(</div>
<div id="notifyRules" class="msg-list"></div>
<div id="notifyRuleEdit" class="rule-edit" hidden>
<div class="tile-settings-group">)html";
  // The two parts by name (user 2026-12-09): what makes the message come,
  // then how it looks. The headings are the tile panel's own.
  appendHtmlEscaped(html, tr.notify_rule_group_when);
  html += R"html(</div>
<div class="rule-line rule-when-line"><div><label for="notifyRuleEntity_picker">)html";
  appendHtmlEscaped(html, tr.notify_rule_entity);
  html += R"html(</label><input type="hidden" id="notifyRuleEntity" data-entity-picker="any"></div>
<div><label for="notifyRuleWhen">)html";
  appendHtmlEscaped(html, tr.notify_rule_when);
  html += R"html(</label><select id="notifyRuleWhen"><option value="is">)html";
  appendHtmlEscaped(html, tr.notify_when_is);
  html += R"html(</option><option value="not">)html";
  appendHtmlEscaped(html, tr.notify_when_not);
  html += R"html(</option><option value="above">)html";
  appendHtmlEscaped(html, tr.notify_when_above);
  html += R"html(</option><option value="below">)html";
  appendHtmlEscaped(html, tr.notify_when_below);
  html += R"html(</option></select></div>
<div><label for="notifyRuleValue">)html";
  appendHtmlEscaped(html, tr.notify_rule_value);
  html += R"html(</label><input type="text" id="notifyRuleValue" maxlength="32" autocapitalize="off" spellcheck="false"></div>
<div><label for="notifyRuleDelay">)html";
  appendHtmlEscaped(html, tr.notify_rule_delay);
  html += R"html(</label><select id="notifyRuleDelay"><option value="0">)html";
  appendHtmlEscaped(html, tr.notify_delay_now);
  html += R"html(</option>)html";
  appendNotifyNumberOption(html, tr.notify_minutes, 5, 300);
  appendNotifyNumberOption(html, tr.notify_minutes, 20, 1200);
  appendNotifyNumberOption(html, tr.notify_minutes, 60, 3600);
  html += R"html(</select></div></div>
<div class="tile-settings-group">)html";
  // What the rule does (user 2026-12-10, mockup notifications/
  // webadmin-rule-actions.html): its message, a sound, a view that opens,
  // each a block with its own checkbox and its fields in the same two columns.
  appendHtmlEscaped(html, tr.notify_rule_group_then);
  html += R"html(</div>
<div class="rule-blocks" id="notifyRuleBlocks">
<div class="rule-block"><label class="rule-block-name"><input type="checkbox" id="notifyRuleMessage"> )html";
  appendHtmlEscaped(html, tr.notify_rule_group_message);
  // The icon button is the tile head's (tiles/tile-head.js data-icon-input,
  // its list as wide as this .tile-head-row): empty keeps the entity's own
  // icon, and a message always has one.
  html += R"html(</label>
<div class="rule-line tile-head-row" data-tab="notifyRule"><div><div class="tile-title-label"><label for="notifyRuleText">)html";
  appendHtmlEscaped(html, tr.notify_rule_text);
  // Auto like a tile's title: the text is the entity's name with the
  // condition ("Garage is open") and follows them (settings/notifications.js).
  html += R"html(</label><button type="button" class="tile-title-auto" id="notifyRuleTextAuto" aria-pressed="false">)html";
  appendHtmlEscaped(html, tr.tile_title_auto);
  html += R"html(</button></div><input type="text" id="notifyRuleText" maxlength="120"></div>
<div class="rule-side"><div><label for="notifyRuleIcon_button">)html";
  appendHtmlEscaped(html, tr.notify_rule_icon);
  html += R"html(</label><input type="hidden" id="notifyRuleIcon" value=""><button type="button" class="tile-icon-picker" id="notifyRuleIcon_button" data-icon-input="notifyRuleIcon" data-icon-entry="1" data-icon-always="1" data-icon-auto="bell" aria-haspopup="listbox"><i class="mdi mdi-bell"></i></button></div>
<div><label for="notifyRuleColor">)html";
  appendHtmlEscaped(html, tr.notify_rule_color);
  // One square beside the icon: the palette while the color is automatic,
  // the own color's dot with a small reset otherwise.
  html += R"html(</label><div class="rule-swatch" id="notifyRuleSwatch"><i class="mdi mdi-palette-outline"></i><span class="rule-swatch-dot"></span><input type="color" id="notifyRuleColor" value="#4DA3FF"><button type="button" class="rule-swatch-reset" id="notifyRuleColorReset" title=")html";
  appendHtmlEscaped(html, tr.tile_icon_color_auto);
  html += R"html("><i class="mdi mdi-close"></i></button></div></div>
<div class="rule-checks"><label class="inline-checkbox"><input type="checkbox" id="notifyRuleFill"> )html";
  appendHtmlEscaped(html, tr.notify_rule_fill);
  html += R"html(</label></div></div></div></div>
<div class="rule-block" id="notifyRuleSoundBlock"><label class="rule-block-name"><input type="checkbox" id="notifyRuleSound"> )html";
  appendHtmlEscaped(html, tr.notify_sound_title);
  html += R"html(</label>
<div class="rule-line"><div><label for="notifyRuleChime">)html";
  appendHtmlEscaped(html, tr.notify_chime);
  // -1: the sound chosen for all messages (panel_message::kRuleChimeDefault).
  html += R"html(</label><select id="notifyRuleChime"><option value="-1">)html";
  appendHtmlEscaped(html, tr.notify_rule_chime_default);
  html += R"html(</option><option value="0">)html";
  appendHtmlEscaped(html, tr.notify_chime_rising);
  html += R"html(</option><option value="1">)html";
  appendHtmlEscaped(html, tr.notify_chime_kitchen);
  html += R"html(</option><option value="2">)html";
  appendHtmlEscaped(html, tr.notify_chime_bell);
  html += R"html(</option><option value="3">)html";
  appendHtmlEscaped(html, tr.notify_chime_marimba);
  html += R"html(</option><option value="4">)html";
  appendHtmlEscaped(html, tr.notify_chime_westminster);
  html += R"html(</option></select></div><button class="btn btn-secondary" type="button" id="notifyRuleListen">)html";
  appendHtmlEscaped(html, tr.notify_listen);
  html += R"html(</button></div></div>
<div class="rule-block"><label class="rule-block-name"><input type="checkbox" id="notifyRuleOpenOn"> )html";
  appendHtmlEscaped(html, tr.notify_rule_open);
  // The views come with the page's state (settings/notifications.js).
  html += R"html(</label>
<div class="rule-line"><div><label for="notifyRuleOpen">)html";
  appendHtmlEscaped(html, tr.notify_rule_open_what);
  html += R"html(</label><select id="notifyRuleOpen"></select></div><div><label for="notifyRuleClose">)html";
  appendHtmlEscaped(html, tr.notify_rule_close);
  html += R"html(</label><select id="notifyRuleClose"><option value="0">)html";
  appendHtmlEscaped(html, tr.notify_rule_close_never);
  html += R"html(</option>)html";
  appendNotifyNumberOption(html, tr.notify_seconds, 30, 30);
  appendNotifyNumberOption(html, tr.notify_seconds, 60, 60);
  appendNotifyNumberOption(html, tr.notify_minutes, 2, 120);
  appendNotifyNumberOption(html, tr.notify_minutes, 5, 300);
  html += R"html(</select></div></div></div>
</div>
<div class="rule-foot"><span class="rule-foot-gap"></span><button class="btn btn-secondary" type="button" id="notifyRuleTest">)html";
  // Shows the message on the panel as the fields stand, once.
  appendHtmlEscaped(html, tr.notify_rule_test);
  html += R"html(</button><button class="btn btn-danger" type="button" id="notifyRuleDelete">)html";
  appendHtmlEscaped(html, tr.admin_delete);
  html += R"html(</button><button class="btn btn-secondary" type="button" id="notifyRuleCancel">)html";
  appendHtmlEscaped(html, tr.security_cancel);
  html += R"html(</button><button class="btn btn-go" type="button" id="notifyRuleSave">)html";
  appendHtmlEscaped(html, tr.notify_rule_save);
  html += R"html(</button></div>
</div>
<div class="msg-buttons"><button class="btn" type="button" id="notifyRuleAdd">)html";
  appendHtmlEscaped(html, tr.notify_rule_add);
  html += R"html(</button></div>
<div class="settings-note msg-note">)html";
  appendHtmlEscaped(html, tr.notify_rules_note);
  html += R"html(</div>
</div>)html";
  // Shown where a sound can play: the panel's own speaker or a media player
  // on the Audio page (audio_out.h); notifications.js follows later changes.
  {
    html += R"html(
<div class="settings-section" id="notifySoundSection")html";
    if (!audio_out::anyOutput()) html += " hidden";
    html += R"html(>
<div class="section-title">)html";
  appendHtmlEscaped(html, tr.notify_sound_title);
  html += R"html(</div>
<div class="settings-grid">
<div class="settings-full">
<label class="settings-checkbox"><input type="checkbox" id="notifySound" data-notify="sound"><span>)html";
  appendHtmlEscaped(html, tr.notify_sound_enable);
  html += R"html(</span></label>
<div class="settings-note">)html";
  appendHtmlEscaped(html, tr.notify_sound_note);
  html += R"html(</div>
</div>
<div><label for="notifyChime">)html";
  appendHtmlEscaped(html, tr.notify_chime);
  html += R"html(</label><div class="sound-row"><select id="notifyChime" data-notify="chime"><option value="0">)html";
  appendHtmlEscaped(html, tr.notify_chime_rising);
  html += R"html(</option><option value="1">)html";
  appendHtmlEscaped(html, tr.notify_chime_kitchen);
  html += R"html(</option><option value="2">)html";
  appendHtmlEscaped(html, tr.notify_chime_bell);
  html += R"html(</option><option value="3">)html";
  appendHtmlEscaped(html, tr.notify_chime_marimba);
  html += R"html(</option><option value="4">)html";
  appendHtmlEscaped(html, tr.notify_chime_westminster);
  html += R"html(</option></select><button class="btn btn-secondary" type="button" id="notifyListen">)html";
  appendHtmlEscaped(html, tr.notify_listen);
  html += R"html(</button></div></div>
<div></div>
<div><label for="notifyQuietFrom">)html";
  appendHtmlEscaped(html, tr.notify_quiet_from);
  html += R"html(</label><input type="time" id="notifyQuietFrom" data-notify="quiet_from"></div>
<div><label for="notifyQuietTo">)html";
  appendHtmlEscaped(html, tr.notify_quiet_to);
  html += R"html(</label><input type="time" id="notifyQuietTo" data-notify="quiet_to"></div>
<div class="settings-full"><div class="settings-note">)html";
  appendHtmlEscaped(html, tr.notify_quiet_note);
  html += R"html(</div></div>
</div>
</div>)html";
  }
  html += R"html(
<div class="settings-section" id="notifyAttention">
<div class="section-title">)html";
  appendHtmlEscaped(html, tr.notify_attention_title);
  html += R"html(</div>
<div class="settings-grid">
<div class="settings-full">
<label class="settings-checkbox"><input type="checkbox" id="notifyShake" data-notify="shake"><span>)html";
  appendHtmlEscaped(html, tr.notify_shake);
  html += R"html(</span></label>
</div>
<div><label for="notifyShakeEvery">)html";
  appendHtmlEscaped(html, tr.notify_shake_every);
  html += R"html(</label><select id="notifyShakeEvery" data-notify="shake_s">)html";
  appendNotifyNumberOption(html, tr.notify_seconds, 6, 6);
  appendNotifyNumberOption(html, tr.notify_seconds, 30, 30);
  appendNotifyNumberOption(html, tr.notify_seconds, 60, 60);
  appendNotifyNumberOption(html, tr.notify_minutes, 5, 300);
  html += R"html(</select></div>
<div class="settings-full">
<label class="settings-checkbox"><input type="checkbox" id="notifyWake" data-notify="wake"><span>)html";
  appendHtmlEscaped(html, tr.notify_wake);
  html += R"html(</span></label>
</div>
<div><label for="notifyCardTime">)html";
  appendHtmlEscaped(html, tr.notify_card_time);
  // 0: the card stays until it is tapped; -1: no card (message_settings.h).
  html += R"html(</label><select id="notifyCardTime" data-notify="card_s"><option value="-1">)html";
  appendHtmlEscaped(html, tr.notify_card_off);
  html += "</option>";
  appendNotifyNumberOption(html, tr.notify_seconds, 10, 10);
  appendNotifyNumberOption(html, tr.notify_seconds, 20, 20);
  appendNotifyNumberOption(html, tr.notify_seconds, 30, 30);
  appendNotifyNumberOption(html, tr.notify_minutes, 1, 60);
  html += "<option value=\"0\">";
  appendHtmlEscaped(html, tr.notify_card_until_tap);
  html += R"html(</option></select></div>
</div>
</div>)html";
}

// One entry of the Settings list: a colored icon disc, the title and an
// optional line under it, like the category tiles of the panel's Settings.
static void appendSettingsNavItem(String& html, const char* page, const char* color,
                                  const char* icon, const String& title, const String& sub) {
  html += R"html(
<button class="settings-nav-item" type="button" data-settings-page=")html";
  html += page;
  html += R"html(" style="--settings-color:)html";
  html += color;
  html += R"html("><span class="settings-nav-disc"><i class="mdi mdi-)html";
  html += icon;
  html += R"html("></i></span><span class="settings-nav-text"><span class="settings-nav-title">)html";
  appendHtmlEscaped(html, title);
  html += "</span>";
  if (sub.length()) {
    html += R"html(<span class="settings-nav-sub">)html";
    appendHtmlEscaped(html, sub);
    html += "</span>";
  }
  html += "</span></button>";
}

// A status row: icon, title, an optional line under it, and a value on the
// right ("Connected", "Paired"), as on the panel's System page.
static void appendSettingsStateRow(String& html, const char* icon, const String& title,
                                   const String& sub, const String& value, const char* value_icon,
                                   const String& attributes = String()) {
  html += R"html(
<div class="settings-state-row")html";
  html += attributes;
  html += R"html(><i class="mdi mdi-)html";
  html += icon;
  html += R"html( settings-state-icon"></i><div class="settings-state-text"><div class="settings-state-title">)html";
  appendHtmlEscaped(html, title);
  html += "</div>";
  if (sub.length()) {
    html += R"html(<div class="settings-state-sub">)html";
    appendHtmlEscaped(html, sub);
    html += "</div>";
  }
  html += "</div>";
  if (value.length()) {
    html += value_icon ? R"html(<div class="settings-state-value is-good">)html"
                       : R"html(<div class="settings-state-value">)html";
    appendHtmlEscaped(html, value);
    if (value_icon) {
      html += R"html(<i class="mdi mdi-)html";
      html += value_icon;
      html += R"html("></i>)html";
    }
    html += "</div>";
  }
  html += "</div>";
}

// What the System page shows about the way to Home Assistant apart from
// "connected": the route text, the direct link and the pairing. The page
// carries the key it was built with (#ha_state_row), the poll (/api/language)
// the current one; when they differ the open page reloads.
String adminLinkStateKey() {
  char route[96] = "";
  settings_model::bridge_route(route, sizeof(route));
  uint32_t hash = 2166136261u;
  const auto mix = [&hash](uint32_t value) { hash = (hash ^ value) * 16777619u; };
  for (const char* c = route; *c; ++c) mix(static_cast<uint8_t>(*c));
  mix(networkManager.linkConfigured() ? 1u : 0u);
  mix(command_channel::shownAsPaired() ? 1u : 0u);
  char key[12];
  snprintf(key, sizeof(key), "%08lx", static_cast<unsigned long>(hash));
  return key;
}

// The Settings tab, ordered like the panel's Settings (WLAN, Lokalisierung,
// System), then the pages only the Web Admin has: I/O, the built-in camera,
// files and diagnostics. The list on the left picks one page; the footer
// under both carries that page's buttons (settings/pages.js). WLAN,
// Lokalisierung and the MQTT fields share the /mqtt form, so every Save
// stores them together as before.
static void appendSettingsTabHtml(String& html, const DeviceConfig& cfg,
                                  const i18n::Strings& tr, bool supports_ethernet,
                                  bool use_static) {
  const bool connected = networkTransport.isConnected();
  const bool on_wifi = networkTransport.activeKind() == NetworkTransportKind::Wifi;
  const bool camera = local_camera::supported() && Device::kCapabilities.has_builtin_camera;
  const bool link = networkManager.linkConfigured();
  const bool paired = command_channel::shownAsPaired();
  const String network_title = supports_ethernet ? tr.settings_network : tr.wifi_label;
  String network_name;
  if (connected) network_name = on_wifi ? WiFi.SSID() : String(networkTransport.activeName());

  html += R"html(
<div id="tab-network" class="tab-content">
<div class="settings-layout">
<nav class="settings-nav" aria-label=")html";
  appendHtmlEscaped(html, tr.tile_type_settings);
  html += R"html(">)html";
  appendSettingsNavItem(html, "network", "#42A5F5",
                        !connected ? "wifi-off" : on_wifi ? "wifi" : "ethernet", network_title,
                        connected ? network_name : String(tr.settings_not_connected));
  appendSettingsNavItem(html, "locale", "#AB47BC", "translate", tr.admin_settings_language,
                        String(i18n::locale(cfg.language).native_name) + " \xC2\xB7 " + cfg.timezone);
  appendSettingsNavItem(html, "system", "#26A69A", "chip", "System", FW_VERSION);
  html += R"html(
<div class="settings-nav-sep" aria-hidden="true"></div>)html";
  appendSettingsNavItem(html, "notifications", "#EF5350", "bell", tr.notify_title,
                        String(tr.notify_rules_title) + " \xC2\xB7 " + tr.notify_sound_title);
  // Where the sounds play, on every board (audio_out.h): the short line
  // names the speakers.
  appendSettingsNavItem(html, "audio", "#5C6BC0", "volume-high", tr.audio_title, audio_out::summary(tr));
  appendSettingsNavItem(html, "io", "#FF8A65", "electric-switch", tr.admin_io,
                        String(tr.tile_type_switch) + " \xC2\xB7 " + tr.admin_io_temperature);
  if (camera) {
    appendSettingsNavItem(html, "camera", "#FFB300", "camera", tr.local_camera_section,
                          localCameraStateText(local_camera::stateName(), tr));
  }
  appendSettingsNavItem(html, "files", "#78909C", "folder-open", tr.file_manager_title,
                        String(tr.admin_export) + " \xC2\xB7 " + tr.admin_import + " \xC2\xB7 microSD");
  appendSettingsNavItem(html, "diagnostics", "#9E9E9E", "stethoscope", tr.admin_settings_screenshot, "");
  html += R"html(
</nav>
<div class="settings-pages">
<form id="admin_settings_form" class="settings-form" action="/mqtt" method="POST" autocomplete="on">
<section class="settings-page" data-settings-page="network">
<div class="settings-section">
<div class="section-title-row">
<div class="section-title">)html";
  appendHtmlEscaped(html, network_title);
  html += R"html(</div>
<div class="wifi-inline-status"><span class="wifi-inline-dot)html";
  if (!connected) html += " off";
  html += R"html("></span>)html";
  html += connected ? tr.wifi_connected : tr.wifi_disconnected;
  if (connected) {
    html += " \xC2\xB7 ";
    appendHtmlEscaped(html, network_name);
    html += " \xC2\xB7 ";
    html += networkTransport.localIP().toString();
  }
  html += R"html(</div>
</div>
<div class="settings-grid">)html";
  if (supports_ethernet) {
    html += R"html(
<div class="settings-full">
<label for="network_mode">)html";
    html += tr.admin_connection_type;
    html += R"html(:</label>
<select id="network_mode" name="network_mode" onchange="toggleNetworkSettings()">
<option value="wifi")html";
    if (!cfg.ethernet_enabled) html += " selected";
    html += R"html(>WiFi</option>
<option value="ethernet")html";
    if (cfg.ethernet_enabled) html += " selected";
    html += R"html(>Ethernet</option>
</select>
<div class="settings-note">)html";
    html += tr.admin_connection_type_note;
    html += R"html(</div>
</div>)html";
  }
  html += R"html(
<div id="wifi_network_settings" class="network-settings-group settings-full )html";
  if (supports_ethernet && cfg.ethernet_enabled) html += "is-hidden";
  html += R"html(">)html";
  if (supports_ethernet) {
    html += R"html(
<div class="network-settings-heading">WiFi</div>)html";
  }
  html += R"html(
<div class="settings-subgrid">
<div>
<label for="wifi_ssid">)html";
  html += tr.ssid_label;
  html += R"html(:</label>
<input type="text" id="wifi_ssid" name="wifi_ssid" value=")html";
  appendHtmlEscaped(html, cfg.wifi_ssid);
  html += R"html(">
</div>
<div>
<label for="wifi_pass">)html";
  html += tr.wifi_password_label;
  html += R"html(:</label>
<div class="password-field">
<input type="password" id="wifi_pass" name="wifi_pass"
autocomplete="new-password" value=")html";
  appendStoredSecretValue(html, cfg.wifi_pass, tr);
  html += R"html(">
<button type="button" class="password-toggle" data-label-show=")html";
  html += tr.password_show;
  html += R"html(" data-label-hide=")html";
  html += tr.password_hide;
  html += R"html(" onclick="togglePasswordVisibility('wifi_pass', this)">)html";
  html += tr.password_show;
  html += R"html(</button>
</div>
</div>
</div>
</div>

<div id="network_ip_settings" class="network-settings-group settings-full">
<div class="network-settings-heading">)html";
  html += tr.admin_ip_configuration;
  html += R"html(</div>
<label class="settings-checkbox">
<input type="checkbox" id="network_use_static" name="network_use_static" onchange="toggleStaticNetworkFields()")html";
  if (use_static) html += " checked";
  html += R"html(>
<span>)html";
  html += tr.admin_ip_use_static;
  html += R"html(</span>
</label>
<div id="network_ip_mode_note" class="settings-note"
data-dhcp-note=")html";
  html += tr.admin_ip_dhcp_note;
  html += R"html(" data-static-note=")html";
  html += tr.admin_ip_static_note;
  html += R"html(">)html";
  html += use_static ? tr.admin_ip_static_note : tr.admin_ip_dhcp_note;
  html += R"html(</div>
<div id="network_static_fields" class="settings-subgrid )html";
  if (!use_static) html += "is-hidden";
  html += R"html(">
<div>
<label for="network_static_ip">)html";
  html += tr.wifi_static_ip_label;
  html += R"html(:</label>
<input type="text" id="network_static_ip" name="network_static_ip" inputmode="decimal" autocomplete="on" value=")html";
  appendHtmlEscaped(html, cfg.wifi_static_ip);
  html += R"html(">
</div>
<div>
<label for="network_gateway">)html";
  html += tr.wifi_gateway_label;
  html += R"html(:</label>
<input type="text" id="network_gateway" name="network_gateway" inputmode="decimal" autocomplete="on" value=")html";
  appendHtmlEscaped(html, cfg.wifi_gateway);
  html += R"html(">
</div>
<div>
<label for="network_subnet">)html";
  html += tr.wifi_subnet_label;
  html += R"html(:</label>
<input type="text" id="network_subnet" name="network_subnet" inputmode="decimal" autocomplete="on" value=")html";
  appendHtmlEscaped(html, cfg.wifi_subnet);
  html += R"html(">
</div>
<div>
<label for="network_dns">)html";
  html += tr.wifi_dns_label;
  html += R"html(:</label>
<input type="text" id="network_dns" name="network_dns" inputmode="decimal" autocomplete="on" value=")html";
  appendHtmlEscaped(html, cfg.wifi_dns);
  html += R"html(">
</div>
</div>
</div>
</div>
</div>
</section>

<section class="settings-page" data-settings-page="locale">
<div class="settings-section">
<div class="section-title">)html";
  html += tr.admin_settings_language;
  html += R"html(</div>
<div class="settings-grid">
<div>
<label for="language">)html";
  html += tr.language_label;
  html += R"html(</label>
<select id="language" name="language">)html";
  html += i18n::build_language_options_html(cfg.language);
  html += R"html(</select>
</div>
<div>
<label for="timezone">)html";
  html += tr.timezone_label;
  html += R"html(</label>
<select id="timezone" name="timezone">)html";
  html += buildTimezoneOptionsHtml(cfg.timezone, i18n::locale(cfg.language));
  html += R"html(</select>
</div>
<div>
<label for="locale_time_format">)html";
  html += tr.time_format_label;
  html += R"html(</label>
<select id="locale_time_format" name="locale_time_format">)html";
  html += buildGlobalTimeFormatOptionsHtml(cfg.global_time_format, tr);
  html += R"html(</select>
</div>
<div>
<label for="locale_date_format">)html";
  html += tr.date_format_label;
  html += R"html(</label>
<select id="locale_date_format" name="locale_date_format">)html";
  html += buildGlobalDateFormatOptionsHtml(cfg.global_date_format, tr);
  html += R"html(</select>
</div>
<div>
<label for="locale_week_start">)html";
  appendHtmlEscaped(html, tr.week_start_label);
  html += R"html(</label>
<select id="locale_week_start" name="locale_week_start">)html";
  html += buildWeekStartOptionsHtml(cfg.week_start, cfg.language);
  html += R"html(</select>
</div>
</div>
</div>
</section>

<section class="settings-page" data-settings-page="system">
<div class="settings-section">
<div class="settings-state-row settings-version-row">
<svg width="40" height="40" viewBox="0 0 48 48" xmlns="http://www.w3.org/2000/svg" aria-hidden="true">
<rect x="4" y="4" width="17" height="17" rx="4" fill="#ffffff"/>
<rect x="27" y="4" width="17" height="17" rx="4" fill="#ffffff"/>
<rect x="4" y="27" width="17" height="17" rx="4" fill="#ffffff"/>
<path d="M33 26h5v6.5h6.5v5H38V44h-5v-6.5h-6.5v-5H33z" fill="#26a69a"/>
</svg>
<div class="settings-state-text">
<div class="settings-state-title settings-version">HomeTiles <span>)html";
  html += FW_VERSION;
  html += R"html(</span></div>
<div class="settings-state-sub">)html";
  appendHtmlEscaped(html, Device::displayName());
  html += R"html(</div>
</div>
<button class="btn btn-go settings-row-btn" type="button" id="ota_github_btn" onclick="checkOrInstallGithubFirmware()"><i class="mdi mdi-magnify"></i> )html";
  html += tr.system_check_updates_btn;
  html += R"html(</button>
</div>
<div id="ota_github_status" class="settings-note ota-status"></div>
<div id="ota_github_progress" class="ota-progress is-hidden" aria-hidden="true">
<div id="ota_github_progress_bar" class="ota-progress-bar"></div>
</div>
<div class="settings-fw-file">
<span class="settings-note">)html";
  html += tr.ota_firmware_file;
  html += R"html(:</span>
<input type="file" id="ota_file" accept=".bin,application/octet-stream" style="display:none" onchange="updateOtaFileName(this)">
<button class="btn btn-secondary btn-inline" type="button" id="ota_choose_btn" onclick="document.getElementById('ota_file').click()">)html";
  html += tr.ota_choose_file;
  html += R"html(</button>
<button class="btn btn-go btn-inline" type="button" id="ota_upload_btn" onclick="uploadOtaFirmware()">)html";
  html += tr.ota_upload_install;
  html += R"html(</button>
<span id="ota_file_name" class="file-picker-name">)html";
  html += tr.ota_no_file_selected;
  html += R"html(</span>
</div>
<div id="ota_status" class="settings-note ota-status"></div>
<div id="ota_progress" class="ota-progress is-hidden" aria-hidden="true">
<div id="ota_progress_bar" class="ota-progress-bar"></div>
</div>
<div class="settings-note">)html";
  html += tr.ota_update_note;
  html += R"html(</div>
</div>
)html";
  // The Icons card (src/web/admin/firmware/icon-file.js): the icon file is
  // there (all icons) or missing (the built-in ones, its download link and
  // "Update" for the panel to fetch it now); below it the file by hand.
  {
    const bool icons_ready = mdi_icon_store::state() == mdi_icon_store::State::Ready;
    const String icon_total(mdi_icon_store::icon_count());
    html += R"html(
<div class="settings-section" id="icon_file_section">
<div class="section-title">)html";
    html += tr.icons_section;
    html += R"html(</div>
<div class="settings-state-row"><i class="mdi mdi-shape-outline settings-state-icon"></i><div class="settings-state-text"><div class="settings-state-title">)html";
    html += tr.icon_file_label;
    html += R"html(</div><div class="settings-state-sub">)html";
    if (icons_ready) {
      html += mdi_icon_store::release_file_name();
    } else {
      html += R"html(<a class="settings-state-link" href=")html";
      appendHtmlEscaped(html, mdi_icon_store::release_file_url());
      html += R"html(" rel="noopener"><i class="mdi mdi-download"></i> )html";
      html += mdi_icon_store::release_file_name();
      html += "</a>";
      // Why the last download or install failed (the firmware's own words).
      const String reason = mdi_icon_store::last_failure();
      if (reason.length()) {
        html += R"html(</div><div class="settings-state-error">)html";
        appendHtmlEscaped(html, reason);
      }
    }
    html += "</div></div>";
    if (icons_ready) {
      html += R"html(<div class="settings-state-value is-good">)html";
      html += icon_total;
      html += R"html(<i class="mdi mdi-check"></i></div>)html";
    } else {
      html += R"html(<div class="settings-state-value is-bad">)html";
      html += String(mdi_icon_store::builtin_count()) + " / " + icon_total;
      html += R"html(<i class="mdi mdi-alert-outline"></i></div>
<button class="btn btn-go settings-row-btn" type="button" id="icon_download_btn" onclick="downloadIconFile()"><i class="mdi mdi-download"></i> )html";
      html += tr.ota_upload_install;
      html += "</button>";
    }
    html += R"html(</div>
<div class="settings-fw-file">
<span class="settings-note">)html";
    html += tr.icon_file_label;
    html += R"html(:</span>
<input type="file" id="icon_file" accept=".bin,application/octet-stream" style="display:none" onchange="updateIconFileName(this)">
<button class="btn btn-secondary btn-inline" type="button" id="icon_choose_btn" onclick="document.getElementById('icon_file').click()">)html";
    html += tr.ota_choose_file;
    html += R"html(</button>
<button class="btn btn-go btn-inline" type="button" id="icon_upload_btn" onclick="uploadIconFile()">)html";
    html += tr.ota_upload_install;
    html += R"html(</button>
<span id="icon_file_name" class="file-picker-name">)html";
    html += tr.ota_no_file_selected;
    html += R"html(</span>
</div>
<div id="icon_status" class="settings-note ota-status"></div>
<div id="icon_progress" class="ota-progress is-hidden" aria-hidden="true">
<div id="icon_progress_bar" class="ota-progress-bar"></div>
</div>
</div>
)html";
  }
  // The rain radar's emergency address: for the whole Bridge, so not at a tile
  // (types/camera/admin.js saves it as it changes).
  html += R"html(
<div class="settings-section" id="radar_source_section">
<div class="section-title">)html";
  html += tr.camera_radar_source;
  html += R"html(</div>
<input type="url" id="radar_source" spellcheck="false" autocomplete="off" maxlength=")html";
  html += String(CONFIG_RADAR_SOURCE_MAX - 1);
  html += R"html(" placeholder=")html";
  appendHtmlEscaped(html, tr.camera_radar_source_default);
  html += R"html(" value=")html";
  appendHtmlEscaped(html, cfg.radar_source);
  html += R"html(">
</div>
)html";
  html += R"html(
<div class="settings-section">
<div class="section-title">)html";
  html += tr.settings_connection;
  html += R"html(</div>)html";
  char route[96];
  const bool has_route = settings_model::bridge_route(route, sizeof(route));
  const bool ha_connected = networkManager.isMqttConnected();
  // The open page follows the panel (core/localization.js): the poll brings
  // "connected" for this row, a changed route or pairing reloads the page.
  // Both words are the panel's own (its System page).
  String ha_attributes = R"html( id="ha_state_row" data-link-state=")html";
  ha_attributes += adminLinkStateKey();
  ha_attributes += R"html(" data-on=")html";
  appendHtmlEscaped(ha_attributes, tr.security_value_connected);
  ha_attributes += R"html(" data-off=")html";
  appendHtmlEscaped(ha_attributes, tr.security_value_offline);
  ha_attributes += "\"";
  appendSettingsStateRow(html, "lan-connect", "Home Assistant", has_route ? String(route) : String(),
                         ha_connected ? tr.security_value_connected : tr.security_value_offline,
                         ha_connected ? "check" : nullptr, ha_attributes);
  // MQTT stays reachable, folded into one row; on the direct link its fields
  // are kept but not used.
  String mqtt_line;
  if (link) {
    mqtt_line = tr.settings_mqtt_unused;
  } else if (cfg.mqtt_host[0]) {
    mqtt_line = String(cfg.mqtt_host) + ":" + String(cfg.mqtt_port ? cfg.mqtt_port : 1883);
  } else {
    mqtt_line = tr.mqtt_not_configured;
  }
  html += R"html(
<details class="settings-fold" id="mqtt_settings">
<summary><i class="mdi mdi-access-point-network settings-state-icon"></i><span class="settings-state-text"><span class="settings-state-title">MQTT</span><span class="settings-state-sub">)html";
  appendHtmlEscaped(html, mqtt_line);
  html += R"html(</span></span><i class="mdi mdi-chevron-right settings-fold-chev"></i></summary>
<div class="settings-fold-body">)html";
  if (link) {
    html += R"html(
<div class="settings-note settings-fold-note">)html";
    appendHtmlEscaped(html, tr.settings_mqtt_unused_note);
    html += "</div>";
  }
  html += R"html(
<div class="settings-grid">
<div>
<label for="mqtt_host">)html";
  html += tr.mqtt_host;
  html += R"html(:</label>
<input type="text" id="mqtt_host" name="mqtt_host" value=")html";
  appendHtmlEscaped(html, cfg.mqtt_host);
  html += R"html(">
</div>
<div>
<label for="mqtt_port">)html";
  html += tr.mqtt_port;
  html += R"html(:</label>
<input type="number" id="mqtt_port" name="mqtt_port" value=")html";
  html += String(cfg.mqtt_port ? cfg.mqtt_port : 1883);
  html += R"html(">
</div>
<div>
<label for="mqtt_user">)html";
  html += tr.mqtt_username;
  html += R"html(:</label>
<input type="text" id="mqtt_user" name="mqtt_user" value=")html";
  appendHtmlEscaped(html, cfg.mqtt_user);
  html += R"html(">
</div>
<div>
<label for="mqtt_pass">)html";
  html += tr.mqtt_password;
  html += R"html(:</label>
<div class="password-field">
<input type="password" id="mqtt_pass" name="mqtt_pass"
autocomplete="new-password" value=")html";
  appendStoredSecretValue(html, cfg.mqtt_pass, tr);
  html += R"html(">
<button type="button" class="password-toggle" data-label-show=")html";
  html += tr.password_show;
  html += R"html(" data-label-hide=")html";
  html += tr.password_hide;
  html += R"html(" onclick="togglePasswordVisibility('mqtt_pass', this)">)html";
  html += tr.password_show;
  html += R"html(</button>
</div>
</div>
<div class="settings-full">
<label for="mqtt_client_id">)html";
  html += tr.mqtt_client_id;
  html += R"html(:</label>
<input type="text" id="mqtt_client_id" name="mqtt_client_id" placeholder=")html";
  html += tr.mqtt_client_id_placeholder;
  html += R"html(" value=")html";
  appendHtmlEscaped(html, cfg.mqtt_client_id);
  html += R"html(">
<div class="settings-note">)html";
  html += tr.mqtt_client_id_hint;
  html += R"html(</div>
</div>
<div>
<label for="mqtt_base">)html";
  html += tr.mqtt_base_topic;
  html += R"html(:</label>
<input type="text" id="mqtt_base" name="mqtt_base" value=")html";
  appendHtmlEscaped(html, cfg.mqtt_base_topic);
  html += R"html(">
</div>
<div>
<label for="ha_prefix">)html";
  html += tr.ha_prefix;
  html += R"html(:</label>
<input type="text" id="ha_prefix" name="ha_prefix" value=")html";
  appendHtmlEscaped(html, cfg.ha_prefix);
  html += R"html(">
</div>
</div>
<div class="settings-fold-actions">
<button class="btn btn-go" type="submit" form="admin_settings_form">)html";
  html += tr.save;
  html += R"html(</button>
</div>
</div>
</details>
</div>

<div class="settings-section">
<div class="section-title">)html";
  html += tr.security_btn;
  html += R"html(</div>)html";
  appendSettingsStateRow(html, paired ? "link-variant" : "link-variant-off", tr.settings_pairing,
                         paired ? tr.settings_states_encrypted : tr.settings_not_paired,
                         paired ? tr.settings_paired : "", paired ? "shield-check" : nullptr);
  // The Web Admin password row folds out its fields (web_admin_security_html.cpp).
  appendWebAdminPasswordSettingsHtml(html, tr);
  html += R"html(
</div>
</section>
</form>

<section class="settings-page" data-settings-page="notifications">)html";
  appendNotificationSettingsHtml(html, tr);
  html += R"html(
</section>

<!-- Audio: the speakers the panel's sounds play on (audio_out.h). -->
<section class="settings-page" data-settings-page="audio">)html";
  // The panel's own speaker (#182): its highest volume, only on boards with
  // one. Single settings are one line: label, control, value, button
  // (build/design-mockups/audio-page-3).
  if (audio_out::panelAvailable()) {
    html += R"html(
<div class="settings-section" id="audioPanelSpeaker">
<div class="section-title">)html";
    appendHtmlEscaped(html, tr.audio_panel_speaker);
    html += R"html(</div>
<div class="sound-row audio-field"><label class="audio-field-label" for="audioLimit">)html";
    appendHtmlEscaped(html, tr.audio_max_volume);
    html += R"html(</label><input type="range" id="audioLimit" min="20" max="100" step="5" value="60"><span class="vol" id="audioLimitValue">60 %</span><button class="btn btn-secondary audio-field-btn" type="button" id="audioLimitListen">)html";
    appendHtmlEscaped(html, tr.notify_listen);
    html += R"html(</button></div>
</div>)html";
  }
  // One list (user 2026-12-12): each speaker once, with its volume and three
  // switches (message and timer sounds, Assist, lowering); settings/audio.js
  // draws the rows. Assist's switch exists on boards with a microphone.
  html += R"html(
<div class="settings-section" id="audioSpeakers">
<div class="section-title">)html";
  appendHtmlEscaped(html, tr.audio_speakers);
  html += R"html(</div>
<div class="audio-legend"><span><i class="mdi mdi-bell"></i>)html";
  appendHtmlEscaped(html, tr.audio_role_notify);
  html += R"html(</span><span id="audioLegendWake" hidden><i class="mdi mdi-microphone"></i>)html";
  appendHtmlEscaped(html, tr.audio_role_wake);
  html += R"html(</span><span id="audioLegendAssist" hidden><i class="mdi mdi-account-voice"></i>)html";
  appendHtmlEscaped(html, tr.audio_role_assist);
  html += R"html(</span><span><i class="mdi mdi-volume-minus"></i>)html";
  appendHtmlEscaped(html, tr.audio_role_duck);
  html += R"html(</span></div>
<div id="audioList" class="msg-list audio-list"></div>
<div class="audio-add">
<button class="btn btn-secondary audio-add-panel" type="button" id="audioAddPanel" hidden><i class="mdi mdi-plus"></i> )html";
  appendHtmlEscaped(html, tr.audio_this_panel);
  html += R"html(</button>
<div class="audio-add-speaker"><input type="hidden" id="audioAddSpeaker" data-entity-picker="media" data-entity-empty=")html";
  appendHtmlEscaped(html, String("+ ") + tr.audio_add_speaker);
  html += R"html("></div>
</div>
</div>
<div class="settings-section" id="audioTones">
<div class="section-title">)html";
  appendHtmlEscaped(html, tr.audio_tones);
  // The wake word's sound only on boards with a microphone; the timer's
  // sound and volume on every board (user 2026-12-13,
  // build/design-mockups/audio-page-5).
  html += R"html(</div>
<div class="sound-row audio-field" id="audioWakeRow" hidden><label class="audio-field-label" for="audioWakeChime"><i class="mdi mdi-microphone audio-label-icon"></i>)html";
  appendHtmlEscaped(html, tr.audio_wake_word);
  html += R"html(</label><select id="audioWakeChime"><option value="-1">)html";
  appendHtmlEscaped(html, tr.audio_sound_off);
  // The wake word's own short sounds (timer_chime.h ids 5..7).
  html += R"html(</option><option value="5">)html";
  appendHtmlEscaped(html, tr.audio_wake_two);
  html += R"html(</option><option value="6">)html";
  appendHtmlEscaped(html, tr.audio_wake_ping);
  html += R"html(</option><option value="7">)html";
  appendHtmlEscaped(html, tr.audio_wake_three);
  html += R"html(</option></select><button class="btn btn-secondary audio-field-btn" type="button" id="audioWakeListen">)html";
  appendHtmlEscaped(html, tr.notify_listen);
  // The timer's sounds in voice_timer::kSoundIds ids; settings/audio.js adds
  // the user's own sounds the Bridge lists ("file:<name>").
  html += R"html(</button></div>
<div class="sound-row audio-field"><label class="audio-field-label" for="audioTimerSound"><i class="mdi mdi-timer-outline audio-label-icon"></i>)html";
  appendHtmlEscaped(html, tr.audio_timer);
  html += R"html(</label><select id="audioTimerSound"><option value="off">)html";
  appendHtmlEscaped(html, tr.audio_sound_off);
  html += R"html(</option><option value="rising_three">)html";
  appendHtmlEscaped(html, tr.notify_chime_rising);
  html += R"html(</option><option value="kitchen_beep">)html";
  appendHtmlEscaped(html, tr.notify_chime_kitchen);
  html += R"html(</option><option value="soft_bell">)html";
  appendHtmlEscaped(html, tr.notify_chime_bell);
  html += R"html(</option><option value="marimba">)html";
  appendHtmlEscaped(html, tr.notify_chime_marimba);
  html += R"html(</option><option value="westminster">)html";
  appendHtmlEscaped(html, tr.notify_chime_westminster);
  html += R"html(</option></select><button class="btn btn-secondary audio-field-btn" type="button" id="audioTimerListen">)html";
  appendHtmlEscaped(html, tr.notify_listen);
  html += R"html(</button></div>
<div class="sound-row audio-field"><label class="audio-field-label" for="audioTimerBoost"><i class="mdi mdi-volume-high audio-label-icon"></i>)html";
  appendHtmlEscaped(html, tr.audio_timer_volume);
  html += R"html(</label><input type="range" id="audioTimerBoost" min="100" max="200" step="10" value="150"><span class="vol" id="audioTimerBoostValue">150 %</span><button class="btn btn-secondary audio-field-btn audio-field-gap" type="button" tabindex="-1" aria-hidden="true">)html";
  // An invisible twin of Listen keeps the value under the other values.
  appendHtmlEscaped(html, tr.notify_listen);
  html += R"html(</button></div>
</div>
<div class="settings-section" id="audioDuckSection">
<div class="section-title">)html";
  appendHtmlEscaped(html, tr.audio_role_duck);
  html += R"html(</div>
<div class="sound-row audio-field"><label class="audio-field-label" for="audioDuck"><i class="mdi mdi-volume-minus audio-label-icon"></i>)html";
  appendHtmlEscaped(html, tr.audio_strength);
  html += R"html(</label><input type="range" id="audioDuck" min="0" max="100" step="5" value="70"><span class="vol" id="audioDuckValue">70 %</span><button class="btn btn-secondary audio-field-btn" type="button" id="audioDuckTest">)html";
  appendHtmlEscaped(html, tr.audio_test);
  html += R"html(</button></div>
</div>
</section>

<!-- Local GPIO / relay / temperature assignments -->
<section class="settings-page settings-page-io" data-settings-page="io">
<div class="hardware-io-content">
<div class="settings-actions hardware-io-toolbar">
<button id="hardwareIoAddSwitch" class="btn btn-secondary hardware-io-add-button" type="button">+ )html";
  html += tr.tile_type_switch;
  html += R"html(</button>
<button id="hardwareIoAddTemperature" class="btn btn-secondary hardware-io-add-button" type="button">+ )html";
  html += tr.admin_io_temperature;
  html += R"html(</button>
</div>
<div id="hardwareIoList" class="hardware-io-list">
<div class="hardware-io-loading">)html";
  html += tr.loading;
  html += R"html(</div>
</div>
</div>
</section>
)html";

  if (camera) {
    html += R"html(
<section class="settings-page" data-settings-page="camera">)html";
    appendLocalCameraSettingsHtml(html, tr);
    html += R"html(
</section>
)html";
  }

  html += R"html(
<section class="settings-page" data-settings-page="files">
<div class="settings-section">
<div class="section-title">)html";
  html += tr.admin_import_export;
  html += R"html(</div>
<div class="settings-grid">
<div class="settings-full">
<div class="settings-actions">
<button type="button" class="btn" id="tile_export_btn" onclick="exportTilesConfig()">)html";
  html += tr.admin_export;
  html += R"html(</button>
<input type="file" id="settings_tile_import" accept="application/json" style="display:none" onchange="importTilesConfig('settings', this.files)">
<button type="button" class="btn" id="tile_import_btn" onclick="triggerTilesImport('settings')">)html";
  html += tr.admin_import;
  html += R"html(</button>
</div>
<div id="tile_import_status" class="settings-note ota-status"></div>
<div id="tile_import_progress" class="ota-progress is-hidden" aria-hidden="true">
<div id="tile_import_progress_bar" class="ota-progress-bar"></div>
</div>
<div class="settings-note">)html";
  html += tr.admin_import_overwrite;
  html += R"html(</div>
</div>
</div>
</div>

<div class="settings-section">
<div class="section-title">)html";
  html += tr.file_manager_title;
  html += R"html(</div>
<div class="settings-grid file-manager">
<div class="settings-full">
<div class="file-manager-topbar">
)html";
#if defined(HOMETILES_BETA_BUILD)
  // Test builds: microSD or the panel's own storage (src/web/admin/files);
  // technical names only, no translated texts for a test tool.
  html += R"html(<div class="icon-color-segmented file-manager-storage-switch" role="group">
<button type="button" class="active" data-fs="sd" onclick="selectFileManagerStorage('sd')">microSD</button>
<button type="button" data-fs="internal" onclick="selectFileManagerStorage('internal')">LittleFS</button>
</div>
)html";
#endif
  html += R"html(<span id="file_manager_sd_state" class="file-manager-storage-state">)html";
  html += tr.file_manager_checking;
  html += R"html(</span>
<div class="file-manager-toolbar-group">
<button class="btn btn-secondary file-manager-toolbar-btn" type="button" onclick="loadFileManager()">)html";
  html += tr.file_manager_refresh;
  html += R"html(</button>
<button class="btn btn-secondary file-manager-toolbar-btn file-manager-requires-sd" type="button" onclick="createFileManagerFolder()" disabled>)html";
  html += tr.file_manager_new_folder;
  html += R"html(</button>
</div>
</div>
<div class="file-manager-upload-row">
<button class="btn btn-secondary file-manager-toolbar-btn file-manager-requires-sd" type="button" onclick="document.getElementById('file_manager_upload').click()" disabled>)html";
  html += tr.file_manager_choose_files;
  html += R"html(</button>
<button class="btn btn-secondary file-manager-toolbar-btn file-manager-requires-sd" type="button" onclick="uploadFileManagerFile()" disabled>)html";
  html += tr.file_manager_upload;
  html += R"html(</button>
<span id="file_manager_upload_name" class="file-picker-name">)html";
  html += tr.ota_no_file_selected;
  html += R"html(</span>
</div>
<input type="file" id="file_manager_upload" multiple style="display:none" onchange="updateFileManagerUploadName(this)">
<div class="file-manager-selection-bar">
<div id="file_manager_selection" class="file-manager-selection-info">)html";
  html += tr.file_manager_no_selection;
  html += R"html(</div>
<div class="file-manager-selection-actions">
<button class="btn btn-secondary file-manager-selection-btn" id="file_manager_primary_btn" type="button" onclick="openSelectedFileManagerEntry()" disabled>)html";
  html += tr.file_manager_open;
  html += R"html(</button>
<button class="btn btn-secondary file-manager-selection-btn" id="file_manager_rename_btn" type="button" onclick="renameSelectedFileManagerEntry()" disabled>)html";
  html += tr.file_manager_rename;
  html += R"html(</button>
<button class="btn btn-danger file-manager-selection-btn" id="file_manager_delete_btn" type="button" onclick="deleteSelectedFileManagerEntry()" disabled>)html";
  html += tr.admin_delete;
  html += R"html(</button>
</div>
</div>
</div>
<div class="settings-full">
<div id="file_manager_breadcrumb" class="file-manager-breadcrumb"></div>
<div class="file-manager-table-wrap">
<table class="file-manager-table">
<thead>
<tr>
<th>)html";
  html += tr.file_manager_name;
  html += R"html(</th>
<th>)html";
  html += tr.file_manager_modified;
  html += R"html(</th>
<th>)html";
  html += tr.file_manager_size;
  html += R"html(</th>
</tr>
</thead>
<tbody id="file_manager_entries">
<tr><td colspan="3">)html";
  html += tr.file_manager_not_loaded;
  html += R"html(</td></tr>
</tbody>
</table>
</div>
<div id="file_manager_status" class="settings-note file-manager-status"></div>
</div>
</div>
</div>
</section>

<section class="settings-page" data-settings-page="diagnostics">
<div class="settings-section">
<div class="section-title">)html";
  html += tr.admin_settings_screenshot;
  html += R"html(</div>
<div class="settings-grid">
<div class="settings-full">
<div class="settings-actions">
<button class="btn" type="button" onclick="createScreenshotAndDownload()">)html";
  html += tr.screenshot_create_download;
  html += R"html(</button>
<button class="btn btn-secondary" type="button" onclick="downloadCrashLog()">)html";
  html += tr.crash_log_download;
  html += R"html(</button>
<button class="btn btn-secondary" type="button" onclick="window.open('/api/sd-diagnostics?ts=' + Date.now(), '_blank')">)html";
  html += tr.sd_diagnostics_open;
  html += R"html(</button>
</div>
<div class="settings-note">)html";
  html += tr.screenshot_saved_note;
  html += R"html(</div>)html";

  // Offer the core dump only when its partition contains one. The panic
  // handler writes it automatically; see src/core/diagnostics/crash_log.h.
  // The separate crashlog.txt download above reads LittleFS, whereas the file
  // manager exposes only the microSD card.
  if (CrashLog::hasCoreDump()) {
    const String summary = CrashLog::coreDumpSummaryLine();
    html += R"html(
<div class="settings-note"><strong>)html";
    html += tr.coredump_stored;
    html += R"html(:</strong></div>)html";
    if (summary.length()) {
      html += R"html(
<div class="settings-note ota-version-value">)html";
      html += summary;
      html += R"html(</div>)html";
    }
    html += R"html(
<div class="settings-actions" id="coredump_actions">
<button class="btn btn-secondary" type="button" onclick="window.location.href='/api/coredump'">)html";
    html += tr.coredump_download;
    html += R"html(</button>
<button class="btn btn-secondary" type="button" onclick="eraseCoreDump()">)html";
    html += tr.coredump_delete;
    html += R"html(</button>
</div>
<div class="settings-note">)html";
    html += tr.coredump_decode_note;
    html += R"html(</div>)html";
  }

  html += R"html(
</div>
</div>
</div>
</section>
</div>
</div>

<form id="admin_restart_form" action="/restart" method="POST" class="admin-hidden-form" data-confirm=")html";
  appendHtmlEscaped(html, tr.restart_confirm);
  html += R"html(" onsubmit="return confirm(this.dataset.confirm);"></form>
<!-- One footer under the list and the page, across the full width; its
buttons follow the chosen page. Pages that act at once have none. -->
<div class="admin-footer-actions settings-foot" id="settingsFoot">
<div class="settings-foot-set" data-settings-foot="network"><button class="btn btn-go admin-footer-btn" type="submit" form="admin_settings_form">)html";
  html += tr.save;
  html += R"html(</button></div>
<div class="settings-foot-set" data-settings-foot="locale"><button class="btn btn-go admin-footer-btn" type="submit" form="admin_settings_form">)html";
  html += tr.save;
  html += R"html(</button></div>
<div class="settings-foot-set" data-settings-foot="system"><button class="btn btn-secondary admin-footer-btn" type="submit" form="admin_restart_form">)html";
  html += tr.restart_button;
  html += R"html(</button></div>
<div class="settings-foot-set" data-settings-foot="io">
<div id="hardwareIoSaveState" class="hardware-io-save-state"></div>
<button id="hardwareIoSave" class="btn btn-go admin-footer-btn" type="button">)html";
  html += tr.save;
  html += R"html(</button>
<button id="hardwareIoRestart" class="btn btn-secondary admin-footer-btn" type="button">)html";
  html += tr.restart_button;
  html += R"html(</button>
</div>
</div>
</div>
)html";
}

String WebAdminServer::getAdminPage() {
  const DeviceConfig& cfg = configManager.getConfig();
  const auto& tr = i18n::strings(cfg.language);
  const bool supports_ethernet =
      NetworkTransportManager::deviceSupportsEthernet();
  const bool use_static = cfg.wifi_static_enabled;
  const String admin_panel_title =
      String(Device::displayName()) + " " + tr.admin_panel_word;
  const String admin_heading_title = String("HomeTiles ") + tr.admin_panel_word;
  const String admin_heading_subtitle =
      String(FW_VERSION) + "  \xC2\xB7  " + Device::displayName();
  auto formatSensorValue = [](const String& raw, uint8_t decimals) -> String {
    String v = raw;
    v.trim();
    if (!v.length()) return String("--");
    String lower = v;
    lower.toLowerCase();
    if (lower == "unavailable") return String("--");
    return i18n::format_decimals(configManager.getConfig().language, v, decimals);
  };

  const auto& folders = tileConfig.getFolders();
  String navigateOptionsHtml;
  for (const auto& entry : folders) {
    if (entry.id == 0) continue;
    String label = String(entry.name);
    label.trim();
    if (!label.length()) {
      label = tr.folder_prefix;
      label += String(entry.id);
    }
    navigateOptionsHtml += "<option value=\"";
    navigateOptionsHtml += String(entry.id);
    navigateOptionsHtml += "\">";
    appendHtmlEscaped(navigateOptionsHtml, label);
    navigateOptionsHtml += "</option>\n";
  }

  String html;
  // The shell still contains Home, settings and the screensaver editor. A
  // realistic reserve avoids repeated reallocations while the other folders
  // are loaded on demand by the browser.
  html.reserve(192 * 1024);
  html += "<!DOCTYPE html>\n<html lang=\"";
  html += tr.html_lang;
  // The panel's theme (ui_theme.h): the preview paints with its roles
  // (appendPanelThemeVars); the theme field switches it.
  html += ui_theme::theme_light() ? "\" data-panel-theme=\"light" : "\" data-panel-theme=\"dark";

  html += R"html(">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>)html";
  html += admin_panel_title;
  html += R"html(</title>
)html";

  appendWebAdminCsrfMeta(html, server);
  appendAdminStyles(html);
  appendAdminScripts(html);

  html += R"html(
</head>
<body>
<div class="wrapper)html";
  // Square and upright previews keep their size on the wide page; the
  // Settings slot moves beside them (admin.css .compact-grid; user
  // 2026-10-11: an upright layout "like the square ones").
  if (previewSlotsBeside()) html += " compact-grid";
  // Home's page fields beside or under the preview (admin.css).
  if (grid_layout::head_bar()) html += " with-page-fields";
  html += R"html(">
<div class="card">
<div class="brand">
<svg width="44" height="44" viewBox="0 0 48 48" xmlns="http://www.w3.org/2000/svg" aria-hidden="true">
<rect x="4" y="4" width="17" height="17" rx="4" fill="#ffffff"/>
<rect x="27" y="4" width="17" height="17" rx="4" fill="#ffffff"/>
<rect x="4" y="27" width="17" height="17" rx="4" fill="#ffffff"/>
<path d="M33 26h5v6.5h6.5v5H38V44h-5v-6.5h-6.5v-5H33z" fill="#26a69a"/>
</svg>
<div>
<h1>)html";
  html += admin_heading_title;
  html += R"html(</h1>
<div class="device">)html";
  html += admin_heading_subtitle;
  html += R"html(</div>
</div>
<div class="brand-side">
<div class="brand-links">)html";
  appendWebAdminPasswordBadgeHtml(html, tr);
  html += R"html(
<a class="brand-link" href="https://galusperes.github.io/HomeTiles/" target="_blank" rel="noopener"><i class="mdi mdi-book-open-variant"></i>Docs</a>
<a class="brand-link" href="https://github.com/GalusPeres/HomeTiles" target="_blank" rel="noopener"><i class="mdi mdi-github"></i>GitHub</a>
</div>)html";
  // Small support line: a GitHub star (GitHub has no direct star URL, the
  // repository page has the button) or a coffee.
  html += R"html(
<div class="brand-support">)html";
  appendHtmlEscaped(html, String(tr.web_support_prefix));
  html += R"html( <a class="brand-star" href="https://github.com/GalusPeres/HomeTiles" target="_blank" rel="noopener"><i class="mdi mdi-star"></i>)html";
  appendHtmlEscaped(html, String(tr.web_support_stars));
  html += R"html(</a> )html";
  appendHtmlEscaped(html, String(tr.web_support_or));
  html += R"html( <a class="brand-coffee" href="https://buymeacoffee.com/galusperes" target="_blank" rel="noopener"><i class="mdi mdi-coffee"></i>Buy Me a Coffee</a></div>
</div>
</div>

<!-- Tab Navigation -->
<div class="tab-nav">
)html";

  // Home stands alone on the left. A divider separates it from the folders,
  // which follow in tree order, all as wide as Home, and wrap into more rows.
  // A second divider separates Screensaver, I/O and Settings on the right. The
  // folder buttons keep their classes and data, so switching, renaming and
  // lazily added folders work as before (folders/navigation.js).
  for (const auto& entry : folders) {
    if (entry.id == 0) html += buildFolderTabButtonHtml(entry);
  }
  html += R"html(
<span class="tab-sep" aria-hidden="true"></span>
<div class="tab-folders" id="folderTabs" role="group" aria-label=")html";
  appendHtmlEscaped(html, String(tr.admin_folders));
  html += R"html(">)html";
  auto append_children = [&](auto&& self, uint16_t parent, int depth) -> void {
    if (depth > 8) return;
    for (const auto& entry : folders) {
      if (entry.id == 0 || entry.parent_id != parent) continue;
      html += buildFolderTabButtonHtml(entry);
      self(self, entry.id, depth + 1);
    }
  };
  append_children(append_children, 0, 0);
  // A folder whose parent no longer exists still gets its button.
  for (const auto& entry : folders) {
    if (entry.id != 0 && entry.parent_id != 0 && !tileConfig.getFolder(entry.parent_id)) {
      html += buildFolderTabButtonHtml(entry);
    }
  }
  html += R"html(</div>
<span class="tab-sep" aria-hidden="true"></span>
<div class="tab-system">
<button class="tab-btn" type="button" data-tab-target="tab-tiles-screensaver"
onclick="switchTab('tab-tiles-screensaver')">
<span class="tab-disc"><i class="mdi mdi-monitor"></i></span>
<span class="tab-label">)html";
  appendHtmlEscaped(html, tr.panel_tab_screensaver);
  html += R"html(</span>
</button>
<button class="tab-btn" type="button" data-tab-target="tab-network"
onclick="switchTab('tab-network')">
<span class="tab-disc"><i class="mdi mdi-cog"></i></span>
<span class="tab-label">)html";
  html += tr.tile_type_settings;
  html += R"html(</span>
</button>
</div>
</div>
)html";

  // Only Home is part of the initial page. Other folder editors are generated
  // on first use via /api/folders/tab, avoiding synchronous all-folder reads.
  for (const auto& entry : folders) {
    if (entry.id != 0) continue;
    // On the heap: a whole folder no longer fits on the task stack.
    TileGridScratch scratch = makeTileGridScratch();
    if (!scratch) continue;
    TileGridConfig& grid = *scratch;
    tileConfig.loadFolderGrid(entry.id, grid);
    appendTileTabHTML(html, entry.id, entry, grid, formatSensorValue,
                      navigateOptionsHtml);
  }

  FolderEntry screensaver_folder{};
  screensaver_folder.id = TileConfig::kScreensaverGridStorageId;
  screensaver_folder.parent_id = 0;
  snprintf(screensaver_folder.name, sizeof(screensaver_folder.name), "%s",
           tr.panel_tab_screensaver);
  snprintf(screensaver_folder.icon_name, sizeof(screensaver_folder.icon_name),
           "%s", "monitor");
  appendTileTabHTML(html, TileConfig::kScreensaverGridStorageId,
                    screensaver_folder, screensaverConfig.tileGrid(),
                    formatSensorValue, navigateOptionsHtml, true);

  appendSettingsTabHtml(html, cfg, tr, supports_ethernet, use_static);
  html += R"html(
</div>
</div>

<!-- Notification Toast -->
<div id="notification" class="notification" role="status" aria-live="polite"></div>
</body>
</html>
)html";

  return html;
}

String WebAdminServer::getSuccessPage() {
  const auto& tr = i18n::strings(configManager.getConfig().language);
  String html = "<!DOCTYPE html>\n<html lang=\"";
  html += tr.html_lang;
  html += R"html(">
<head>
<meta charset="utf-8">
<title>)html";
  html += tr.save;
  html += R"html(</title>
)html";
  appendWebFontFaceStyles(html);
  html += R"html(
<style>
body { font-family:'HomeTiles Inter', sans-serif; background:#0a0a0a; height:100vh; margin:0; display:flex; align-items:center; justify-content:center; }
.box { background:#1c1c1c; border:1px solid #2a2a2a; padding:32px; border-radius:22px; box-shadow:0 20px 60px rgba(0,0,0,.5); text-align:center; }
h1 { margin:0 0 10px; color:#ffffff; font-size:22px; }
p { margin:0; color:#8a8a8a; }
</style>
<script>setTimeout(function(){window.location.href='/'},1500);</script>
</head>
<body>
<div class="box">
<h1>)html";
  html += tr.mqtt_saved_title;
  html += R"html(</h1>
<p>)html";
  html += tr.mqtt_saved_message;
  html += R"html(</p>
</div>
</body>
</html>)html";
  return html;
}

String WebAdminServer::getBridgeSuccessPage() {
  const auto& tr = i18n::strings(configManager.getConfig().language);
  String html = "<!DOCTYPE html>\n<html lang=\"";
  html += tr.html_lang;
  html += R"html(">
<head>
<meta charset="utf-8">
<title>)html";
  html += tr.bridge_saved_title;
  html += R"html(</title>
)html";
  appendWebFontFaceStyles(html);
  html += R"html(
<style>
body { font-family:'HomeTiles Inter', sans-serif; background:#0a0a0a; height:100vh; margin:0; display:flex; align-items:center; justify-content:center; }
.box { background:#1c1c1c; border:1px solid #2a2a2a; padding:32px; border-radius:22px; box-shadow:0 20px 60px rgba(0,0,0,.5); text-align:center; }
h1 { margin:0 0 10px; color:#ffffff; font-size:22px; }
p { margin:0; color:#8a8a8a; }
</style>
<script>setTimeout(function(){window.location.href='/'},1500);</script>
</head>
<body>
<div class="box">
<h1>)html";
  html += tr.bridge_saved_title;
  html += R"html(</h1>
<p>)html";
  html += tr.bridge_saved_message;
  html += R"html(</p>
</div>
</body>
</html>)html";
  return html;
}

String WebAdminServer::getStatusJSON() {
  const DeviceConfig& cfg = configManager.getConfig();
  const UsbEthernetSnapshot usb_ethernet = usbEthernetBackend.snapshot();
  nvs_stats_t stats{};
  bool stats_ok = (nvs_get_stats(nullptr, &stats) == ESP_OK);

  auto get_ns_used = [](const char* ns) -> size_t {
    if (!ns) return static_cast<size_t>(-1);
    nvs_handle_t h = 0;
    if (nvs_open(ns, NVS_READONLY, &h) != ESP_OK) return static_cast<size_t>(-1);
    size_t used = 0;
    esp_err_t err = nvs_get_used_entry_count(h, &used);
    nvs_close(h);
    return (err == ESP_OK) ? used : static_cast<size_t>(-1);
  };

  size_t tiles_used = get_ns_used("tab5_tiles");
  size_t config_used = get_ns_used("tab5_config");

  String json = "{";
  json += "\"wifi_connected\":";
  json += networkTransport.isConnected() ? "true" : "false";
  json += ",\"wifi_ssid\":\"";
  json += networkTransport.activeKind() == NetworkTransportKind::Wifi
              ? String(cfg.wifi_ssid)
              : String(networkTransport.activeName());
  json += "\"";
  json += ",\"wifi_ip\":\"" + networkTransport.localIP().toString() + "\"";
  json += ",\"network_transport\":\"" +
          String(networkTransport.activeName()) + "\"";
  json += ",\"usb_host_ready\":" +
          String(usb_ethernet.host_ready ? "true" : "false");
  json += ",\"usb_device_count\":" +
          String(usb_ethernet.enumerated_devices);
  json += ",\"usb_ethernet_attached\":" +
          String(usb_ethernet.adapter_attached ? "true" : "false");
  json += ",\"usb_ethernet_link\":" +
          String(usb_ethernet.link_up ? "true" : "false");
  json += ",\"usb_ethernet_has_ip\":" +
          String(usb_ethernet.has_ip ? "true" : "false");
  json += ",\"mqtt_host\":\"" + String(cfg.mqtt_host) + "\"";
  json += ",\"mqtt_port\":" + String(cfg.mqtt_port);
  json += ",\"mqtt_client_id\":\"" + String(cfg.mqtt_client_id) + "\"";
  json += ",\"mqtt_base\":\"" + String(cfg.mqtt_base_topic) + "\"";
  json += ",\"ha_prefix\":\"" + String(cfg.ha_prefix) + "\"";
  json += ",\"bridge_configured\":" + String(haBridgeConfig.hasData() ? "true" : "false");
  json += ",\"free_heap\":" + String(ESP.getFreeHeap());
  json += ",\"heap_total\":" + String(ESP.getHeapSize());
  json += ",\"heap_min_free\":" + String(ESP.getMinFreeHeap());
  json += ",\"psram_free\":" + String(ESP.getFreePsram());
  json += ",\"psram_total\":" + String(ESP.getPsramSize());
  json += ",\"nvs_used_entries\":" + String(stats_ok ? stats.used_entries : -1);
  json += ",\"nvs_free_entries\":" + String(stats_ok ? stats.free_entries : -1);
  json += ",\"nvs_namespace_count\":" + String(stats_ok ? stats.namespace_count : -1);
  json += ",\"nvs_tab5_tiles_used\":" + String(tiles_used);
  json += ",\"nvs_tab5_config_used\":" + String(config_used);
  // Camera profile only; every other profile keeps its previous API.
  if (local_camera::supported() && Device::kCapabilities.has_builtin_camera) {
    json += ",\"local_camera\":";
    local_camera::appendStatusJson(json);
  }
  json += "}";
  return json;
}
