#include "src/core/config/config_manager.h"
#include "src/core/config/settings_access_record.h"
#include "src/core/config/swipe_gestures.h"
#include "src/core/text/title_text.h"
#include "src/core/config/batched_nvs_write.h"
#include "src/core/i18n/i18n.h"
#include "src/types/calendar/calendar_model.h"
#include "src/types/clock/clock_format.h"
#include <Preferences.h>
#include <stddef.h>
#include <string.h>

// Shared instance.
ConfigManager configManager;

// Preferences namespace
static const char* PREF_NAMESPACE = "tab5_config";
// NVS keys are limited to 15 characters. The former 16-character names were
// rejected by NVS and therefore never persisted successfully.
static constexpr const char* STATUS_TIME_FONT_KEY = "stat_time_font";
static constexpr const char* STATUS_DATE_FONT_KEY = "stat_date_font";
static constexpr const char* SETTINGS_ACCESS_KEY = "set_access_v1";

using settings_access_record::LegacySettingsAccessRecord;
using settings_access_record::SettingsAccessRecordV3;
using settings_access_record::SettingsAccessRecord;
using settings_access_record::clear_settings_tile_snapshot;
using settings_access_record::make_settings_access_record;
using settings_access_record::apply_settings_access_record;
using settings_access_record::apply_settings_access_record_v3;
using settings_access_record::apply_legacy_settings_access_record;
using settings_access_record::fail_open_settings_access;

#if defined(DEVICE_ESP32_S3_RGB_480)
static bool persisted_config_equal(const DeviceConfig& a,
                                   const DeviceConfig& b) {
  return strcmp(a.wifi_ssid, b.wifi_ssid) == 0 &&
         strcmp(a.wifi_pass, b.wifi_pass) == 0 &&
         strcmp(a.wifi_static_ip, b.wifi_static_ip) == 0 &&
         strcmp(a.wifi_gateway, b.wifi_gateway) == 0 &&
         strcmp(a.wifi_subnet, b.wifi_subnet) == 0 &&
         strcmp(a.wifi_dns, b.wifi_dns) == 0 &&
         a.wifi_static_enabled == b.wifi_static_enabled &&
         strcmp(a.mqtt_host, b.mqtt_host) == 0 &&
         a.mqtt_port == b.mqtt_port &&
         strcmp(a.mqtt_user, b.mqtt_user) == 0 &&
         strcmp(a.mqtt_pass, b.mqtt_pass) == 0 &&
         strcmp(a.mqtt_client_id, b.mqtt_client_id) == 0 &&
         strcmp(a.mqtt_base_topic, b.mqtt_base_topic) == 0 &&
         strcmp(a.ha_prefix, b.ha_prefix) == 0 &&
         strcmp(a.language, b.language) == 0 &&
         strcmp(a.timezone, b.timezone) == 0 &&
         a.global_time_format == b.global_time_format &&
         a.global_date_format == b.global_date_format &&
         a.week_start == b.week_start &&
         a.keyboard_layout == b.keyboard_layout &&
         a.configured == b.configured &&
         a.display_brightness == b.display_brightness &&
         a.screensaver_brightness_pct == b.screensaver_brightness_pct &&
         a.tile_borders == b.tile_borders &&
         a.layout == b.layout &&
         a.head_gear == b.head_gear &&
         a.head_clock == b.head_clock &&
         a.head_overview == b.head_overview &&
         a.head_messages == b.head_messages &&
         a.head_timers == b.head_timers &&
         a.head_mic_dot == b.head_mic_dot &&
         strcmp(a.radar_source, b.radar_source) == 0 &&
         strcmp(a.head_title, b.head_title) == 0 &&
         strcmp(a.head_icon, b.head_icon) == 0 &&
         a.theme == b.theme &&
         a.theme_auto_last == b.theme_auto_last &&
         a.display_rotated_180 == b.display_rotated_180 &&
         a.display_rotation_quarters == b.display_rotation_quarters &&
         a.display_rotation_mode == b.display_rotation_mode &&
         a.wake_mode_mains == b.wake_mode_mains &&
         a.wake_mode_battery == b.wake_mode_battery &&
         a.auto_sleep_enabled == b.auto_sleep_enabled &&
         a.auto_sleep_seconds == b.auto_sleep_seconds &&
         a.auto_screensaver_enabled == b.auto_screensaver_enabled &&
         a.auto_screensaver_seconds == b.auto_screensaver_seconds &&
         a.home_return_enabled == b.home_return_enabled &&
         a.home_return_seconds == b.home_return_seconds &&
         a.popup_close_enabled == b.popup_close_enabled &&
         a.popup_close_seconds == b.popup_close_seconds &&
         night_mode::same(a.night, b.night) &&
         a.page_slide == b.page_slide &&
         a.ha_setup == b.ha_setup &&
         a.auto_sleep_battery_enabled == b.auto_sleep_battery_enabled &&
         a.auto_sleep_battery_seconds == b.auto_sleep_battery_seconds &&
         a.status_time_font_size == b.status_time_font_size &&
         a.status_date_font_size == b.status_date_font_size &&
         a.ethernet_enabled == b.ethernet_enabled &&
         a.settings_pin_enabled == b.settings_pin_enabled &&
         a.settings_tile_hidden == b.settings_tile_hidden &&
         a.settings_parked == b.settings_parked &&
         a.settings_swipe_enabled == b.settings_swipe_enabled &&
         a.settings_reveal_edge == b.settings_reveal_edge &&
         a.home_swipe_edge == b.home_swipe_edge &&
         a.back_swipe_edge == b.back_swipe_edge &&
         a.screensaver_swipe_edge == b.screensaver_swipe_edge &&
         memcmp(a.settings_pin_salt, b.settings_pin_salt,
                sizeof(a.settings_pin_salt)) == 0 &&
         memcmp(a.settings_pin_hash, b.settings_pin_hash,
                sizeof(a.settings_pin_hash)) == 0 &&
         strcmp(a.settings_pin_value, b.settings_pin_value) == 0 &&
         a.settings_tile_snapshot.valid == b.settings_tile_snapshot.valid &&
         strcmp(a.settings_tile_snapshot.title,
                b.settings_tile_snapshot.title) == 0 &&
         strcmp(a.settings_tile_snapshot.icon_name,
                b.settings_tile_snapshot.icon_name) == 0 &&
         a.settings_tile_snapshot.bg_color ==
             b.settings_tile_snapshot.bg_color &&
         a.settings_tile_snapshot.col == b.settings_tile_snapshot.col &&
         a.settings_tile_snapshot.row == b.settings_tile_snapshot.row &&
         a.settings_tile_snapshot.span_w == b.settings_tile_snapshot.span_w &&
         a.settings_tile_snapshot.span_h == b.settings_tile_snapshot.span_h &&
         a.settings_tile_snapshot.view_id == b.settings_tile_snapshot.view_id;
}
#endif

static uint16_t normalize_sleep_seconds(uint16_t seconds) {
  uint16_t closest = kSleepOptionsSec[0];
  uint16_t best_diff = (seconds > closest) ? (seconds - closest) : (closest - seconds);
  for (size_t i = 1; i < kSleepOptionsSecCount; ++i) {
    uint16_t option = kSleepOptionsSec[i];
    uint16_t diff = (seconds > option) ? (seconds - option) : (option - seconds);
    if (diff < best_diff) {
      best_diff = diff;
      closest = option;
    }
  }
  return closest;
}

// The night mode (#75) with the sleep steps for its time without a touch.
static night_mode::Settings normalized_night(night_mode::Settings night) {
  night = night_mode::normalized(night);
  night.after_seconds = normalize_sleep_seconds(night.after_seconds);
  return night;
}

static void put_night(BatchedNvsWrite::Preferences& prefs, const night_mode::Settings& night) {
  prefs.putUChar("night_mode", night.mode);
  prefs.putUShort("night_start", night.start);
  prefs.putUShort("night_end", night.end);
  prefs.putUChar("night_pct", night.brightness_pct);
  prefs.putUChar("night_touch", night.touch_pct);
  prefs.putUShort("night_after", night.after_seconds);
}

static uint8_t rotation_quarters_from_legacy(bool rotate_180) {
  return rotate_180 ? Device::kRotationFlipped : Device::kRotationDefault;
}

static uint8_t normalize_rotation_quarters(uint8_t rotation_quarters) {
  return Device::normalizeRotationQuarterTurns(rotation_quarters);
}

static uint8_t rotation_mode_from_quarters(uint8_t rotation_quarters, uint8_t fallback_mode) {
  if (fallback_mode == kDisplayRotationAuto) {
    return kDisplayRotationAuto;
  }
  return (rotation_quarters == Device::kRotationFlipped)
             ? kDisplayRotationFlipped
             : kDisplayRotationNormal;
}

static void apply_device_capability_limits(DeviceConfig& cfg) {
  if (!Device::kCapabilities.supports_auto_rotation &&
      cfg.display_rotation_mode == kDisplayRotationAuto) {
    cfg.display_rotation_mode =
        (cfg.display_rotation_quarters == Device::kRotationFlipped)
            ? kDisplayRotationFlipped
            : kDisplayRotationNormal;
  }

  if (!Device::kCapabilities.has_imu) {
    cfg.wake_mode_mains = kWakeModeTouch;
    cfg.wake_mode_battery = kWakeModeTouch;
  }

  if (!Device::kCapabilities.supports_battery_sleep_profile) {
    cfg.auto_sleep_battery_enabled = cfg.auto_sleep_enabled;
    cfg.auto_sleep_battery_seconds = cfg.auto_sleep_seconds;
  }
}

static void set_language_code(char* dst, size_t dst_size, const char* language_code) {
  if (!dst || dst_size == 0) return;
  const char* normalized = i18n::normalize_language_code(language_code);
  strncpy(dst, normalized, dst_size - 1);
  dst[dst_size - 1] = '\0';
}

static const char* normalize_timezone_code(const char* timezone_code) {
  if (!timezone_code || !timezone_code[0]) return "berlin";
  struct KnownTimezone {
    const char* code;
  };
  static const KnownTimezone kKnownTimezones[] = {
      {"berlin"},
      {"london"},
      {"utc"},
      {"auto"},
      {"athens"},
      {"istanbul"},
      {"moscow"},
      {"johannesburg"},
      {"nairobi"},
      {"dubai"},
      {"karachi"},
      {"kolkata"},
      {"dhaka"},
      {"bangkok"},
      {"singapore"},
      {"perth"},
      {"new_york"},
      {"chicago"},
      {"denver"},
      {"phoenix"},
      {"los_angeles"},
      {"honolulu"},
      {"anchorage"},
      {"buenos_aires"},
      {"sao_paulo"},
      {"tokyo"},
      {"darwin"},
      {"sydney"},
      {"auckland"},
  };
  for (const auto& tz : kKnownTimezones) {
    if (strcasecmp(timezone_code, tz.code) == 0) {
      return tz.code;
    }
  }
  return "berlin";
}

static void set_timezone_code(char* dst, size_t dst_size, const char* timezone_code) {
  if (!dst || dst_size == 0) return;
  const char* normalized = normalize_timezone_code(timezone_code);
  strncpy(dst, normalized, dst_size - 1);
  dst[dst_size - 1] = '\0';
}

static uint8_t normalize_global_time_format(int raw) {
  return clock_tile::normalize_time_format(raw);
}

static uint8_t normalize_global_date_format(int raw) {
  return clock_tile::normalize_date_format(raw);
}

ConfigManager::ConfigManager() {
  memset(&config, 0, sizeof(config));
  config.configured = false;
  config.mqtt_port = 1883;  // Default MQTT Port
  strncpy(config.mqtt_base_topic, "hometiles", CONFIG_MQTT_BASE_MAX - 1);
  strncpy(config.ha_prefix, "ha/statestream", CONFIG_HA_PREFIX_MAX - 1);
  set_language_code(config.language, sizeof(config.language), "en");
  set_timezone_code(config.timezone, sizeof(config.timezone), "berlin");
  config.global_time_format = clock_tile::TIME_FORMAT_AUTO;
  config.global_date_format = clock_tile::DATE_FORMAT_AUTO;
  config.week_start = calendar_model::kWeekStartAuto;
  config.keyboard_layout = 0;  // Auto (follows the language).

  // Display & Power Defaults
  config.display_brightness = 200;
  config.screensaver_brightness_pct = kScreensaverBrightnessPctDefault;
  config.tile_borders = true;
  config.layout = 0;
  config.head_gear = false;
  config.head_clock = true;
  config.head_overview = true;
  config.head_messages = true;
  config.head_timers = true;
  config.head_mic_dot = true;
  config.theme = 0;
  config.theme_auto_last = 0;
  config.display_rotated_180 = false;
  config.display_rotation_quarters = Device::kRotationDefault;
  config.display_rotation_mode = kDisplayRotationNormal;
  config.wake_mode_mains = kWakeModeTouch;
  config.wake_mode_battery = kWakeModeTouch;
  // A new panel stays on (user 2026-10-12: the display went dark during the
  // first-start setup); the 60 s stay ready for when sleep is switched on.
  config.auto_sleep_enabled = false;
  config.auto_sleep_seconds = 60;
  config.auto_screensaver_enabled = false;
  config.auto_screensaver_seconds = 60;
  // Off by default (#163): an existing panel keeps its page.
  config.home_return_enabled = false;
  config.home_return_seconds = 60;
  // Off by default (user 2026-12-16): a popup stays until it is closed.
  config.popup_close_enabled = false;
  config.popup_close_seconds = 60;
  config.night = night_mode::kDefaults;
  config.page_slide = true;
  config.ha_setup = false;
  config.auto_sleep_battery_enabled = config.auto_sleep_enabled;
  config.auto_sleep_battery_seconds = config.auto_sleep_seconds;
  config.status_time_font_size = 48;
  config.status_date_font_size = 24;
  config.ethernet_enabled = false;
  config.wifi_static_enabled = false;
  config.settings_pin_enabled = false;
  config.settings_tile_hidden = false;
  config.settings_parked = 0;
  // New panels: Settings from the top, one level up from the bottom
  // (swipe_gestures.h).
  config.settings_swipe_enabled = true;
  config.settings_reveal_edge = swipe_gestures::kDefaultSettingsEdge;
  config.home_swipe_edge = swipe_gestures::kEdgeOff;
  config.back_swipe_edge = swipe_gestures::kDefaultBackEdge;
  config.screensaver_swipe_edge = swipe_gestures::kEdgeOff;
  clear_settings_tile_snapshot(config);
}

static uint8_t normalize_display_brightness(uint8_t brightness) {
  const uint8_t configured_min = Device::backlightRawFromPercent(
      Device::kConfiguredBrightnessPercentMin);
  if (brightness >= configured_min) return brightness;
#if defined(DEVICE_WAVESHARE_TOUCH_LCD_10_1) || \
    defined(DEVICE_WAVESHARE_4B)
  // Preserve raw 0 for the low-level sleep/restart paths only. Persisted
  // normal brightness must remain at the exact panel's measured visible floor.
  return configured_min;
#elif defined(DEVICE_GUITION_ESP32_4848S040) || defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V2) || \
    defined(DEVICE_GOLDEN_SECURITY_GS_T3E_V24) || defined(DEVICE_PANLEE_ZX3D95CE01S)
  // The first S3 brightness test build could persist values below the panel's
  // measured visible threshold. Upgrade those values to the new 1 % floor
  // instead of unexpectedly jumping to the generic default.
  return Device::kBacklightInputMin;
#else
  return 200;
#endif
}

bool ConfigManager::load() {
  Preferences prefs;

  if (!prefs.begin(PREF_NAMESPACE, true)) {  // readonly
    Serial.println("⚠️ ConfigManager: Failed to open preferences");
    return false;
  }

  // Check whether a configuration is stored.
  config.configured = prefs.getBool("configured", false);

  if (!config.configured) {
    Serial.println("ℹ️ ConfigManager: No configuration available");
    prefs.end();
    return false;
  }

  // Load configuration data.
  config.ethernet_enabled = prefs.getBool("eth_mode", false);
  prefs.getString("wifi_ssid", config.wifi_ssid, CONFIG_WIFI_SSID_MAX);
  prefs.getString("wifi_pass", config.wifi_pass, CONFIG_WIFI_PASS_MAX);
  prefs.getString("wifi_ip", config.wifi_static_ip, CONFIG_IP_ADDR_MAX);
  prefs.getString("wifi_gw", config.wifi_gateway, CONFIG_IP_ADDR_MAX);
  prefs.getString("wifi_subnet", config.wifi_subnet, CONFIG_IP_ADDR_MAX);
  prefs.getString("wifi_dns", config.wifi_dns, CONFIG_IP_ADDR_MAX);
  const bool legacy_wifi_static =
      config.wifi_static_ip[0] || config.wifi_gateway[0] ||
      config.wifi_subnet[0] || config.wifi_dns[0];
  char legacy_eth_ip[CONFIG_IP_ADDR_MAX] = {};
  char legacy_eth_gateway[CONFIG_IP_ADDR_MAX] = {};
  char legacy_eth_subnet[CONFIG_IP_ADDR_MAX] = {};
  char legacy_eth_dns[CONFIG_IP_ADDR_MAX] = {};
  prefs.getString("eth_ip", legacy_eth_ip, sizeof(legacy_eth_ip));
  prefs.getString("eth_gw", legacy_eth_gateway, sizeof(legacy_eth_gateway));
  prefs.getString("eth_subnet", legacy_eth_subnet, sizeof(legacy_eth_subnet));
  prefs.getString("eth_dns", legacy_eth_dns, sizeof(legacy_eth_dns));
  const bool legacy_ethernet_static =
      legacy_eth_ip[0] || legacy_eth_gateway[0] ||
      legacy_eth_subnet[0] || legacy_eth_dns[0];
  const bool migrate_ethernet_values =
      legacy_ethernet_static &&
      (config.ethernet_enabled || !legacy_wifi_static);
  if (migrate_ethernet_values) {
    strncpy(config.wifi_static_ip, legacy_eth_ip, CONFIG_IP_ADDR_MAX - 1);
    strncpy(config.wifi_gateway, legacy_eth_gateway, CONFIG_IP_ADDR_MAX - 1);
    strncpy(config.wifi_subnet, legacy_eth_subnet, CONFIG_IP_ADDR_MAX - 1);
    strncpy(config.wifi_dns, legacy_eth_dns, CONFIG_IP_ADDR_MAX - 1);
    config.wifi_static_ip[CONFIG_IP_ADDR_MAX - 1] = '\0';
    config.wifi_gateway[CONFIG_IP_ADDR_MAX - 1] = '\0';
    config.wifi_subnet[CONFIG_IP_ADDR_MAX - 1] = '\0';
    config.wifi_dns[CONFIG_IP_ADDR_MAX - 1] = '\0';
  }
  const bool legacy_static_enabled =
      migrate_ethernet_values
          ? prefs.getBool("eth_static", legacy_ethernet_static)
          : prefs.getBool("wifi_static", legacy_wifi_static);
  config.wifi_static_enabled =
      prefs.isKey("net_static")
          ? prefs.getBool("net_static", legacy_static_enabled)
          : legacy_static_enabled;
  prefs.getString("mqtt_host", config.mqtt_host, CONFIG_MQTT_HOST_MAX);
  config.mqtt_port = prefs.getUShort("mqtt_port", 1883);
  prefs.getString("mqtt_user", config.mqtt_user, CONFIG_MQTT_USER_MAX);
  prefs.getString("mqtt_pass", config.mqtt_pass, CONFIG_MQTT_PASS_MAX);
  prefs.getString("mqtt_client_id", config.mqtt_client_id, CONFIG_MQTT_CLIENT_ID_MAX);
  prefs.getString("mqtt_base", config.mqtt_base_topic, CONFIG_MQTT_BASE_MAX);
  prefs.getString("ha_prefix", config.ha_prefix, CONFIG_HA_PREFIX_MAX);
  char stored_language[CONFIG_LANG_MAX] = {0};
  prefs.getString("lang", stored_language, CONFIG_LANG_MAX);
  set_language_code(config.language, sizeof(config.language), stored_language);
  char stored_timezone[CONFIG_TIMEZONE_MAX] = {0};
  prefs.getString("tz", stored_timezone, CONFIG_TIMEZONE_MAX);
  set_timezone_code(config.timezone, sizeof(config.timezone), stored_timezone);
  prefs.getString("tz_rule", config.timezone_rule, CONFIG_TIMEZONE_RULE_MAX);
  config.global_time_format =
      normalize_global_time_format(prefs.getUChar("time_fmt", clock_tile::TIME_FORMAT_AUTO));
  config.global_date_format =
      normalize_global_date_format(prefs.getUChar("date_fmt", clock_tile::DATE_FORMAT_AUTO));
  config.week_start =
      calendar_model::normalize_week_start(prefs.getUChar("week_start", calendar_model::kWeekStartAuto));
  config.keyboard_layout = prefs.getUChar("kb_layout", 0);
  if (config.keyboard_layout > 4) config.keyboard_layout = 0;

  // Load display and power settings.
  config.display_brightness = prefs.getUChar("disp_bright", 200);
  // Existing installations should also visibly dim the screensaver.
  // Use its own default instead of deriving it from normal brightness,
  // which made the feature visually ineffective at 100 %.
  config.screensaver_brightness_pct =
      prefs.getUChar("ss_bright", kScreensaverBrightnessPctDefault);
  config.tile_borders = prefs.getBool("tile_border", true);
  // b264's test switch "head_bar" is not taken over: a bar layout needs its
  // places, which only the layout window sets up.
  config.layout = prefs.getUChar("layout", 0);
  config.head_gear = prefs.getBool("head_gear", false);
  config.head_clock = prefs.getBool("head_clock", true);
  config.head_overview = prefs.getBool("head_overview", true);
  config.head_messages = prefs.getBool("head_messages", true);
  config.head_timers = prefs.getBool("head_timers", true);
  config.head_mic_dot = prefs.getBool("head_mic_dot", true);
  config.radar_source[0] = '\0';
  if (prefs.isKey("radar_source")) prefs.getString("radar_source", config.radar_source, sizeof(config.radar_source));
  config.head_title[0] = '\0';
  config.head_icon[0] = '\0';
  if (prefs.isKey("head_title")) prefs.getString("head_title", config.head_title, sizeof(config.head_title));
  if (prefs.isKey("head_icon")) prefs.getString("head_icon", config.head_icon, sizeof(config.head_icon));
  if (config.layout > 2) config.layout = 0;
  config.theme = prefs.getUChar("theme", 0);
  if (config.theme > 2) config.theme = 0;
  config.theme_auto_last = prefs.getUChar("theme_al", 0) == 1 ? 1 : 0;
  bool rot_180 = prefs.getBool("disp_rot180", false);
  uint8_t rot_mode = rot_180 ? kDisplayRotationFlipped : kDisplayRotationNormal;
  if (prefs.isKey("disp_rot_mode")) {
    rot_mode = prefs.getUChar("disp_rot_mode", rot_mode);
  }
  if (rot_mode > kDisplayRotationAuto) {
    rot_mode = rot_180 ? kDisplayRotationFlipped : kDisplayRotationNormal;
  }
  uint8_t rotation_quarters = rotation_quarters_from_legacy(rot_180);
  if (prefs.isKey("disp_rot_q")) {
    rotation_quarters = prefs.getUChar("disp_rot_q", rotation_quarters);
  }
  rotation_quarters = normalize_rotation_quarters(rotation_quarters);
  config.display_rotation_quarters = rotation_quarters;
  config.display_rotated_180 = (rotation_quarters == Device::kRotationFlipped);
  config.display_rotation_mode = rotation_mode_from_quarters(rotation_quarters, rot_mode);
  uint8_t wake_mains = prefs.getUChar("wake_mains", config.wake_mode_mains);
  if (wake_mains > kWakeModeImu) wake_mains = config.wake_mode_mains;
  config.wake_mode_mains = wake_mains;
  uint8_t wake_battery = prefs.getUChar("wake_bat", config.wake_mode_battery);
  if (wake_battery > kWakeModeImu) wake_battery = config.wake_mode_battery;
  config.wake_mode_battery = wake_battery;
  config.auto_sleep_enabled = prefs.getBool("sleep_en", true);
  uint16_t sleep_seconds = 60;
  if (prefs.isKey("sleep_sec")) {
    sleep_seconds = prefs.getUShort("sleep_sec", 60);
  } else {
    uint16_t sleep_minutes = prefs.getUShort("sleep_min", 1);
    if (sleep_minutes == 0) {
      sleep_minutes = 1;
    }
    sleep_seconds = sleep_minutes * 60;
  }
  config.auto_sleep_seconds = normalize_sleep_seconds(sleep_seconds);
  config.auto_screensaver_enabled = prefs.getBool("ss_auto_en", false);
  config.auto_screensaver_seconds = normalize_sleep_seconds(
      prefs.getUShort("ss_auto_sec", 60));
  config.home_return_enabled = prefs.getBool("home_ret_en", false);
  config.home_return_seconds = normalize_sleep_seconds(prefs.getUShort("home_ret_sec", 60));
  config.popup_close_enabled = prefs.getBool("popup_cl_en", false);
  config.popup_close_seconds = normalize_sleep_seconds(prefs.getUShort("popup_cl_sec", 60));
  config.night.mode = prefs.getUChar("night_mode", night_mode::kDefaults.mode);
  config.night.start = prefs.getUShort("night_start", night_mode::kDefaults.start);
  config.night.end = prefs.getUShort("night_end", night_mode::kDefaults.end);
  config.night.brightness_pct = prefs.getUChar("night_pct", night_mode::kDefaults.brightness_pct);
  config.night.touch_pct = prefs.getUChar("night_touch", night_mode::kDefaults.touch_pct);
  config.night.after_seconds = prefs.getUShort("night_after", night_mode::kDefaults.after_seconds);
  config.night = normalized_night(config.night);
  config.page_slide = prefs.getBool("page_follow", true);
  config.ha_setup = prefs.getBool("ha_setup", false);
  config.auto_sleep_battery_enabled = prefs.isKey("sleep_bat_en")
                                      ? prefs.getBool("sleep_bat_en", config.auto_sleep_enabled)
                                      : config.auto_sleep_enabled;
  uint16_t sleep_bat_seconds = config.auto_sleep_seconds;
  if (prefs.isKey("sleep_bat_sec")) {
    sleep_bat_seconds = prefs.getUShort("sleep_bat_sec", config.auto_sleep_seconds);
  } else if (prefs.isKey("sleep_bat_min")) {
    uint16_t sleep_bat_minutes = prefs.getUShort("sleep_bat_min", (sleep_seconds / 60));
    if (sleep_bat_minutes == 0) {
      sleep_bat_minutes = 1;
    }
    sleep_bat_seconds = sleep_bat_minutes * 60;
  }
  config.auto_sleep_battery_seconds = normalize_sleep_seconds(sleep_bat_seconds);
  config.status_time_font_size = prefs.getUChar(STATUS_TIME_FONT_KEY, 48);
  if (config.status_time_font_size != 24 && config.status_time_font_size != 48) config.status_time_font_size = 48;
  config.status_date_font_size = prefs.getUChar(STATUS_DATE_FONT_KEY, 24);
  if (config.status_date_font_size != 20 && config.status_date_font_size != 24) config.status_date_font_size = 24;

  fail_open_settings_access(config);
  const size_t access_length = prefs.getBytesLength(SETTINGS_ACCESS_KEY);
  if (access_length == sizeof(SettingsAccessRecord)) {
    SettingsAccessRecord access{};
    const bool valid =
        prefs.getBytes(SETTINGS_ACCESS_KEY, &access, sizeof(access)) ==
            sizeof(access) &&
        apply_settings_access_record(access, config);
    pin_access::secureClear(&access, sizeof(access));
    if (!valid) fail_open_settings_access(config);
  } else if (access_length == sizeof(SettingsAccessRecordV3)) {
    SettingsAccessRecordV3 access{};
    const bool valid =
        prefs.getBytes(SETTINGS_ACCESS_KEY, &access, sizeof(access)) ==
            sizeof(access) &&
        apply_settings_access_record_v3(access, config);
    pin_access::secureClear(&access, sizeof(access));
    if (!valid) fail_open_settings_access(config);
  } else if (access_length == sizeof(LegacySettingsAccessRecord)) {
    LegacySettingsAccessRecord access{};
    const bool valid =
        prefs.getBytes(SETTINGS_ACCESS_KEY, &access, sizeof(access)) ==
            sizeof(access) &&
        apply_legacy_settings_access_record(access, config);
    pin_access::secureClear(&access, sizeof(access));
    if (!valid) fail_open_settings_access(config);
  } else if (access_length == 0) {
    // One-time compatibility path for test builds that wrote the original
    // individual keys. The next successful save replaces them with one
    // checksummed NVS blob.
    // A panel without any stored access (new, or never changed) starts with
    // the Settings swipe from the top (user 2026-10-11).
    const bool stored_access = prefs.isKey("set_pin_en") || prefs.isKey("set_hidden") || prefs.isKey("set_edge");
    config.settings_pin_enabled = prefs.getBool("set_pin_en", false);
    config.settings_tile_hidden = prefs.getBool("set_hidden", false);
    config.settings_swipe_enabled = stored_access ? config.settings_tile_hidden : true;
    config.settings_reveal_edge = prefs.getUChar(
        "set_edge", stored_access ? static_cast<uint8_t>(SettingsRevealEdge::Left)
                                  : swipe_gestures::kDefaultSettingsEdge);
    if (prefs.getBytesLength("set_pin_salt") ==
        sizeof(config.settings_pin_salt)) {
      prefs.getBytes("set_pin_salt", config.settings_pin_salt,
                     sizeof(config.settings_pin_salt));
    }
    if (prefs.getBytesLength("set_pin_hash") ==
        sizeof(config.settings_pin_hash)) {
      prefs.getBytes("set_pin_hash", config.settings_pin_hash,
                     sizeof(config.settings_pin_hash));
    }
  }
  if (config.settings_reveal_edge >
          static_cast<uint8_t>(SettingsRevealEdge::Bottom) ||
      (config.settings_pin_enabled &&
       !pin_access::credentialIsSet(config.settings_pin_salt,
                                    config.settings_pin_hash))) {
    fail_open_settings_access(config);
  } else {
    if (!config.settings_pin_enabled) {
      pin_access::clearCredential(config.settings_pin_salt,
                                  config.settings_pin_hash);
      pin_access::secureClear(config.settings_pin_value,
                              sizeof(config.settings_pin_value));
    }
  }

  // The other edge swipes; one action per edge, Settings keeps its edge.
  config.home_swipe_edge = prefs.getUChar("sw_home", config.configured ? swipe_gestures::kFormerHomeEdge : swipe_gestures::kEdgeOff);
  config.back_swipe_edge = prefs.getUChar("sw_back", config.configured ? swipe_gestures::kEdgeOff : swipe_gestures::kDefaultBackEdge);
  config.screensaver_swipe_edge = prefs.getUChar("sw_saver", swipe_gestures::kEdgeOff);
  swipe_gestures::normalize(config);

  // Keep the access record binary compatible; long titles use an optional key.
  auto& stored_snapshot = config.settings_tile_snapshot;
  const String stored_title = prefs.getString("set_title", "");
  if (stored_snapshot.valid && strlen(stored_snapshot.title) == 31 &&
      stored_title.length() >= 32 && stored_title.length() <= hometiles_title::kMaxBytes &&
      stored_title.startsWith(stored_snapshot.title)) {
    stored_title.toCharArray(stored_snapshot.title, sizeof(stored_snapshot.title));
  }
  // Settings parked per layout (user 2026-10-13: each layout decides). A
  // panel from before parked it in every layout or in none. The parked
  // tile's ID keeps its places in the layouts.
  config.settings_parked = prefs.isKey("set_parked")
                               ? static_cast<uint8_t>(prefs.getUChar("set_parked", 0) & kSettingsParkedAll)
                               : (config.settings_tile_hidden ? kSettingsParkedAll : 0);
  stored_snapshot.view_id = stored_snapshot.valid ? prefs.getUShort("set_view", 0) : 0;

  apply_device_capability_limits(config);
  boot_static_enabled = config.wifi_static_enabled;

  config.display_brightness =
      normalize_display_brightness(config.display_brightness);
  if (config.screensaver_brightness_pct < kScreensaverBrightnessPctMin ||
      config.screensaver_brightness_pct > kScreensaverBrightnessPctMax) {
    config.screensaver_brightness_pct =
        Device::backlightPercentFromRaw(config.display_brightness);
  }
  if (config.screensaver_brightness_pct <
      Device::kConfiguredBrightnessPercentMin) {
    config.screensaver_brightness_pct =
        Device::kConfiguredBrightnessPercentMin;
  }

  // Restore missing MQTT topic defaults.
  if (config.mqtt_base_topic[0] == '\0') {
    strncpy(config.mqtt_base_topic, "hometiles", CONFIG_MQTT_BASE_MAX - 1);
  }
  if (config.ha_prefix[0] == '\0') {
    strncpy(config.ha_prefix, "ha/statestream", CONFIG_HA_PREFIX_MAX - 1);
  }

  prefs.end();

  Serial.println("✓ ConfigManager: Configuration loaded");
  Serial.printf("  WiFi SSID: %s\n", config.wifi_ssid);
  // A panel on the direct link keeps no broker: nothing to show then.
  if (config.mqtt_host[0]) {
    Serial.printf("  MQTT Host: %s:%u\n", config.mqtt_host, config.mqtt_port);
    Serial.printf("  MQTT User: %s\n", config.mqtt_user);
  }

  return true;
}

bool ConfigManager::save(const DeviceConfig& cfg) {
  DeviceConfig normalized = cfg;
  normalized.display_rotation_quarters =
      normalize_rotation_quarters(normalized.display_rotation_quarters);
  normalized.display_rotated_180 =
      (normalized.display_rotation_quarters == Device::kRotationFlipped);
  normalized.display_rotation_mode = rotation_mode_from_quarters(
      normalized.display_rotation_quarters, normalized.display_rotation_mode);
  normalized.display_brightness =
      normalize_display_brightness(normalized.display_brightness);
  if (normalized.screensaver_brightness_pct < kScreensaverBrightnessPctMin ||
      normalized.screensaver_brightness_pct > kScreensaverBrightnessPctMax) {
    normalized.screensaver_brightness_pct =
        Device::backlightPercentFromRaw(normalized.display_brightness);
  }
  if (normalized.screensaver_brightness_pct <
      Device::kConfiguredBrightnessPercentMin) {
    normalized.screensaver_brightness_pct =
        Device::kConfiguredBrightnessPercentMin;
  }
  apply_device_capability_limits(normalized);
  set_language_code(normalized.language, sizeof(normalized.language),
                    normalized.language);
  set_timezone_code(normalized.timezone, sizeof(normalized.timezone),
                    normalized.timezone);
  // Not a setting: it comes from the Bridge (saveTimeZoneRule).
  memcpy(normalized.timezone_rule, config.timezone_rule, sizeof(normalized.timezone_rule));
  normalized.global_time_format =
      normalize_global_time_format(normalized.global_time_format);
  normalized.global_date_format =
      normalize_global_date_format(normalized.global_date_format);
  normalized.week_start = calendar_model::normalize_week_start(normalized.week_start);
  if (normalized.keyboard_layout > 4) normalized.keyboard_layout = 0;
  if (normalized.theme > 2) normalized.theme = 0;
  if (normalized.theme_auto_last > 1) normalized.theme_auto_last = 0;
  if (normalized.settings_reveal_edge >
      static_cast<uint8_t>(SettingsRevealEdge::Bottom)) {
    normalized.settings_reveal_edge =
        static_cast<uint8_t>(SettingsRevealEdge::Left);
  }
  if (normalized.settings_tile_hidden) {
    normalized.settings_swipe_enabled = true;
  }
  swipe_gestures::normalize(normalized);
  if (!normalized.settings_pin_enabled ||
      !pin_access::credentialIsSet(normalized.settings_pin_salt,
                                   normalized.settings_pin_hash)) {
    normalized.settings_pin_enabled = false;
    pin_access::clearCredential(normalized.settings_pin_salt,
                                normalized.settings_pin_hash);
    pin_access::secureClear(normalized.settings_pin_value,
                            sizeof(normalized.settings_pin_value));
  } else {
    normalized.settings_pin_value[
        sizeof(normalized.settings_pin_value) - 1] = '\0';
    const String stored_pin(normalized.settings_pin_value);
    if (!pin_access::isValidUserPin(stored_pin) ||
        !pin_access::verifyCredential(stored_pin.c_str(),
                                      normalized.settings_pin_salt,
                                      normalized.settings_pin_hash)) {
      pin_access::secureClear(normalized.settings_pin_value,
                              sizeof(normalized.settings_pin_value));
    }
  }
  SettingsTileSnapshot& snapshot = normalized.settings_tile_snapshot;
  snapshot.title[sizeof(snapshot.title) - 1] = '\0';
  const std::string normalized_title = hometiles_title::normalize(snapshot.title);
  strncpy(snapshot.title, normalized_title.c_str(), sizeof(snapshot.title));
  snapshot.icon_name[sizeof(snapshot.icon_name) - 1] = '\0';
  if (!snapshot.valid) {
    clear_settings_tile_snapshot(normalized);
  } else if (!tile_geometry::supported(TILE_SETTINGS, snapshot.col, snapshot.row,
                                       snapshot.span_w, snapshot.span_h)) {
    // A place outside the classic grid (a bar layout's) loses only the
    // place; its title, icon and ID stay (user 2026-10-22: an upright place,
    // row 3.5 on the 7 x 4, dropped the whole snapshot and the layout window
    // lost the parked tile). A restore then looks for a free place.
    snapshot.col = 0;
    snapshot.row = 0;
    if (!tile_geometry::supported(TILE_SETTINGS, 0, 0, snapshot.span_w, snapshot.span_h)) {
      snapshot.span_w = 1;
      snapshot.span_h = 1;
    }
  }
#if defined(DEVICE_ESP32_S3_RGB_480)
  normalized.auto_screensaver_seconds =
      normalize_sleep_seconds(normalized.auto_screensaver_seconds);
  normalized.status_time_font_size =
      (normalized.status_time_font_size == 24) ? 24 : 48;
  normalized.status_date_font_size =
      (normalized.status_date_font_size == 20) ? 20 : 24;
  normalized.configured = true;

  if (!runtime_rotation_dirty && persisted_config_equal(normalized, config)) {
    return true;
  }
#endif

  Device::ScopedStorageWrite storage_write(
      BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;

  if (!prefs.begin(PREF_NAMESPACE, false)) {  // read/write
    Serial.println("⚠️ ConfigManager: Failed to open preferences");
    return false;
  }

  // Save every field.
  prefs.putString("wifi_ssid", normalized.wifi_ssid);
  prefs.putString("wifi_pass", normalized.wifi_pass);
  prefs.putString("wifi_ip", normalized.wifi_static_ip);
  prefs.putString("wifi_gw", normalized.wifi_gateway);
  prefs.putString("wifi_subnet", normalized.wifi_subnet);
  prefs.putString("wifi_dns", normalized.wifi_dns);
  prefs.putBool("wifi_static", normalized.wifi_static_enabled);
  prefs.putBool("net_static", normalized.wifi_static_enabled);
  // Older test builds with separate profiles still read the same values.
  prefs.putString("eth_ip", normalized.wifi_static_ip);
  prefs.putString("eth_gw", normalized.wifi_gateway);
  prefs.putString("eth_subnet", normalized.wifi_subnet);
  prefs.putString("eth_dns", normalized.wifi_dns);
  prefs.putBool("eth_static", normalized.wifi_static_enabled);
  prefs.putString("mqtt_host", normalized.mqtt_host);
  prefs.putUShort("mqtt_port", normalized.mqtt_port);
  prefs.putString("mqtt_user", normalized.mqtt_user);
  prefs.putString("mqtt_pass", normalized.mqtt_pass);
  prefs.putString("mqtt_client_id", normalized.mqtt_client_id);
  prefs.putString("mqtt_base", normalized.mqtt_base_topic);
  prefs.putString("ha_prefix", normalized.ha_prefix);
  prefs.putString("lang", normalized.language);
  prefs.putString("tz", normalized.timezone);
  prefs.putUChar("time_fmt", normalized.global_time_format);
  prefs.putUChar("date_fmt", normalized.global_date_format);
  prefs.putUChar("week_start", normalized.week_start);
  prefs.putUChar("kb_layout", normalized.keyboard_layout);

  // Save display and power settings.
  prefs.putUChar("disp_bright", normalized.display_brightness);
  prefs.putUChar("ss_bright", normalized.screensaver_brightness_pct);
  prefs.putBool("tile_border", normalized.tile_borders);
  prefs.putUChar("layout", normalized.layout);
  prefs.putBool("head_gear", normalized.head_gear);
  prefs.putBool("head_clock", normalized.head_clock);
  prefs.putBool("head_overview", normalized.head_overview);
  prefs.putBool("head_messages", normalized.head_messages);
  prefs.putBool("head_timers", normalized.head_timers);
  prefs.putBool("head_mic_dot", normalized.head_mic_dot);
  prefs.putString("radar_source", normalized.radar_source);
  prefs.putString("head_title", normalized.head_title);
  prefs.putString("head_icon", normalized.head_icon);
  prefs.putUChar("theme", normalized.theme);
  prefs.putUChar("theme_al", normalized.theme_auto_last);
  prefs.putBool("eth_mode", normalized.ethernet_enabled);
  prefs.putBool("disp_rot180", normalized.display_rotated_180);
  prefs.putUChar("disp_rot_q", normalized.display_rotation_quarters);
  prefs.putUChar("disp_rot_mode", normalized.display_rotation_mode);
  prefs.putUChar("wake_mains", normalized.wake_mode_mains);
  prefs.putUChar("wake_bat", normalized.wake_mode_battery);
  prefs.putBool("sleep_en", normalized.auto_sleep_enabled);
  prefs.putUShort("sleep_sec", normalized.auto_sleep_seconds);
  prefs.putBool("ss_auto_en", normalized.auto_screensaver_enabled);
  prefs.putUShort("ss_auto_sec",
                  normalize_sleep_seconds(normalized.auto_screensaver_seconds));
  prefs.putBool("home_ret_en", normalized.home_return_enabled);
  prefs.putUShort("home_ret_sec", normalize_sleep_seconds(normalized.home_return_seconds));
  prefs.putBool("popup_cl_en", normalized.popup_close_enabled);
  prefs.putUShort("popup_cl_sec", normalize_sleep_seconds(normalized.popup_close_seconds));
  put_night(prefs, normalized_night(normalized.night));
  prefs.putBool("page_follow", normalized.page_slide);
  prefs.putBool("ha_setup", normalized.ha_setup);
  prefs.putBool("sleep_bat_en", normalized.auto_sleep_battery_enabled);
  prefs.putUShort("sleep_bat_sec", normalized.auto_sleep_battery_seconds);
  prefs.putUChar(STATUS_TIME_FONT_KEY,
                 (normalized.status_time_font_size == 24) ? 24 : 48);
  prefs.putUChar(STATUS_DATE_FONT_KEY,
                 (normalized.status_date_font_size == 20) ? 20 : 24);
  SettingsAccessRecord settings_access =
      make_settings_access_record(normalized);
  const bool settings_access_written =
      prefs.putBytes(SETTINGS_ACCESS_KEY, &settings_access,
                     sizeof(settings_access)) == sizeof(settings_access);
  pin_access::secureClear(&settings_access, sizeof(settings_access));
  prefs.putUChar("sw_home", normalized.home_swipe_edge);
  prefs.putUChar("sw_back", normalized.back_swipe_edge);
  prefs.putUChar("sw_saver", normalized.screensaver_swipe_edge);

  const char* snapshot_title = normalized.settings_tile_snapshot.valid &&
      strlen(normalized.settings_tile_snapshot.title) >= 32
      ? normalized.settings_tile_snapshot.title : "";
  const bool snapshot_title_written =
      prefs.putString("set_title", snapshot_title) == strlen(snapshot_title);
  prefs.putUChar("set_parked", normalized.settings_parked & kSettingsParkedAll);
  prefs.putUShort("set_view", normalized.settings_tile_snapshot.valid ? normalized.settings_tile_snapshot.view_id : 0);

  uint16_t sleep_minutes = (normalized.auto_sleep_seconds + 59) / 60;
  if (sleep_minutes == 0) {
    sleep_minutes = 1;
  }
  prefs.putUShort("sleep_min", sleep_minutes);

  uint16_t sleep_bat_minutes = (normalized.auto_sleep_battery_seconds + 59) / 60;
  if (sleep_bat_minutes == 0) {
    sleep_bat_minutes = 1;
  }
  prefs.putUShort("sleep_bat_min", sleep_bat_minutes);

  prefs.putBool("configured", true);

  const bool transaction_finished = BatchedNvsWrite::finish(prefs);
  if (!settings_access_written || !snapshot_title_written || !transaction_finished) {
    Serial.println("[Config] NVS transaction failed");
    return false;
  }

  // Update the local copy.
  config = normalized;
  config.configured = true;
  runtime_rotation_dirty = false;

  Serial.println("✓ ConfigManager: Configuration saved");
  Serial.printf("  WiFi SSID: %s\n", config.wifi_ssid);
  if (config.mqtt_host[0]) Serial.printf("  MQTT Host: %s:%u\n", config.mqtt_host, config.mqtt_port);

  return true;
}

bool ConfigManager::saveDisplaySettings(uint8_t brightness,
                                        bool sleep_enabled,
                                        uint16_t sleep_seconds,
                                        bool sleep_battery_enabled,
                                        uint16_t sleep_battery_seconds,
                                        uint8_t rotation_mode,
                                        bool rotate_180,
                                        uint8_t rotation_quarters,
                                        uint8_t wake_mode_mains,
                                        uint8_t wake_mode_battery) {
  // Save display settings only.
  brightness = normalize_display_brightness(brightness);
  uint16_t normalized_sleep_seconds = normalize_sleep_seconds(sleep_seconds);
  uint16_t normalized_bat_seconds = normalize_sleep_seconds(sleep_battery_seconds);
  rotation_quarters = normalize_rotation_quarters(rotation_quarters);
  rotate_180 = (rotation_quarters == Device::kRotationFlipped);
  rotation_mode = rotation_mode_from_quarters(rotation_quarters, rotation_mode);
  DeviceConfig normalized_cfg = config;
  normalized_cfg.display_brightness = brightness;
  normalized_cfg.display_rotated_180 = rotate_180;
  normalized_cfg.display_rotation_quarters = rotation_quarters;
  normalized_cfg.display_rotation_mode = rotation_mode;
  normalized_cfg.wake_mode_mains = wake_mode_mains;
  normalized_cfg.wake_mode_battery = wake_mode_battery;
  normalized_cfg.auto_sleep_enabled = sleep_enabled;
  normalized_cfg.auto_sleep_seconds = normalized_sleep_seconds;
  normalized_cfg.auto_sleep_battery_enabled = sleep_battery_enabled;
  normalized_cfg.auto_sleep_battery_seconds = normalized_bat_seconds;
  apply_device_capability_limits(normalized_cfg);
  wake_mode_mains = normalized_cfg.wake_mode_mains;
  wake_mode_battery = normalized_cfg.wake_mode_battery;
  sleep_battery_enabled = normalized_cfg.auto_sleep_battery_enabled;
  sleep_battery_seconds = normalized_cfg.auto_sleep_battery_seconds;
  normalized_bat_seconds = sleep_battery_seconds;

#if defined(DEVICE_ESP32_S3_RGB_480)
  if (!runtime_rotation_dirty &&
      config.display_brightness == brightness &&
      config.display_rotated_180 == rotate_180 &&
      config.display_rotation_quarters == rotation_quarters &&
      config.display_rotation_mode == rotation_mode &&
      config.wake_mode_mains == wake_mode_mains &&
      config.wake_mode_battery == wake_mode_battery &&
      config.auto_sleep_enabled == sleep_enabled &&
      config.auto_sleep_seconds == normalized_sleep_seconds &&
      config.auto_sleep_battery_enabled == sleep_battery_enabled &&
      config.auto_sleep_battery_seconds == normalized_bat_seconds) {
    return true;
  }
#endif

  Device::ScopedStorageWrite storage_write(
      BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;

  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("⚠️ ConfigManager: Failed to open preferences");
    return false;
  }

  prefs.putUChar("disp_bright", brightness);
  prefs.putBool("disp_rot180", rotate_180);
  prefs.putUChar("disp_rot_q", rotation_quarters);
  prefs.putUChar("disp_rot_mode", rotation_mode);
  prefs.putUChar("wake_mains", wake_mode_mains);
  prefs.putUChar("wake_bat", wake_mode_battery);
  prefs.putBool("sleep_en", sleep_enabled);
  prefs.putUShort("sleep_sec", normalized_sleep_seconds);
  prefs.putBool("sleep_bat_en", sleep_battery_enabled);
  prefs.putUShort("sleep_bat_sec", normalized_bat_seconds);

  uint16_t sleep_minutes = (normalized_sleep_seconds + 59) / 60;
  if (sleep_minutes == 0) {
    sleep_minutes = 1;
  }
  prefs.putUShort("sleep_min", sleep_minutes);

  uint16_t sleep_bat_minutes = (normalized_bat_seconds + 59) / 60;
  if (sleep_bat_minutes == 0) {
    sleep_bat_minutes = 1;
  }
  prefs.putUShort("sleep_bat_min", sleep_bat_minutes);

  if (!BatchedNvsWrite::finish(prefs)) {
    Serial.println("ConfigManager: Display NVS transaction failed");
    return false;
  }

  // Update the local copy.
  config.display_brightness = brightness;
  config.display_rotated_180 = rotate_180;
  config.display_rotation_quarters = rotation_quarters;
  config.display_rotation_mode = rotation_mode;
  config.wake_mode_mains = wake_mode_mains;
  config.wake_mode_battery = wake_mode_battery;
  config.auto_sleep_enabled = sleep_enabled;
  config.auto_sleep_seconds = normalized_sleep_seconds;
  config.auto_sleep_battery_enabled = sleep_battery_enabled;
  config.auto_sleep_battery_seconds = normalized_bat_seconds;
  apply_device_capability_limits(config);
  runtime_rotation_dirty = false;

  Serial.println("✓ ConfigManager: Display settings saved");
  return true;
}

bool ConfigManager::saveScreensaverTimeout(bool enabled, uint16_t seconds) {
  const uint16_t normalized_seconds = normalize_sleep_seconds(seconds);
#if defined(DEVICE_ESP32_S3_RGB_480)
  if (config.auto_screensaver_enabled == enabled &&
      config.auto_screensaver_seconds == normalized_seconds) {
    return true;
  }
#endif
  Device::ScopedStorageWrite storage_write(
      BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open screensaver preferences");
    return false;
  }
  prefs.putBool("ss_auto_en", enabled);
  prefs.putUShort("ss_auto_sec", normalized_seconds);
  if (!BatchedNvsWrite::finish(prefs)) return false;

  config.auto_screensaver_enabled = enabled;
  config.auto_screensaver_seconds = normalized_seconds;
  return true;
}

// Back to Home after the time without a touch (#163), stored like the
// screensaver timeout.
bool ConfigManager::saveHomeReturn(bool enabled, uint16_t seconds) {
  const uint16_t normalized_seconds = normalize_sleep_seconds(seconds);
  if (config.home_return_enabled == enabled && config.home_return_seconds == normalized_seconds) {
    return true;
  }
  Device::ScopedStorageWrite storage_write(BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open Home return preferences");
    return false;
  }
  prefs.putBool("home_ret_en", enabled);
  prefs.putUShort("home_ret_sec", normalized_seconds);
  if (!BatchedNvsWrite::finish(prefs)) return false;

  config.home_return_enabled = enabled;
  config.home_return_seconds = normalized_seconds;
  return true;
}

// An open popup closes after the time without a touch (user 2026-12-16),
// stored like Back to Home.
bool ConfigManager::savePopupClose(bool enabled, uint16_t seconds) {
  const uint16_t normalized_seconds = normalize_sleep_seconds(seconds);
  if (config.popup_close_enabled == enabled && config.popup_close_seconds == normalized_seconds) {
    return true;
  }
  Device::ScopedStorageWrite storage_write(BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open popup close preferences");
    return false;
  }
  prefs.putBool("popup_cl_en", enabled);
  prefs.putUShort("popup_cl_sec", normalized_seconds);
  if (!BatchedNvsWrite::finish(prefs)) return false;

  config.popup_close_enabled = enabled;
  config.popup_close_seconds = normalized_seconds;
  return true;
}

bool ConfigManager::saveNight(const night_mode::Settings& night) {
  const night_mode::Settings normalized = normalized_night(night);
  if (night_mode::same(config.night, normalized)) return true;
  Device::ScopedStorageWrite storage_write(BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open night mode preferences");
    return false;
  }
  put_night(prefs, normalized);
  if (!BatchedNvsWrite::finish(prefs)) return false;
  config.night = normalized;
  return true;
}

// One switch, mostly of the head bar (gear, time, overview): stored at once.
static bool saveHeadSwitch(bool& field, const char* key, bool enabled) {
  if (field == enabled) return true;
  Device::ScopedStorageWrite storage_write(BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.printf("ConfigManager: Failed to open preferences for %s\n", key);
    return false;
  }
  const bool written = prefs.putBool(key, enabled) == sizeof(uint8_t);
  const bool committed = BatchedNvsWrite::finish(prefs);
  if (!written || !committed) return false;
  field = enabled;
  return true;
}

void ConfigManager::applySettingsParking(uint8_t layout) {
  config.settings_tile_hidden = layout < 3 && ((config.settings_parked >> layout) & 1);
  // Parked: the swipe reaches Settings (swipe_gestures.h).
  if (config.settings_tile_hidden) config.settings_swipe_enabled = true;
  swipe_gestures::normalize(config);
}

bool ConfigManager::saveHeadGear(bool enabled) { return saveHeadSwitch(config.head_gear, "head_gear", enabled); }

bool ConfigManager::saveHeadClock(bool enabled) { return saveHeadSwitch(config.head_clock, "head_clock", enabled); }

bool ConfigManager::saveHeadOverview(bool enabled) {
  return saveHeadSwitch(config.head_overview, "head_overview", enabled);
}

bool ConfigManager::saveHeadMessages(bool enabled) {
  return saveHeadSwitch(config.head_messages, "head_messages", enabled);
}

bool ConfigManager::saveHeadTimers(bool enabled) { return saveHeadSwitch(config.head_timers, "head_timers", enabled); }

bool ConfigManager::saveHeadMicDot(bool enabled) {
  return saveHeadSwitch(config.head_mic_dot, "head_mic_dot", enabled);
}

bool ConfigManager::savePageSlide(bool enabled) { return saveHeadSwitch(config.page_slide, "page_follow", enabled); }

bool ConfigManager::saveHaSetup(bool enabled) { return saveHeadSwitch(config.ha_setup, "ha_setup", enabled); }

// At most size - 1 bytes, never cutting a UTF-8 character.
static void copy_utf8(const String& src, char* dst, size_t size) {
  size_t length = src.length() < size - 1 ? src.length() : size - 1;
  while (length > 0 && length < src.length() && (static_cast<uint8_t>(src[length]) & 0xC0) == 0x80) --length;
  memcpy(dst, src.c_str(), length);
  dst[length] = '\0';
}

bool ConfigManager::saveHomeHead(const String& title, const String& icon) {
  char new_title[sizeof(config.head_title)];
  char new_icon[sizeof(config.head_icon)];
  copy_utf8(title, new_title, sizeof(new_title));
  copy_utf8(icon, new_icon, sizeof(new_icon));
  if (strcmp(new_title, config.head_title) == 0 && strcmp(new_icon, config.head_icon) == 0) return true;
  Device::ScopedStorageWrite storage_write(BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open preferences for the home head");
    return false;
  }
  const bool written = prefs.putString("head_title", new_title) == strlen(new_title) &&
                       prefs.putString("head_icon", new_icon) == strlen(new_icon);
  const bool committed = BatchedNvsWrite::finish(prefs);
  if (!written || !committed) return false;
  memcpy(config.head_title, new_title, sizeof(new_title));
  memcpy(config.head_icon, new_icon, sizeof(new_icon));
  return true;
}

bool ConfigManager::saveRadarSource(const String& url) {
  char value[sizeof(config.radar_source)];
  copy_utf8(url, value, sizeof(value));
  if (strcmp(value, config.radar_source) == 0) return true;
  Device::ScopedStorageWrite storage_write(BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open preferences for the radar source");
    return false;
  }
  const bool written = prefs.putString("radar_source", value) == strlen(value);
  const bool committed = BatchedNvsWrite::finish(prefs);
  if (!written || !committed) return false;
  memcpy(config.radar_source, value, sizeof(value));
  return true;
}

bool ConfigManager::saveTileBorders(bool enabled) {
#if defined(DEVICE_ESP32_S3_RGB_480)
  if (config.tile_borders == enabled) return true;
#endif
  Device::ScopedStorageWrite storage_write(
      BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open tile border preferences");
    return false;
  }
  prefs.putBool("tile_border", enabled);
  if (!BatchedNvsWrite::finish(prefs)) return false;

  config.tile_borders = enabled;
  return true;
}

bool ConfigManager::saveLayout(uint8_t layout) {
  if (layout > 2) return false;
#if defined(DEVICE_ESP32_S3_RGB_480)
  if (config.layout == layout) return true;
#endif
  Device::ScopedStorageWrite storage_write(
      BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open layout preferences");
    return false;
  }
  prefs.putUChar("layout", layout);
  if (!BatchedNvsWrite::finish(prefs)) return false;

  config.layout = layout;
  return true;
}

bool ConfigManager::saveTheme(uint8_t theme) {
  if (theme > 2) return false;
  if (config.theme == theme) return true;
  Device::ScopedStorageWrite storage_write(
      BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open theme preferences");
    return false;
  }
  prefs.putUChar("theme", theme);
  if (!BatchedNvsWrite::finish(prefs)) return false;

  config.theme = theme;
  return true;
}

bool ConfigManager::saveThemeAutoLast(uint8_t theme) {
  theme = theme == 1 ? 1 : 0;
  if (config.theme_auto_last == theme) return true;
  Device::ScopedStorageWrite storage_write(BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open automatic theme preferences");
    return false;
  }
  const bool written = prefs.putUChar("theme_al", theme) == sizeof(uint8_t);
  const bool committed = BatchedNvsWrite::finish(prefs);
  if (!written || !committed) return false;
  config.theme_auto_last = theme;
  return true;
}

bool ConfigManager::saveTimeZoneRule(const char* rule) {
  if (!rule || strlen(rule) >= sizeof(config.timezone_rule)) return false;
  if (strcmp(config.timezone_rule, rule) == 0) return false;
  Device::ScopedStorageWrite storage_write(BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open time zone rule preferences");
    return false;
  }
  const bool written = prefs.putString("tz_rule", rule) == strlen(rule);
  const bool committed = BatchedNvsWrite::finish(prefs);
  if (!written || !committed) return false;
  strncpy(config.timezone_rule, rule, sizeof(config.timezone_rule) - 1);
  config.timezone_rule[sizeof(config.timezone_rule) - 1] = '\0';
  return true;
}

bool ConfigManager::saveEthernetEnabled(bool enabled) {
#if defined(DEVICE_ESP32_S3_RGB_480)
  if (config.ethernet_enabled == enabled) return true;
#endif
  Device::ScopedStorageWrite storage_write(
      BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open network mode preferences");
    return false;
  }
  prefs.putBool("eth_mode", enabled);
  if (!BatchedNvsWrite::finish(prefs)) return false;

  config.ethernet_enabled = enabled;
  return true;
}

bool ConfigManager::saveScreensaverBrightness(uint8_t brightness_pct) {
  if (brightness_pct < Device::kConfiguredBrightnessPercentMin) {
    brightness_pct = Device::kConfiguredBrightnessPercentMin;
  } else if (brightness_pct > kScreensaverBrightnessPctMax) {
    brightness_pct = kScreensaverBrightnessPctMax;
  }

#if defined(DEVICE_ESP32_S3_RGB_480)
  if (config.screensaver_brightness_pct == brightness_pct) return true;
#endif
  Device::ScopedStorageWrite storage_write(
      BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Could not save screensaver brightness");
    return false;
  }
  prefs.putUChar("ss_bright", brightness_pct);
  if (!BatchedNvsWrite::finish(prefs)) return false;

  config.screensaver_brightness_pct = brightness_pct;
  return true;
}

bool ConfigManager::saveStaticAddressingEnabled(bool enabled) {
#if defined(DEVICE_ESP32_S3_RGB_480)
  if (config.wifi_static_enabled == enabled) return true;
#endif
  Device::ScopedStorageWrite storage_write(
      BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open IP mode preferences");
    return false;
  }
  prefs.putBool("net_static", enabled);
  prefs.putBool("wifi_static", enabled);
  prefs.putBool("eth_static", enabled);
  if (!BatchedNvsWrite::finish(prefs)) return false;

  config.wifi_static_enabled = enabled;
  return true;
}

bool ConfigManager::clearStaticAddressing() {
#if defined(DEVICE_ESP32_S3_RGB_480)
  if (!config.wifi_static_enabled && config.wifi_static_ip[0] == '\0' &&
      config.wifi_gateway[0] == '\0' && config.wifi_subnet[0] == '\0' &&
      config.wifi_dns[0] == '\0') {
    return true;
  }
#endif
  Device::ScopedStorageWrite storage_write(
      BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;
  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("ConfigManager: Failed to open DHCP preferences");
    return false;
  }
  prefs.putBool("net_static", false);
  prefs.putBool("wifi_static", false);
  prefs.putString("wifi_ip", "");
  prefs.putString("wifi_gw", "");
  prefs.putString("wifi_subnet", "");
  prefs.putString("wifi_dns", "");
  prefs.putBool("eth_static", false);
  prefs.putString("eth_ip", "");
  prefs.putString("eth_gw", "");
  prefs.putString("eth_subnet", "");
  prefs.putString("eth_dns", "");
  if (!BatchedNvsWrite::finish(prefs)) return false;

  config.wifi_static_enabled = false;
  config.wifi_static_ip[0] = '\0';
  config.wifi_gateway[0] = '\0';
  config.wifi_subnet[0] = '\0';
  config.wifi_dns[0] = '\0';
  return true;
}

void ConfigManager::clear() {
  Device::ScopedStorageWrite storage_write(
      BatchedNvsWrite::kNeedsDisplayGuard);
  BatchedNvsWrite::Preferences prefs;

  if (!prefs.begin(PREF_NAMESPACE, false)) {
    Serial.println("⚠️ ConfigManager: Failed to open preferences");
    return;
  }

  prefs.clear();
  if (!BatchedNvsWrite::finish(prefs)) {
    Serial.println("ConfigManager: Could not erase NVS");
    return;
  }

  memset(&config, 0, sizeof(config));
  config.configured = false;
  config.mqtt_port = 1883;
  strncpy(config.mqtt_base_topic, "hometiles", CONFIG_MQTT_BASE_MAX - 1);
  strncpy(config.ha_prefix, "ha/statestream", CONFIG_HA_PREFIX_MAX - 1);
  set_language_code(config.language, sizeof(config.language), "en");
  set_timezone_code(config.timezone, sizeof(config.timezone), "berlin");
  config.global_time_format = clock_tile::TIME_FORMAT_AUTO;
  config.global_date_format = clock_tile::DATE_FORMAT_AUTO;
  config.week_start = calendar_model::kWeekStartAuto;
  config.display_brightness = 200;
  config.screensaver_brightness_pct = kScreensaverBrightnessPctDefault;
  config.tile_borders = true;
  config.layout = 0;
  config.head_gear = false;
  config.head_clock = true;
  config.head_overview = true;
  config.head_messages = true;
  config.head_timers = true;
  config.head_mic_dot = true;
  config.night = night_mode::kDefaults;
  config.page_slide = true;
  config.ha_setup = false;
  config.theme = 0;
  config.theme_auto_last = 0;
  config.display_rotated_180 = false;
  config.display_rotation_quarters = Device::kRotationDefault;
  config.display_rotation_mode = kDisplayRotationNormal;
  config.status_time_font_size = 48;
  config.wifi_static_enabled = false;
  boot_static_enabled = false;
  config.status_date_font_size = 24;
  config.settings_pin_enabled = false;
  config.settings_tile_hidden = false;
  config.settings_parked = 0;
  // New panels: Settings from the top, one level up from the bottom
  // (swipe_gestures.h).
  config.settings_swipe_enabled = true;
  config.settings_reveal_edge = swipe_gestures::kDefaultSettingsEdge;
  config.home_swipe_edge = swipe_gestures::kEdgeOff;
  config.back_swipe_edge = swipe_gestures::kDefaultBackEdge;
  config.screensaver_swipe_edge = swipe_gestures::kEdgeOff;
  pin_access::clearCredential(config.settings_pin_salt,
                              config.settings_pin_hash);
  clear_settings_tile_snapshot(config);
  runtime_rotation_dirty = false;

  Serial.println("✓ ConfigManager: Configuration deleted");
}

void ConfigManager::setRuntimeDisplayRotation(bool rotate_180) {
#if defined(DEVICE_ESP32_S3_RGB_480)
  const uint8_t previous_quarters = config.display_rotation_quarters;
  const uint8_t previous_mode = config.display_rotation_mode;
  const bool previous_rotated = config.display_rotated_180;
#endif
  config.display_rotated_180 = rotate_180;
  config.display_rotation_quarters = rotation_quarters_from_legacy(rotate_180);
  config.display_rotation_mode = rotate_180 ? kDisplayRotationFlipped : kDisplayRotationNormal;
  apply_device_capability_limits(config);
#if defined(DEVICE_ESP32_S3_RGB_480)
  runtime_rotation_dirty = runtime_rotation_dirty ||
      previous_quarters != config.display_rotation_quarters ||
      previous_mode != config.display_rotation_mode ||
      previous_rotated != config.display_rotated_180;
#endif
}

bool ConfigManager::verifySettingsPin(const char* pin) const {
  if (!config.settings_pin_enabled) return true;
  return pin_access::isRecoveryPin(pin) ||
         pin_access::verifyCredential(pin, config.settings_pin_salt,
                                      config.settings_pin_hash);
}

bool ConfigManager::getSettingsPin(String& out) const {
  out = "";
  if (!config.settings_pin_enabled) return false;
  const String stored_pin(config.settings_pin_value);
  if (!pin_access::isValidUserPin(stored_pin) ||
      !pin_access::verifyCredential(stored_pin.c_str(),
                                    config.settings_pin_salt,
                                    config.settings_pin_hash)) {
    return false;
  }
  out = stored_pin;
  return true;
}

void ConfigManager::setRuntimeDisplayRotationQuarters(uint8_t rotation_quarters) {
#if defined(DEVICE_ESP32_S3_RGB_480)
  const uint8_t previous_quarters = config.display_rotation_quarters;
  const uint8_t previous_mode = config.display_rotation_mode;
  const bool previous_rotated = config.display_rotated_180;
#endif
  config.display_rotation_quarters = normalize_rotation_quarters(rotation_quarters);
  config.display_rotated_180 = (config.display_rotation_quarters == Device::kRotationFlipped);
  if (config.display_rotation_mode != kDisplayRotationAuto) {
    config.display_rotation_mode =
        config.display_rotated_180 ? kDisplayRotationFlipped : kDisplayRotationNormal;
  }
  apply_device_capability_limits(config);
#if defined(DEVICE_ESP32_S3_RGB_480)
  runtime_rotation_dirty = runtime_rotation_dirty ||
      previous_quarters != config.display_rotation_quarters ||
      previous_mode != config.display_rotation_mode ||
      previous_rotated != config.display_rotated_180;
#endif
}
