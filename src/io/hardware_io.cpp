#include "src/io/hardware_io.h"

#include <ArduinoJson.h>
#include <FS.h>
#include <Preferences.h>
#include <cmath>
#include <cstring>
#include <strings.h>
#include <driver/gpio.h>

#include "src/core/config/config_manager.h"
#include "src/core/i18n/i18n.h"
#include "src/devices/device.h"
#include "src/io/dht_reader.h"
#include "src/io/hardware_inputs.h"
#include "src/io/led_strip.h"
#include "src/network/bridge/ha_bridge_config.h"
#include "src/network/mqtt/mqtt_topics.h"
#include "src/network/network_manager.h"
#include "src/ui/tabs/tiles/tab_tiles_unified.h"

namespace {

constexpr char kConfigDir[] = "/_hardware_io";
constexpr char kConfigPath[] = "/_hardware_io/config_v1.json";
constexpr char kConfigTmpPath[] = "/_hardware_io/config_v1.json.tmp";
constexpr char kConfigBackupPath[] = "/_hardware_io/config_v1.json.bak";
constexpr uint16_t kConfigVersion = 1;
constexpr size_t kMaxConfigBytes = 12U * 1024U;
constexpr uint32_t kTemperatureConversionMs = 800;
constexpr uint32_t kTemperatureSampleMs = 3000;
constexpr uint32_t kTemperatureRetryMs = 3000;
constexpr uint32_t kStateRepublishMs = 60000;
// A DHT is asked every 5 s. Single failed answers happen; the third in a row
// makes its values unavailable.
constexpr uint32_t kDhtSampleMs = 5000;
constexpr uint8_t kDhtFailuresShown = 3;
// An LED strip's color, brightness, effect and speed are kept 5 s after the
// last change, for its start after a restart.
constexpr uint32_t kLightSaveMs = 5000;
constexpr char kLightPrefs[] = "io_light";
constexpr size_t kPayloadBytes = 224;
// The chips of led_effects::Model, as the page and the file name them.
constexpr const char* kStripModels[] = {"ws2812b", "ws2811", "sk6812"};

bool replace_file_atomically(fs::FS& fs) {
  if (!fs.exists(kConfigTmpPath)) return false;
  if (fs.exists(kConfigBackupPath)) fs.remove(kConfigBackupPath);
  if (fs.exists(kConfigPath) && !fs.rename(kConfigPath, kConfigBackupPath)) {
    return false;
  }
  if (fs.rename(kConfigTmpPath, kConfigPath)) {
    if (fs.exists(kConfigBackupPath)) fs.remove(kConfigBackupPath);
    return true;
  }
  if (fs.exists(kConfigBackupPath) && !fs.exists(kConfigPath)) {
    fs.rename(kConfigBackupPath, kConfigPath);
  }
  return false;
}

const char* type_name(HardwareIoType type) {
  switch (type) {
    case HardwareIoType::Temperature: return "temperature";
    case HardwareIoType::Button: return "button";
    case HardwareIoType::Encoder: return "encoder";
    case HardwareIoType::Dht: return "dht";
    case HardwareIoType::Humidity: return "humidity";
    case HardwareIoType::LedStrip: return "led";
    case HardwareIoType::Relay: break;
  }
  return "relay";
}

// Every firmware and Bridge knows relays and temperatures. A DHT's
// temperature is announced as one; the newer types travel in local_devices.
bool is_original(HardwareIoType type) {
  return type == HardwareIoType::Relay || type == HardwareIoType::Temperature;
}
bool announced_first(HardwareIoType type) {
  return is_original(type) || type == HardwareIoType::Dht;
}
bool takes_commands(HardwareIoType type) {
  return type == HardwareIoType::Relay || type == HardwareIoType::LedStrip;
}
bool is_temperature(HardwareIoType type) {
  return type == HardwareIoType::Temperature || type == HardwareIoType::Dht;
}

// Buttons and encoders: events, no state.
bool is_input(HardwareIoType type) {
  return type == HardwareIoType::Button || type == HardwareIoType::Encoder;
}

// The entity ID's domain on the panel and in Home Assistant.
const char* entity_domain(HardwareIoType type) {
  if (is_input(type)) return "event.";
  if (type == HardwareIoType::Relay) return "switch.";
  return type == HardwareIoType::LedStrip ? "light." : "sensor.";
}

// A DHT's two sensors differ by the end of their entity ID.
const char* entity_suffix(HardwareIoType type) {
  if (type == HardwareIoType::Dht) return "_temperature";
  return type == HardwareIoType::Humidity ? "_humidity" : "";
}

// The name on tiles and in Home Assistant: a DHT's two sensors carry the
// words the panel already has for them.
String channel_title(const HardwareIoChannelConfig& config) {
  if (config.type != HardwareIoType::Dht && config.type != HardwareIoType::Humidity) return config.name;
  const i18n::Strings& text = i18n::strings(configManager.getConfig().language);
  String title(config.name);
  title += ' ';
  title += config.type == HardwareIoType::Dht ? text.admin_io_temperature : text.tile_icon_color_preset_humidity;
  return title;
}

const char* channel_unit(HardwareIoType type) {
  if (is_temperature(type)) return "°C";
  return type == HardwareIoType::Humidity ? "%" : "";
}

bool parse_type(const char* raw, HardwareIoType& out) {
  if (!raw) return false;
  if (strcasecmp(raw, "relay") == 0 || strcasecmp(raw, "switch") == 0) {
    out = HardwareIoType::Relay;
    return true;
  }
  if (strcasecmp(raw, "temperature") == 0 ||
      strcasecmp(raw, "ds18b20") == 0) {
    out = HardwareIoType::Temperature;
    return true;
  }
  if (strcasecmp(raw, "button") == 0) {
    out = HardwareIoType::Button;
    return true;
  }
  if (strcasecmp(raw, "encoder") == 0) {
    out = HardwareIoType::Encoder;
    return true;
  }
  if (strcasecmp(raw, "dht") == 0) {
    out = HardwareIoType::Dht;
    return true;
  }
  if (strcasecmp(raw, "led") == 0) {
    out = HardwareIoType::LedStrip;
    return true;
  }
  return false;
}

const char* default_hardware_variant() {
  const char* variant = Device::profile().hardware_io.default_variant;
  return variant && *variant ? variant : "standard";
}

bool pin_supports_type(const Device::HardwareIoPinOption& option,
                       HardwareIoType type) {
  // A pin offered for a 1-Wire sensor is a free header pin that reads and
  // writes, so it takes a button or an encoder as well; a relay's own pin
  // (switch only) does not.
  const uint8_t wanted = type == HardwareIoType::Relay
                             ? Device::kHardwareIoPinSwitch
                             : Device::kHardwareIoPinTemperature;
  return (option.capabilities & wanted) != 0;
}

bool pin_matches_variant(const Device::HardwareIoPinOption& option,
                         const String& board_variant) {
  return !option.required_variant || !*option.required_variant ||
         board_variant.equalsIgnoreCase(option.required_variant);
}

bool valid_hardware_variant(const String& board_variant) {
  if (board_variant.equalsIgnoreCase(default_hardware_variant())) return true;
  const Device::HardwareIoProfile& profile = Device::profile().hardware_io;
  for (uint8_t i = 0; i < profile.pin_count; ++i) {
    const char* required = profile.pin_options[i].required_variant;
    if (required && *required && board_variant.equalsIgnoreCase(required)) {
      return true;
    }
  }
  return false;
}

const Device::HardwareIoPinOption* find_pin_option(
    int gpio, HardwareIoType type, const String& board_variant) {
  const Device::HardwareIoProfile& profile = Device::profile().hardware_io;
  for (uint8_t i = 0; i < profile.pin_count; ++i) {
    const Device::HardwareIoPinOption& option = profile.pin_options[i];
    if (option.gpio == gpio && pin_supports_type(option, type) &&
        pin_matches_variant(option, board_variant)) {
      return &option;
    }
  }
  return nullptr;
}

bool valid_id(const String& id) {
  if (!id.length() || id.length() > 32) return false;
  const char first = id.charAt(0);
  if (!((first >= 'a' && first <= 'z') || (first >= '0' && first <= '9'))) {
    return false;
  }
  for (size_t i = 0; i < id.length(); ++i) {
    const char c = id.charAt(i);
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_')) {
      return false;
    }
  }
  return true;
}

void append_json_escaped(String& out, const String& value) {
  for (size_t i = 0; i < value.length(); ++i) {
    const char c = value.charAt(i);
    switch (c) {
      case '\\': out += "\\\\"; break;
      case '"': out += "\\\""; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default: out += c; break;
    }
  }
}

uint8_t one_wire_crc8(const uint8_t* data, size_t length) {
  uint8_t crc = 0;
  while (length--) {
    uint8_t in_byte = *data++;
    for (uint8_t i = 0; i < 8; ++i) {
      const uint8_t mix = (crc ^ in_byte) & 0x01;
      crc >>= 1;
      if (mix) crc ^= 0x8C;
      in_byte >>= 1;
    }
  }
  return crc;
}

inline void one_wire_release(gpio_num_t pin) {
  gpio_set_level(pin, 1);
}

inline void one_wire_low(gpio_num_t pin) {
  gpio_set_level(pin, 0);
}

bool one_wire_reset(gpio_num_t pin) {
  one_wire_release(pin);
  delayMicroseconds(5);
  one_wire_low(pin);
  delayMicroseconds(480);
  // The long reset-low phase needs no interrupt lock. Protect only the narrow
  // presence window so display/network work is not blocked for over 500 us.
  noInterrupts();
  one_wire_release(pin);
  delayMicroseconds(70);
  const bool present = gpio_get_level(pin) == 0;
  interrupts();
  delayMicroseconds(410);
  // DATA must return high after the presence pulse. A bus shorted to ground
  // would otherwise look like a sensor and produce a zero scratchpad with a
  // valid CRC.
  const bool released = gpio_get_level(pin) != 0;
  return present && released;
}

void one_wire_write_bit(gpio_num_t pin, bool value) {
  noInterrupts();
  one_wire_low(pin);
  if (value) {
    delayMicroseconds(6);
    one_wire_release(pin);
    delayMicroseconds(64);
  } else {
    delayMicroseconds(60);
    one_wire_release(pin);
    delayMicroseconds(10);
  }
  interrupts();
}

bool one_wire_read_bit(gpio_num_t pin) {
  noInterrupts();
  one_wire_low(pin);
  delayMicroseconds(3);
  one_wire_release(pin);
  delayMicroseconds(10);
  const bool value = gpio_get_level(pin) != 0;
  interrupts();
  delayMicroseconds(53);
  return value;
}

void one_wire_write_byte(gpio_num_t pin, uint8_t value) {
  for (uint8_t i = 0; i < 8; ++i) {
    one_wire_write_bit(pin, (value & 0x01U) != 0);
    value >>= 1;
  }
}

uint8_t one_wire_read_byte(gpio_num_t pin) {
  uint8_t value = 0;
  for (uint8_t i = 0; i < 8; ++i) {
    if (one_wire_read_bit(pin)) value |= static_cast<uint8_t>(1U << i);
  }
  return value;
}

void configure_one_wire_pin(int gpio) {
  const gpio_num_t pin = static_cast<gpio_num_t>(gpio);
  gpio_config_t config{};
  config.pin_bit_mask = 1ULL << gpio;
  config.mode = GPIO_MODE_INPUT_OUTPUT_OD;
  config.pull_up_en = GPIO_PULLUP_DISABLE;
  config.pull_down_en = GPIO_PULLDOWN_DISABLE;
  config.intr_type = GPIO_INTR_DISABLE;
  gpio_config(&config);
  one_wire_release(pin);
}

String local_ascii_slug(const char* value) {
  String slug;
  slug.reserve(value ? strlen(value) : 0);
  bool separator_pending = false;
  for (const unsigned char* p =
           reinterpret_cast<const unsigned char*>(value);
       p && *p; ++p) {
    char c = static_cast<char>(*p);
    if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    const bool valid = (c >= 'a' && c <= 'z') ||
                       (c >= '0' && c <= '9');
    if (!valid) {
      separator_pending = slug.length() > 0;
      continue;
    }
    if (separator_pending) slug += '_';
    separator_pending = false;
    slug += c;
  }
  return slug;
}

String local_model_slug() {
  String slug = local_ascii_slug(Device::profile().key);
  if (!slug.length()) slug = local_ascii_slug(Device::displayName());
  if (!slug.length()) slug = "panel";
  return slug;
}

String legacy_model_slug() {
  String slug = local_ascii_slug(Device::displayName());
  if (!slug.length()) slug = local_model_slug();
  return slug;
}

String local_device_slug() {
  return local_model_slug();
}

String local_entity_name_slug(const HardwareIoChannelConfig& config) {
  String slug = local_ascii_slug(config.name.c_str());
  // The hidden channel ID remains the deterministic fallback for names that
  // contain no ASCII characters. It also keeps the entity usable while an
  // empty name is being corrected by the configuration parser.
  if (!slug.length()) slug = config.id;
  return slug;
}

String make_local_entity_id(const HardwareIoChannelConfig& config) {
  String entity(entity_domain(config.type));
  entity += local_device_slug();
  entity += '_';
  entity += local_entity_name_slug(config);
  entity += entity_suffix(config.type);
  return entity;
}

String make_legacy_name_local_entity_id(
    const HardwareIoChannelConfig& config) {
  if (!is_original(config.type)) return String();
  String entity(entity_domain(config.type));
  entity += legacy_model_slug();
  entity += '_';
  entity += local_entity_name_slug(config);
  return entity;
}

String make_legacy_channel_local_entity_id(
    const HardwareIoChannelConfig& config) {
  if (!is_original(config.type)) return String();
  String entity(entity_domain(config.type));
  entity += legacy_model_slug();
  entity += '_';
  entity += config.id;
  return entity;
}

void update_local_entity_grids(const String& entity_id, const char* payload) {
  if (!entity_id.length() || !payload) return;
  tiles_update_sensor_by_entity(GridType::TAB0, entity_id.c_str(), payload);
  tiles_update_sensor_by_entity(GridType::TAB1, entity_id.c_str(), payload);
  tiles_update_sensor_by_entity(GridType::TAB2, entity_id.c_str(), payload);
  tiles_update_sensor_by_entity(GridType::SCREENSAVER, entity_id.c_str(), payload);
}

}  // namespace

HardwareIoManager hardwareIo;

HardwareIoManager::HardwareIoManager() {
  reset();
}

const Device::HardwareIoPinOption* HardwareIoManager::pinOptions(
    size_t& count) {
  const Device::HardwareIoProfile& profile = Device::profile().hardware_io;
  count = profile.pin_count;
  return profile.pin_options;
}

String HardwareIoManager::localEntityId(uint8_t index) const {
  if (index >= channel_count_) return String();
  if (runtime_[index].local_entity_id.length()) {
    return runtime_[index].local_entity_id;
  }
  return make_local_entity_id(channels_[index]);
}

bool HardwareIoManager::localEntityInfo(uint8_t index, String& entity_id,
                                        String& name,
                                        HardwareIoType& type) const {
  if (index >= channel_count_) return false;
  entity_id = localEntityId(index);
  name = channel_title(channels_[index]);
  type = channels_[index].type;
  return entity_id.length() > 0;
}

bool HardwareIoManager::isLocalEntityId(const char* entity_id) const {
  if (!entity_id || !*entity_id) return false;
  // A visible, device-specific ID always wins over compatibility aliases.
  for (uint8_t i = 0; i < channel_count_; ++i) {
    if (runtime_[i].local_entity_id.length()) {
      if (runtime_[i].local_entity_id.equalsIgnoreCase(entity_id)) return true;
    } else if (make_local_entity_id(channels_[i]).equalsIgnoreCase(entity_id)) {
      return true;
    }
  }
  for (uint8_t i = 0; i < channel_count_; ++i) {
    if (make_legacy_name_local_entity_id(channels_[i]).equalsIgnoreCase(
            entity_id)) {
      return true;
    }
  }
  for (uint8_t i = 0; i < channel_count_; ++i) {
    if (make_legacy_channel_local_entity_id(channels_[i]).equalsIgnoreCase(
            entity_id)) {
      return true;
    }
  }
  return false;
}

bool HardwareIoManager::handleLocalEntityCommand(const char* entity_id,
                                                  const char* action) {
  if (!entity_id || !*entity_id) return false;
  int8_t matched_index = -1;
  // Prefer the visible ID. This prevents a legacy alias from claiming the
  // name-derived ID of another channel after an upgrade.
  for (uint8_t i = 0; i < channel_count_; ++i) {
    if (localEntityId(i).equalsIgnoreCase(entity_id)) {
      matched_index = static_cast<int8_t>(i);
      break;
    }
  }
  if (matched_index < 0) {
    for (uint8_t i = 0; i < channel_count_; ++i) {
      if (make_legacy_name_local_entity_id(channels_[i]).equalsIgnoreCase(
              entity_id)) {
        matched_index = static_cast<int8_t>(i);
        break;
      }
    }
  }
  if (matched_index < 0) {
    for (uint8_t i = 0; i < channel_count_; ++i) {
      if (make_legacy_channel_local_entity_id(channels_[i]).equalsIgnoreCase(
              entity_id)) {
        matched_index = static_cast<int8_t>(i);
        break;
      }
    }
  }
  if (matched_index < 0) return false;

  const uint8_t index = static_cast<uint8_t>(matched_index);
  if (channels_[index].type == HardwareIoType::LedStrip) {
    String command = action && *action ? String(action) : String("toggle");
    command.trim();
    command.toLowerCase();
    led_effects::Light light = runtime_[index].light;
    light.on = command == "toggle" ? !light.on : command == "on" || command == "1" || command == "true";
    setLight(index, light);
    return true;
  }
  if (channels_[index].type != HardwareIoType::Relay) {
    Serial.printf("[HardwareIO] Local sensor entity is not switchable: %s\n",
                  entity_id);
    return true;
  }

  String command = action && *action ? String(action) : String("toggle");
  command.trim();
  command.toLowerCase();
  bool state = runtime_[index].relay_state;
  if (command == "toggle") {
    state = !state;
  } else if (command == "on" || command == "1" || command == "true") {
    state = true;
  } else if (command == "off" || command == "0" || command == "false") {
    state = false;
  } else {
    Serial.printf("[HardwareIO] Invalid local relay command for %s\n",
                  entity_id);
    return true;
  }
  applyRelay(index, state, true);
  Serial.printf("[HardwareIO] Local relay '%s' -> %s\n",
                entity_id, state ? "ON" : "OFF");
  return true;
}

void HardwareIoManager::reset() {
  channel_count_ = 0;
  service_cursor_ = 0;
  stale_state_topic_count_ = 0;
  stale_state_retry_ms_ = 0;
  board_variant_ = default_hardware_variant();
  for (uint8_t i = 0; i < kHardwareIoMaxChannels; ++i) {
    channels_[i] = HardwareIoChannelConfig{};
    runtime_[i] = RuntimeChannel{};
    stale_state_topics_[i] = "";
  }
}

bool HardwareIoManager::parseDocument(
    const String& json, HardwareIoChannelConfig* out_channels,
    uint8_t& out_count, String& out_board_variant,
    String& error, bool allow_missing_names) const {
  out_count = 0;
  out_board_variant = default_hardware_variant();
  if (!json.length() || json.length() > kMaxConfigBytes) {
    error = "Invalid configuration size";
    return false;
  }

  JsonDocument doc;
  const DeserializationError parse_error = deserializeJson(doc, json);
  if (parse_error) {
    error = String("Invalid JSON: ") + parse_error.c_str();
    return false;
  }
  out_board_variant = String(doc["board_variant"] |
                             default_hardware_variant());
  out_board_variant.trim();
  out_board_variant.toLowerCase();
  if (!out_board_variant.length()) {
    out_board_variant = default_hardware_variant();
  }
  if (!valid_hardware_variant(out_board_variant)) {
    if (!allow_missing_names) {
      error = "Unknown hardware variant";
      return false;
    }
    // A stored file (the lenient load) may name a variant this firmware no
    // longer has: the GS-T3E tied each relay to its own variant until issue
    // #93. Its channels are checked against the default variant below, so
    // only pins that are still offered come back.
    Serial.printf("[HardwareIO] Stored variant '%s' no longer exists, using '%s'\n",
                  out_board_variant.c_str(), default_hardware_variant());
    out_board_variant = default_hardware_variant();
  }
  // The file keeps the newer types in a list of their own ("local_devices"):
  // firmware before v0.9.12 refuses a "channels" list with a type it does not
  // know, and its relays would be gone. "pos" is the order on the page; without
  // it the lists follow each other.
  JsonObjectConst items[kHardwareIoMaxChannels];
  uint8_t item_count = 0;
  for (const char* list : {"channels", "local_devices"}) {
    for (JsonObjectConst item : doc[list].as<JsonArrayConst>()) {
      if (item_count >= kHardwareIoMaxChannels) {
        error = "Too many channels";
        return false;
      }
      const int pos = item["pos"] | 0;
      uint8_t at = item_count++;
      for (; at > 0 && (items[at - 1]["pos"] | 0) > pos; --at) items[at] = items[at - 1];
      items[at] = item;
    }
  }

  uint8_t encoder_count = 0;
  uint8_t dht_count = 0;
  uint8_t strip_count = 0;
  for (uint8_t n = 0; n < item_count; ++n) {
    const JsonObjectConst item = items[n];
    HardwareIoChannelConfig config;
    if (!parse_type(item["type"] | "", config.type)) {
      error = "Unknown channel type";
      return false;
    }
    const JsonVariantConst raw_gpio = item["gpio"];
    if (!raw_gpio.is<int>()) {
      error = "GPIO must be an integer";
      return false;
    }
    const int gpio = raw_gpio.as<int>();
    if (gpio < 0 || gpio > 63) {
      error = "GPIO must be between 0 and 63";
      return false;
    }
    config.gpio = static_cast<int8_t>(gpio);
    config.id = String(item["id"] | "");
    config.id.trim();
    config.id.toLowerCase();
    if (!config.id.length()) {
      config.id = type_name(config.type);
      config.id += "_";
      config.id += String(static_cast<unsigned>(config.gpio));
    }
    if (!valid_id(config.id)) {
      error = "Channel IDs may only contain lowercase letters, numbers and underscores";
      return false;
    }
    config.name = String(item["name"] | "");
    config.name.trim();
    if (!config.name.length()) {
      if (!allow_missing_names) {
        error = "Channel name is required";
        return false;
      }
      config.name = is_temperature(config.type)              ? "Temperature GPIO "
                    : config.type == HardwareIoType::Button    ? "Button GPIO "
                    : config.type == HardwareIoType::Encoder   ? "Encoder GPIO "
                    : config.type == HardwareIoType::LedStrip  ? "LED GPIO "
                                                               : "Switch GPIO ";
      config.name += String(static_cast<unsigned>(config.gpio));
    }
    if (config.name.length() > 48) {
      error = "Channel name is too long";
      return false;
    }
    config.inverted = item["inverted"] | false;
    const String boot_state = String(item["boot_state"] | "off");
    config.boot_on = boot_state.equalsIgnoreCase("on");
    config.precision = static_cast<uint8_t>(
        constrain(item["precision"] | 1, 0, 3));

    if (config.type == HardwareIoType::Button) config.inverted = item["inverted"] | true;
    if (config.type == HardwareIoType::Encoder) {
      const int gpio_b = item["gpio_b"] | -1;
      const int gpio_key = item["gpio_key"] | -1;
      if (gpio_b < 0 || gpio_b > 63 || gpio_key > 63) {
        error = "An encoder needs two GPIOs";
        return false;
      }
      config.gpio_b = static_cast<int8_t>(gpio_b);
      config.gpio_key = static_cast<int8_t>(gpio_key < 0 ? -1 : gpio_key);
      config.reversed = item["reversed"] | false;
      const int counts = item["counts_per_click"] | 4;
      if (counts != 1 && counts != 2 && counts != 4) {
        error = "An encoder has 1, 2 or 4 counts per click";
        return false;
      }
      config.counts_per_click = static_cast<uint8_t>(counts);
      if (++encoder_count > hardware_inputs::kMaxEncoders) {
        error = "Too many encoders";
        return false;
      }
    }
    if (config.type == HardwareIoType::Dht) {
      const int model = item["model"] | 22;
      if (model != 11 && model != 22) {
        error = "A DHT sensor is a DHT11 or a DHT22";
        return false;
      }
      config.model = static_cast<uint8_t>(model);
      if (++dht_count > dht_reader::kMaxSensors) {
        error = "Too many DHT sensors";
        return false;
      }
    }
    if (config.type == HardwareIoType::LedStrip) {
      const char* model = item["model"] | kStripModels[0];
      config.model = 255;
      for (uint8_t m = 0; m < sizeof(kStripModels) / sizeof(kStripModels[0]); ++m) {
        if (strcasecmp(model, kStripModels[m]) == 0) config.model = m;
      }
      const int count = item["count"] | 0;
      const int supply_ma = item["supply_ma"] | 500;
      if (config.model == 255 || count < 1 || count > led_strip::kMaxLeds || supply_ma < 100 ||
          supply_ma > 60000) {
        error = "Invalid LED strip";
        return false;
      }
      config.count = static_cast<uint16_t>(count);
      config.supply_ma = static_cast<uint16_t>(supply_ma);
      if (++strip_count > led_strip::kMaxStrips) {
        error = "Too many LED strips";
        return false;
      }
    }

    const Device::HardwareIoPinOption* pin_option =
        find_pin_option(config.gpio, config.type, out_board_variant);
    const int8_t pins[] = {config.gpio, config.gpio_b, config.gpio_key};
    for (uint8_t p = 0; p < 3; ++p) {
      if (p && pins[p] < 0) continue;
      if (!find_pin_option(pins[p], config.type, out_board_variant)) {
        error = "GPIO ";
        error += String(static_cast<int>(pins[p]));
        error += " is not available for this channel type on ";
        error += Device::displayName();
        return false;
      }
      for (uint8_t q = 0; q < p; ++q) {
        if (pins[q] == pins[p]) {
          error = "A GPIO can only be assigned once";
          return false;
        }
      }
    }
    if (config.type == HardwareIoType::Relay) {
      const Device::HardwareIoOutputLogic logic = pin_option->output_logic;
      if ((logic == Device::HardwareIoOutputLogic::ActiveHigh &&
           config.inverted) ||
          (logic == Device::HardwareIoOutputLogic::ActiveLow &&
           !config.inverted)) {
        error = pin_option->label;
        error += logic == Device::HardwareIoOutputLogic::ActiveLow
                     ? " is fixed active-low"
                     : " is fixed active-high";
        return false;
      }
    }
    for (uint8_t i = 0; i < out_count; ++i) {
      for (const int8_t pin : pins) {
        if (pin >= 0 && (out_channels[i].gpio == pin || out_channels[i].gpio_b == pin ||
                         out_channels[i].gpio_key == pin)) {
          error = "A GPIO can only be assigned once";
          return false;
        }
      }
      if (out_channels[i].id.equalsIgnoreCase(config.id)) {
        error = "Channel IDs must be unique";
        return false;
      }
      // Only visible IDs must be unique. A newly allocated hidden ID may
      // legitimately equal another channel's visible name slug (for example
      // old relay_1 + new switch_1). Ambiguous legacy aliases are suppressed
      // at runtime and must not block an otherwise valid configuration.
      if (make_local_entity_id(out_channels[i]).equalsIgnoreCase(
              make_local_entity_id(config))) {
        error = "Channel names must create unique entity IDs";
        return false;
      }
    }
    // A DHT takes two of the channels, so the list can be full before the last item.
    if (out_count >= kHardwareIoMaxChannels) {
      error = "Too many channels";
      return false;
    }
    out_channels[out_count++] = config;

    // A DHT is two sensors: its humidity follows as a channel of its own.
    if (config.type != HardwareIoType::Dht) continue;
    HardwareIoChannelConfig humidity = config;
    humidity.type = HardwareIoType::Humidity;
    humidity.id += "_humidity";
    if (out_count >= kHardwareIoMaxChannels || !valid_id(humidity.id)) {
      error = out_count >= kHardwareIoMaxChannels ? "Too many channels" : "Channel ID is too long";
      return false;
    }
    for (uint8_t i = 0; i < out_count; ++i) {
      if (out_channels[i].id.equalsIgnoreCase(humidity.id) ||
          make_local_entity_id(out_channels[i]).equalsIgnoreCase(make_local_entity_id(humidity))) {
        error = "Channel names must create unique entity IDs";
        return false;
      }
    }
    out_channels[out_count++] = humidity;
  }
  return true;
}

bool HardwareIoManager::loadPath(const char* path) {
  if (!path || !Device::storageReady()) return false;
  fs::File file = Device::storageFS().open(path, FILE_READ);
  if (!file) return false;
  if (file.size() == 0 || static_cast<size_t>(file.size()) > kMaxConfigBytes) {
    file.close();
    return false;
  }
  String json;
  json.reserve(file.size());
  while (file.available()) json += static_cast<char>(file.read());
  file.close();

  HardwareIoChannelConfig loaded[kHardwareIoMaxChannels];
  uint8_t count = 0;
  String board_variant;
  String error;
  if (!parseDocument(json, loaded, count, board_variant, error, true)) {
    Serial.printf("[HardwareIO] %s invalid: %s\n", path, error.c_str());
    return false;
  }
  channel_count_ = count;
  board_variant_ = board_variant;
  for (uint8_t i = 0; i < count; ++i) channels_[i] = loaded[i];
  return true;
}

bool HardwareIoManager::load() {
  reset();
  if (!Device::storageReady()) return false;
  fs::FS& fs = Device::storageFS();
  if (loadPath(kConfigTmpPath)) {
#if defined(DEVICE_ESP32_S3_RGB_480)
    Device::ScopedStorageWrite storage_write;
#endif
    fs.remove(kConfigPath);
    fs.rename(kConfigTmpPath, kConfigPath);
    Serial.println("[HardwareIO] Restored from .tmp");
    return true;
  }
  if (loadPath(kConfigPath)) return true;
  if (loadPath(kConfigBackupPath)) {
#if defined(DEVICE_ESP32_S3_RGB_480)
    Device::ScopedStorageWrite storage_write;
#endif
    fs.remove(kConfigPath);
    fs.rename(kConfigBackupPath, kConfigPath);
    Serial.println("[HardwareIO] Restored from .bak");
    return true;
  }
  Serial.println("[HardwareIO] No mappings, all GPIOs remain free");
  return false;
}

void HardwareIoManager::stopChannel(const HardwareIoChannelConfig& config, RuntimeChannel& runtime) {
  if (config.gpio < 0 || config.type == HardwareIoType::Humidity) return;  // Its DHT frees the pin.
  if (is_input(config.type)) {
    hardware_inputs::close(runtime.slot);
  } else if (config.type == HardwareIoType::Dht) {
    dht_reader::close(runtime.slot);
  } else if (config.type == HardwareIoType::LedStrip) {
    if (runtime.light_save_ms) saveLight(config, runtime.light);
    led_strip::close(runtime.slot);
  } else {
    const gpio_num_t pin = static_cast<gpio_num_t>(config.gpio);
    if (config.type == HardwareIoType::Relay) {
      gpio_set_level(pin, config.inverted ? 1 : 0);
    } else {
      one_wire_release(pin);
    }
    gpio_set_direction(pin, GPIO_MODE_INPUT);
    gpio_set_pull_mode(pin, GPIO_FLOATING);
  }
  runtime.slot = -1;
}

void HardwareIoManager::stopRuntime() {
  for (uint8_t i = 0; i < channel_count_; ++i) stopChannel(channels_[i], runtime_[i]);
}

void HardwareIoManager::startChannel(uint8_t index, uint32_t now_ms) {
  const HardwareIoChannelConfig& config = channels_[index];
  RuntimeChannel& runtime = runtime_[index];
  const int gpio = static_cast<int>(config.gpio);
  if (config.type == HardwareIoType::Relay) {
    const int level = config.boot_on ? (config.inverted ? 0 : 1) : (config.inverted ? 1 : 0);
    // Set the safe level before enabling output to prevent a startup relay pulse.
    gpio_set_level(static_cast<gpio_num_t>(gpio), level);
    gpio_set_direction(static_cast<gpio_num_t>(gpio), GPIO_MODE_OUTPUT);
    runtime.relay_state = config.boot_on;
    Serial.printf("[HardwareIO] Relay '%s' GPIO %d: %s (active-%s)\n", config.id.c_str(), gpio,
                  config.boot_on ? "ON" : "OFF", config.inverted ? "low" : "high");
    return;
  }
  if (config.type == HardwareIoType::Temperature) {
    configure_one_wire_pin(gpio);
    runtime.next_action_ms = now_ms + 250U + static_cast<uint32_t>(index) * 350U;
    Serial.printf("[HardwareIO] DS18x20 '%s' enabled on GPIO %d\n", config.id.c_str(), gpio);
    return;
  }
  if (config.type == HardwareIoType::Humidity) return;  // Read with its DHT.
  if (config.type == HardwareIoType::Dht) {
    runtime.slot = dht_reader::open(config.gpio, config.model == 11);
    // The sensor needs a second after power-up; several start one by one.
    runtime.next_action_ms = now_ms + 1500U + static_cast<uint32_t>(index) * 400U;
    Serial.printf("[HardwareIO] DHT%u '%s' GPIO %d: %s\n", static_cast<unsigned>(config.model),
                  config.id.c_str(), gpio, runtime.slot < 0 ? "failed" : "enabled");
    return;
  }
  if (config.type == HardwareIoType::LedStrip) {
    runtime.slot = led_strip::open(config.gpio, static_cast<led_effects::Model>(config.model), config.count,
                                   config.supply_ma);
    runtime.light = loadLight(config);
    led_strip::set(runtime.slot, runtime.light);
    Serial.printf("[HardwareIO] LED strip '%s' GPIO %d, %u x %s, %u mA: %s\n", config.id.c_str(), gpio,
                  static_cast<unsigned>(config.count), kStripModels[config.model],
                  static_cast<unsigned>(config.supply_ma), runtime.slot < 0 ? "failed" : "enabled");
    return;
  }
  if (config.type == HardwareIoType::Button) {
    runtime.slot = hardware_inputs::openButton(config.gpio, config.inverted);
    Serial.printf("[HardwareIO] Button '%s' GPIO %d to %s: %s\n", config.id.c_str(), gpio,
                  config.inverted ? "ground" : "3.3 V", runtime.slot < 0 ? "failed" : "enabled");
    return;
  }
  runtime.slot = hardware_inputs::openEncoder(config.gpio, config.gpio_b, config.gpio_key);
  hardware_inputs::setEncoder(runtime.slot, config.reversed, config.counts_per_click);
  Serial.printf("[HardwareIO] Encoder '%s' GPIO %d/%d, button %d: %s\n", config.id.c_str(), gpio,
                static_cast<int>(config.gpio_b), static_cast<int>(config.gpio_key),
                runtime.slot < 0 ? "failed" : "enabled");
}

void HardwareIoManager::startRuntime() {
  const uint32_t now = millis();
  for (uint8_t i = 0; i < channel_count_; ++i) {
    runtime_[i] = RuntimeChannel{};
    startChannel(i, now);
  }
  rebuildMqttTopics();
  syncAllLocalEntityStates(true);
}

void HardwareIoManager::transitionRuntime(
    const HardwareIoChannelConfig* next_channels, uint8_t next_count) {
  HardwareIoChannelConfig previous_channels[kHardwareIoMaxChannels];
  RuntimeChannel previous_runtime[kHardwareIoMaxChannels];
  const uint8_t previous_count = channel_count_;
  for (uint8_t i = 0; i < previous_count; ++i) {
    previous_channels[i] = channels_[i];
    previous_runtime[i] = runtime_[i];
  }

  bool previous_kept[kHardwareIoMaxChannels] = {false};
  int8_t previous_match[kHardwareIoMaxChannels];
  memset(previous_match, -1, sizeof(previous_match));
  for (uint8_t next = 0; next < next_count; ++next) {
    for (uint8_t old = 0; old < previous_count; ++old) {
      if (previous_kept[old] ||
          previous_channels[old].gpio != next_channels[next].gpio ||
          previous_channels[old].gpio_b != next_channels[next].gpio_b ||
          previous_channels[old].gpio_key != next_channels[next].gpio_key ||
          previous_channels[old].model != next_channels[next].model ||
          previous_channels[old].count != next_channels[next].count ||
          previous_channels[old].supply_ma != next_channels[next].supply_ma ||
          previous_channels[old].type != next_channels[next].type) {
        continue;
      }
      // Relay polarity and a button's side belong to the physical mapping.
      // Changing them requires safely turning the old output off before
      // reinitializing it. Changes to name, ID or boot preference must preserve
      // the current switched state.
      if ((next_channels[next].type == HardwareIoType::Relay ||
           next_channels[next].type == HardwareIoType::Button) &&
          previous_channels[old].inverted != next_channels[next].inverted) {
        continue;
      }
      previous_kept[old] = true;
      previous_match[next] = static_cast<int8_t>(old);
      break;
    }
  }

  // Touch only removed or physically changed channels. Autosaving a rename
  // must not briefly turn off a running relay.
  for (uint8_t old = 0; old < previous_count; ++old) {
    if (previous_kept[old]) continue;
    stopChannel(previous_channels[old], previous_runtime[old]);
  }

  channel_count_ = next_count;
  for (uint8_t i = 0; i < kHardwareIoMaxChannels; ++i) {
    channels_[i] = i < next_count ? next_channels[i]
                                 : HardwareIoChannelConfig{};
    runtime_[i] = RuntimeChannel{};
  }

  const uint32_t now = millis();
  for (uint8_t next = 0; next < next_count; ++next) {
    const int8_t old = previous_match[next];
    if (old >= 0) {
      runtime_[next] = previous_runtime[static_cast<uint8_t>(old)];
      // The direction and the counts per click only change the reading.
      if (channels_[next].type == HardwareIoType::Encoder) {
        hardware_inputs::setEncoder(runtime_[next].slot, channels_[next].reversed,
                                    channels_[next].counts_per_click);
      }
      continue;
    }
    startChannel(next, now);
  }
  if (channel_count_ > 0) service_cursor_ %= channel_count_;
  else service_cursor_ = 0;
  rebuildMqttTopics();
}

void HardwareIoManager::begin() {
  if (begun_) stopRuntime();
  begun_ = true;
  startRuntime();
}

bool HardwareIoManager::saveChannels(
    const HardwareIoChannelConfig* channels, uint8_t count,
    const String& board_variant) const {
  if (!Device::storageReady()) return false;
  JsonDocument doc;
  doc["version"] = kConfigVersion;
  doc["board_variant"] = board_variant;
  JsonArray array = doc["channels"].to<JsonArray>();
  JsonArray devices = doc["local_devices"].to<JsonArray>();
  for (uint8_t i = 0; i < count; ++i) {
    const HardwareIoChannelConfig& config = channels[i];
    if (config.type == HardwareIoType::Humidity) continue;  // Made from its DHT.
    JsonObject item = (is_original(config.type) ? array : devices).add<JsonObject>();
    item["pos"] = i;
    item["id"] = config.id;
    item["name"] = config.name;
    item["type"] = type_name(config.type);
    item["gpio"] = config.gpio;
    if (config.type == HardwareIoType::Relay) {
      item["inverted"] = config.inverted;
      item["boot_state"] = config.boot_on ? "on" : "off";
    } else if (is_temperature(config.type)) {
      item["precision"] = config.precision;
      if (config.type == HardwareIoType::Dht) item["model"] = config.model;
    } else if (config.type == HardwareIoType::Button) {
      item["inverted"] = config.inverted;
    } else if (config.type == HardwareIoType::LedStrip) {
      item["model"] = kStripModels[config.model];
      item["count"] = config.count;
      item["supply_ma"] = config.supply_ma;
      item["boot_state"] = config.boot_on ? "on" : "off";
    } else {
      item["gpio_b"] = config.gpio_b;
      item["gpio_key"] = config.gpio_key;
      item["reversed"] = config.reversed;
      item["counts_per_click"] = config.counts_per_click;
    }
  }

  String json;
  serializeJson(doc, json);
#if defined(DEVICE_ESP32_S3_RGB_480)
  Device::ScopedStorageWrite storage_write(Device::StorageWrite::SmallFiles);
#endif
  fs::FS& fs = Device::storageFS();
  if (!fs.exists(kConfigDir) && !fs.mkdir(kConfigDir)) return false;
  if (fs.exists(kConfigTmpPath)) fs.remove(kConfigTmpPath);

  fs::File file = fs.open(kConfigTmpPath, FILE_WRITE);
  if (!file) return false;
  const size_t written = file.print(json);
  file.flush();
  file.close();
  const bool complete = written == json.length();
  const bool replaced = complete && replace_file_atomically(fs);
  if (!replaced) fs.remove(kConfigTmpPath);
  return replaced;
}

bool HardwareIoManager::replaceFromJson(const String& json, String& error) {
  HardwareIoChannelConfig candidate[kHardwareIoMaxChannels];
  uint8_t candidate_count = 0;
  String candidate_board_variant;
  if (!parseDocument(json, candidate, candidate_count,
                     candidate_board_variant, error, false)) {
    return false;
  }
  if (!saveChannels(candidate, candidate_count, candidate_board_variant)) {
    error = "Could not save hardware configuration";
    return false;
  }

  // Renamed or removed channels must not leave retained ghost topics. Save
  // the old topics before rebuilding runtime state, then clear them with empty
  // retained payloads on this connection or the next one.
  for (uint8_t old = 0; old < channel_count_; ++old) {
    bool topic_kept = false;
    for (uint8_t next = 0; next < candidate_count; ++next) {
      if (channels_[old].id == candidate[next].id) {
        topic_kept = true;
      }
    }
    // An input's events are not retained: nothing to clear.
    if (!topic_kept && !is_input(channels_[old].type) && runtime_[old].state_topic.length()) {
      rememberStaleStateTopic(runtime_[old].state_topic);
    }

    if (is_input(channels_[old].type)) continue;  // No state on the panel.

    // Clear every obsolete local ID, but never clear an ID still claimed by
    // any candidate as its primary ID or one of the two upgrade aliases.
    const String old_entity_ids[] = {
        make_local_entity_id(channels_[old]),
        make_legacy_name_local_entity_id(channels_[old]),
        make_legacy_channel_local_entity_id(channels_[old]),
    };
    for (size_t old_id_index = 0;
         old_id_index < sizeof(old_entity_ids) / sizeof(old_entity_ids[0]);
         ++old_id_index) {
      const String& old_entity_id = old_entity_ids[old_id_index];
      bool duplicate_old_id = false;
      for (size_t previous = 0; previous < old_id_index; ++previous) {
        if (old_entity_ids[previous].equalsIgnoreCase(old_entity_id)) {
          duplicate_old_id = true;
          break;
        }
      }
      if (duplicate_old_id) continue;

      bool entity_kept = false;
      for (uint8_t next = 0; next < candidate_count; ++next) {
        if (make_local_entity_id(candidate[next]).equalsIgnoreCase(
                old_entity_id) ||
            make_legacy_name_local_entity_id(candidate[next]).equalsIgnoreCase(
                old_entity_id) ||
            make_legacy_channel_local_entity_id(candidate[next])
                .equalsIgnoreCase(old_entity_id)) {
          entity_kept = true;
          break;
        }
      }
      if (!entity_kept) {
        markLocalEntityUnavailable(channels_[old], old_entity_id);
      }
    }
  }

  if (begun_) unsubscribeMqttTopics();
  board_variant_ = candidate_board_variant;
  if (begun_) {
    transitionRuntime(candidate, candidate_count);
  } else {
    channel_count_ = candidate_count;
    for (uint8_t i = 0; i < kHardwareIoMaxChannels; ++i) {
      channels_[i] = i < candidate_count ? candidate[i]
                                         : HardwareIoChannelConfig{};
    }
  }
  syncAllLocalEntityStates(true);
  if (networkManager.isMqttConnected()) subscribeMqttTopics();
  Serial.printf("[HardwareIO] %u mapping(s) saved\n",
                static_cast<unsigned>(channel_count_));
  return true;
}

String HardwareIoManager::toJson(bool include_device_meta) const {
  JsonDocument doc;
  doc["version"] = kConfigVersion;
  doc["max_channels"] = kHardwareIoMaxChannels;
  doc["max_encoders"] = hardware_inputs::kMaxEncoders;
  doc["max_dht"] = dht_reader::kMaxSensors;
  doc["max_strips"] = led_strip::kMaxStrips;
  doc["max_leds"] = led_strip::kMaxLeds;
  doc["board_variant"] = board_variant_;
  if (include_device_meta) {
    doc["device_key"] = Device::profile().key;
    doc["device_name"] = Device::displayName();
    doc["entity_prefix"] = local_device_slug();
  }
  JsonArray options = doc["pin_options"].to<JsonArray>();
  size_t option_count = 0;
  const Device::HardwareIoPinOption* pins = pinOptions(option_count);
  for (size_t i = 0; i < option_count; ++i) {
    JsonObject option = options.add<JsonObject>();
    option["gpio"] = pins[i].gpio;
    option["label"] = pins[i].label;
    option["relay"] =
        (pins[i].capabilities & Device::kHardwareIoPinSwitch) != 0;
    option["temperature"] =
        (pins[i].capabilities & Device::kHardwareIoPinTemperature) != 0;
    option["onboard"] =
        (pins[i].capabilities & Device::kHardwareIoPinOnboard) != 0;
    if (pins[i].required_variant && *pins[i].required_variant) {
      option["requires_variant"] = pins[i].required_variant;
    }
    if (pins[i].output_logic == Device::HardwareIoOutputLogic::ActiveHigh) {
      option["fixed_output_logic"] = "high";
    } else if (pins[i].output_logic ==
               Device::HardwareIoOutputLogic::ActiveLow) {
      option["fixed_output_logic"] = "low";
    }
  }
  JsonArray channels = doc["channels"].to<JsonArray>();
  for (uint8_t i = 0; i < channel_count_; ++i) {
    const HardwareIoChannelConfig& config = channels_[i];
    if (config.type == HardwareIoType::Humidity) continue;
    JsonObject item = channels.add<JsonObject>();
    item["id"] = config.id;
    item["entity_id"] = localEntityId(i);
    item["name"] = config.name;
    item["type"] = type_name(config.type);
    item["gpio"] = config.gpio;
    item["inverted"] = config.inverted;
    item["boot_state"] = config.boot_on ? "on" : "off";
    item["precision"] = config.precision;
    if (config.type == HardwareIoType::Encoder) {
      item["gpio_b"] = config.gpio_b;
      item["gpio_key"] = config.gpio_key;
      item["reversed"] = config.reversed;
      item["counts_per_click"] = config.counts_per_click;
    }
    if (config.type == HardwareIoType::Dht) item["model"] = config.model;
    if (config.type == HardwareIoType::LedStrip) {
      item["model"] = kStripModels[config.model];
      item["count"] = config.count;
      item["supply_ma"] = config.supply_ma;
    }
  }
  String json;
  serializeJson(doc, json);
  return json;
}

void HardwareIoManager::appendBridgeJson(String& json) const {
  json += ",\"local_io\":[";
  bool first = true;
  for (uint8_t i = 0; i < channel_count_; ++i) {
    const HardwareIoChannelConfig& config = channels_[i];
    if (!announced_first(config.type)) continue;
    if (!first) json += ',';
    first = false;
    json += "{\"id\":\"";
    append_json_escaped(json, config.id);
    json += "\",\"entity_id\":\"";
    append_json_escaped(json, make_local_entity_id(config));
    json += "\",\"legacy_entity_ids\":[";
    const String current_entity_id = make_local_entity_id(config);
    const String legacy_name_entity_id =
        make_legacy_name_local_entity_id(config);
    const String legacy_channel_entity_id =
        make_legacy_channel_local_entity_id(config);
    const auto conflicts_with_primary_id = [&](const String& candidate_id) {
      for (uint8_t other = 0; other < channel_count_; ++other) {
        if (make_local_entity_id(channels_[other]).equalsIgnoreCase(
                candidate_id)) {
          return true;
        }
      }
      return false;
    };
    const auto channel_alias_conflicts_with_name_alias = [&]() {
      for (uint8_t other = 0; other < channel_count_; ++other) {
        if (other != i &&
            make_legacy_name_local_entity_id(channels_[other])
                .equalsIgnoreCase(legacy_channel_entity_id)) {
          return true;
        }
      }
      return false;
    };
    bool first_legacy_id = true;
    const auto append_legacy_id = [&](const String& legacy_entity_id) {
      if (!legacy_entity_id.length() ||
          legacy_entity_id.equalsIgnoreCase(current_entity_id)) {
        return;
      }
      if (!first_legacy_id) json += ',';
      json += '"';
      append_json_escaped(json, legacy_entity_id);
      json += '"';
      first_legacy_id = false;
    };
    if (!conflicts_with_primary_id(legacy_name_entity_id)) {
      append_legacy_id(legacy_name_entity_id);
    }
    if (!legacy_channel_entity_id.equalsIgnoreCase(legacy_name_entity_id) &&
        !conflicts_with_primary_id(legacy_channel_entity_id) &&
        !channel_alias_conflicts_with_name_alias()) {
      append_legacy_id(legacy_channel_entity_id);
    }
    json += ']';
    json += ",\"type\":\"";
    json += type_name(config.type == HardwareIoType::Dht ? HardwareIoType::Temperature : config.type);
    json += "\",\"name\":\"";
    append_json_escaped(json, channel_title(config));
    json += '"';
    if (is_temperature(config.type)) {
      json += ",\"unit\":\"C\",\"precision\":";
      json += String(static_cast<unsigned>(config.precision));
    }
    json += '}';
  }
  // Buttons and encoders apart from local_io: a Bridge before v0.9.12 refuses
  // the whole announcement when that list has a type it does not know.
  json += "],\"local_devices\":[";
  first = true;
  for (uint8_t i = 0; i < channel_count_; ++i) {
    const HardwareIoChannelConfig& config = channels_[i];
    if (announced_first(config.type)) continue;
    if (!first) json += ',';
    first = false;
    json += "{\"id\":\"";
    append_json_escaped(json, config.id);
    json += "\",\"entity_id\":\"";
    append_json_escaped(json, make_local_entity_id(config));
    json += "\",\"type\":\"";
    json += type_name(config.type);
    json += "\",\"name\":\"";
    append_json_escaped(json, channel_title(config));
    json += '"';
    if (config.type == HardwareIoType::Encoder) {
      json += ",\"button\":";
      json += config.gpio_key >= 0 ? "true" : "false";
    } else if (config.type == HardwareIoType::Humidity) {
      json += ",\"unit\":\"%\",\"precision\":";
      json += String(static_cast<unsigned>(config.precision));
    } else if (config.type == HardwareIoType::LedStrip) {
      json += ",\"effects\":[";
      for (uint8_t e = 0; e < static_cast<uint8_t>(led_effects::Effect::Count); ++e) {
        if (e) json += ',';
        json += '"';
        json += led_effects::name(static_cast<led_effects::Effect>(e));
        json += '"';
      }
      json += ']';
    }
    json += '}';
  }
  json += ']';
}

void HardwareIoManager::rebuildMqttTopics() {
  const String base = mqttTopics.deviceBase();
  for (uint8_t i = 0; i < channel_count_; ++i) {
    runtime_[i].local_entity_id = make_local_entity_id(channels_[i]);
    runtime_[i].state_topic = base + "/stat/io/" + channels_[i].id;
    if (takes_commands(channels_[i].type)) {
      runtime_[i].command_topic = base + "/cmnd/io/" + channels_[i].id;
    } else {
      runtime_[i].command_topic = "";
    }
  }
}

void HardwareIoManager::unsubscribeMqttTopics() {
  if (!networkManager.isMqttConnected()) return;
  for (uint8_t i = 0; i < channel_count_; ++i) {
    if (takes_commands(channels_[i].type) &&
        runtime_[i].command_topic.length()) {
      networkManager.mqttEnqueueUnsubscribe(runtime_[i].command_topic.c_str());
    }
  }
}

void HardwareIoManager::rememberStaleStateTopic(const String& topic) {
  if (!topic.length()) return;
  for (uint8_t i = 0; i < stale_state_topic_count_; ++i) {
    if (stale_state_topics_[i] == topic) return;
  }
  if (stale_state_topic_count_ >= kHardwareIoMaxChannels) {
    Serial.println("[HardwareIO] WARNING: State cleanup list full");
    return;
  }
  stale_state_topics_[stale_state_topic_count_++] = topic;
  stale_state_retry_ms_ = 0;
}

void HardwareIoManager::flushStaleStateTopics() {
  if (!stale_state_topic_count_) return;
  const bool mqtt_connected = networkManager.isMqttConnected();
  uint8_t kept = 0;
  for (uint8_t i = 0; i < stale_state_topic_count_; ++i) {
    const String& topic = stale_state_topics_[i];
    bool active_again = false;
    for (uint8_t channel = 0; channel < channel_count_; ++channel) {
      if (runtime_[channel].state_topic == topic) {
        active_again = true;
        break;
      }
    }
    // A reused ID no longer belongs in the cleanup list; a delayed retry must
    // not clear the new channel state.
    if (active_again) continue;

    if (!mqtt_connected ||
        !networkManager.mqttEnqueuePublish(topic.c_str(), "", true)) {
      if (kept != i) stale_state_topics_[kept] = topic;
      ++kept;
    } else {
      Serial.printf("[HardwareIO] Retained state removed: %s\n",
                    topic.c_str());
    }
  }
  for (uint8_t i = kept; i < stale_state_topic_count_; ++i) {
    stale_state_topics_[i] = "";
  }
  stale_state_topic_count_ = kept;
  stale_state_retry_ms_ = millis() + 5000U;
}

void HardwareIoManager::subscribeMqttTopics() {
  rebuildMqttTopics();
  if (!networkManager.isMqttConnected()) return;
  flushStaleStateTopics();
  for (uint8_t i = 0; i < channel_count_; ++i) {
    if (takes_commands(channels_[i].type) &&
        runtime_[i].command_topic.length()) {
      networkManager.mqttEnqueueSubscribe(runtime_[i].command_topic.c_str());
    }
  }
  publishAllStates();
}

void HardwareIoManager::applyRelay(uint8_t index, bool on, bool publish) {
  if (index >= channel_count_ ||
      channels_[index].type != HardwareIoType::Relay) return;
  const HardwareIoChannelConfig& config = channels_[index];
  const int level = on ? (config.inverted ? 0 : 1)
                       : (config.inverted ? 1 : 0);
  gpio_set_level(static_cast<gpio_num_t>(config.gpio), level);
  runtime_[index].relay_state = on;
  if (publish) publishChannelState(index, true);
}

void HardwareIoManager::buildChannelPayload(uint8_t index, char* payload,
                                            size_t payload_size) const {
  if (!payload || payload_size == 0) return;
  payload[0] = '\0';
  if (index >= channel_count_) return;
  const RuntimeChannel& runtime = runtime_[index];
  if (channels_[index].type == HardwareIoType::LedStrip) {
    // The fields the panel's light tile and the Bridge's light read.
    const led_effects::Light& light = runtime.light;
    if (runtime.slot < 0) {
      snprintf(payload, payload_size, "%s", "unavailable");
    } else {
      snprintf(payload, payload_size,
               "{\"state\":\"%s\",\"brightness\":%u,\"brightness_pct\":%u,\"rgb_color\":[%u,%u,%u],"
               "\"effect\":\"%s\",\"speed\":%u,\"color_mode\":\"rgb\",\"supported_color_modes\":[\"rgb\"]}",
               light.on ? "on" : "off", static_cast<unsigned>(light.brightness),
               static_cast<unsigned>((light.brightness * 100U + 127U) / 255U), static_cast<unsigned>(light.color.r),
               static_cast<unsigned>(light.color.g), static_cast<unsigned>(light.color.b),
               led_effects::name(light.effect), static_cast<unsigned>(light.speed));
    }
  } else if (channels_[index].type == HardwareIoType::Relay) {
    snprintf(payload, payload_size, "%s", runtime.relay_state ? "ON" : "OFF");
  } else if (!runtime.value_valid || std::isnan(runtime.value) ||
             std::isinf(runtime.value)) {
    snprintf(payload, payload_size, "%s", "unavailable");
  } else {
    dtostrf(runtime.value, 0, channels_[index].precision, payload);
    size_t leading = 0;
    while (payload[leading] == ' ') ++leading;
    if (leading) memmove(payload, payload + leading,
                         strlen(payload + leading) + 1);
  }
}

void HardwareIoManager::markLocalEntityUnavailable(
    const HardwareIoChannelConfig& config, const String& entity_id) {
  if (!entity_id.length()) return;
  haBridgeConfig.updateEntityMeta(entity_id, channel_title(config), channel_unit(config.type), "");
  haBridgeConfig.updateSensorValue(entity_id, "unavailable");
  update_local_entity_grids(entity_id, "unavailable");
}

void HardwareIoManager::syncLocalEntityState(uint8_t index,
                                             const char* payload,
                                             bool force) {
  if (index >= channel_count_ || !payload || is_input(channels_[index].type)) return;
  RuntimeChannel& runtime = runtime_[index];
  if (!runtime.local_entity_id.length()) {
    runtime.local_entity_id = make_local_entity_id(channels_[index]);
  }
  const String& entity_id = runtime.local_entity_id;
  if (!entity_id.length()) return;
  if (force) {
    haBridgeConfig.updateEntityMeta(entity_id, channel_title(channels_[index]),
                                    channel_unit(channels_[index].type), "");
  }
  if (!force && runtime.last_local_payload[0] &&
      strcmp(payload, runtime.last_local_payload) == 0) {
    return;
  }
  haBridgeConfig.updateSensorValue(entity_id, payload);
  update_local_entity_grids(entity_id, payload);

  // Keep local tiles made with both earlier beta ID formats operational:
  // model + visible name and model + hidden channel ID. Primary IDs always
  // win; the newer name alias wins over the oldest channel-ID alias.
  const String legacy_name_entity_id =
      make_legacy_name_local_entity_id(channels_[index]);
  bool legacy_name_conflicts = false;
  for (uint8_t other = 0; other < channel_count_; ++other) {
    if (other != index &&
        localEntityId(other).equalsIgnoreCase(legacy_name_entity_id)) {
      legacy_name_conflicts = true;
      break;
    }
  }
  if (!legacy_name_conflicts &&
      !legacy_name_entity_id.equalsIgnoreCase(entity_id)) {
    update_local_entity_grids(legacy_name_entity_id, payload);
  }

  const String legacy_channel_entity_id =
      make_legacy_channel_local_entity_id(channels_[index]);
  bool legacy_channel_conflicts = false;
  for (uint8_t other = 0; other < channel_count_; ++other) {
    if (other != index &&
        (localEntityId(other).equalsIgnoreCase(legacy_channel_entity_id) ||
         make_legacy_name_local_entity_id(channels_[other])
             .equalsIgnoreCase(legacy_channel_entity_id))) {
      legacy_channel_conflicts = true;
      break;
    }
  }
  if (!legacy_channel_conflicts &&
      !legacy_channel_entity_id.equalsIgnoreCase(entity_id) &&
      !legacy_channel_entity_id.equalsIgnoreCase(legacy_name_entity_id)) {
    update_local_entity_grids(legacy_channel_entity_id, payload);
  }
  strlcpy(runtime.last_local_payload, payload,
          sizeof(runtime.last_local_payload));
}

void HardwareIoManager::syncAllLocalEntityStates(bool force) {
  for (uint8_t i = 0; i < channel_count_; ++i) {
    char payload[kPayloadBytes] = {0};
    buildChannelPayload(i, payload, sizeof(payload));
    syncLocalEntityState(i, payload, force);
  }
}

void HardwareIoManager::refreshLocalEntityCache() {
  syncAllLocalEntityStates(true);
}

void HardwareIoManager::publishChannelState(uint8_t index, bool force) {
  if (index >= channel_count_ || is_input(channels_[index].type)) return;
  RuntimeChannel& runtime = runtime_[index];
  char payload[kPayloadBytes] = {0};
  buildChannelPayload(index, payload, sizeof(payload));
  syncLocalEntityState(index, payload, force);
  if (!networkManager.isMqttConnected()) return;
  const uint32_t now = millis();
  if (!force && runtime.last_payload[0] &&
      strcmp(payload, runtime.last_payload) == 0 &&
      runtime.last_publish_ms != 0 &&
      static_cast<int32_t>(now - runtime.last_publish_ms) <
          static_cast<int32_t>(kStateRepublishMs)) {
    return;
  }
  if (runtime.state_topic.length() &&
      networkManager.mqttEnqueuePublish(runtime.state_topic.c_str(),
                                        payload, true)) {
    strlcpy(runtime.last_payload, payload, sizeof(runtime.last_payload));
    runtime.last_publish_ms = now;
  }
}

void HardwareIoManager::publishAllStates() {
  for (uint8_t i = 0; i < channel_count_; ++i) {
    publishChannelState(i, true);
  }
}

bool HardwareIoManager::handleMqttMessage(
    const char* topic, const uint8_t* payload, size_t length) {
  if (!topic || !payload) return false;
  for (uint8_t i = 0; i < channel_count_; ++i) {
    if (!takes_commands(channels_[i].type) ||
        !runtime_[i].command_topic.length() ||
        strcmp(topic, runtime_[i].command_topic.c_str()) != 0) {
      continue;
    }
    if (channels_[i].type == HardwareIoType::LedStrip) {
      applyLightCommand(i, payload, length);
      return true;
    }
    char command[16];
    const size_t copy_len = min(length, sizeof(command) - 1);
    memcpy(command, payload, copy_len);
    command[copy_len] = '\0';
    String normalized(command);
    normalized.trim();
    normalized.toLowerCase();
    bool state = runtime_[i].relay_state;
    if (normalized == "on" || normalized == "1" || normalized == "true") {
      state = true;
    } else if (normalized == "off" || normalized == "0" ||
               normalized == "false") {
      state = false;
    } else if (normalized == "toggle") {
      state = !state;
    } else {
      Serial.printf("[HardwareIO] Invalid relay command for %s\n",
                    channels_[i].id.c_str());
      return true;
    }
    applyRelay(i, state, true);
    Serial.printf("[HardwareIO] Relay '%s' -> %s\n",
                  channels_[i].id.c_str(), state ? "ON" : "OFF");
    return true;
  }
  return false;
}

// What was done with a button or an encoder, once and not retained: an event
// nobody received is over. Home Assistant decides what it does.
void HardwareIoManager::serviceInput(uint8_t index, uint32_t now_ms) {
  const RuntimeChannel& runtime = runtime_[index];
  hardware_inputs::Event event;
  while (hardware_inputs::next(runtime.slot, now_ms, event)) {
    char steps[20] = "";
    if (event.steps) snprintf(steps, sizeof(steps), ",\"steps\":%u", static_cast<unsigned>(event.steps));
    char payload[64];
    snprintf(payload, sizeof(payload), "{\"event_type\":\"%s\"%s}", input_gestures::name(event.type), steps);
    const bool sent = networkManager.isMqttConnected() && runtime.state_topic.length() &&
                      networkManager.mqttEnqueuePublish(runtime.state_topic.c_str(), payload, false);
    Serial.printf("[HardwareIO] %s '%s': %s%s\n", type_name(channels_[index].type),
                  channels_[index].id.c_str(), payload, sent ? "" : " (not connected)");
  }
}

// One DHT reading at a time: ask, and read the answer on a later pass. The
// humidity is the channel after its DHT (parseDocument).
void HardwareIoManager::serviceDht(uint8_t index, uint32_t now_ms) {
  RuntimeChannel& runtime = runtime_[index];
  dht_frame::Values values;
  bool done = false;
  if (!runtime.conversion_pending) {
    if (static_cast<int32_t>(now_ms - runtime.next_action_ms) < 0) return;
    runtime.conversion_pending = dht_reader::start(runtime.slot);
    if (runtime.conversion_pending) return;
  } else {
    const dht_reader::Result result = dht_reader::take(runtime.slot, values);
    if (result == dht_reader::Result::Busy) return;
    runtime.conversion_pending = false;
    done = result == dht_reader::Result::Done;
  }
  runtime.next_action_ms = now_ms + kDhtSampleMs;
  RuntimeChannel* humidity = index + 1 < channel_count_ && channels_[index + 1].type == HardwareIoType::Humidity
                                 ? &runtime_[index + 1]
                                 : nullptr;
  if (done) {
    if (!runtime.value_valid) {
      Serial.printf("[HardwareIO] DHT%u '%s' GPIO %d: %.1f C, %.1f %%\n",
                    static_cast<unsigned>(channels_[index].model), channels_[index].id.c_str(),
                    static_cast<int>(channels_[index].gpio), values.temperature, values.humidity);
    }
    runtime.failures = 0;
    runtime.value_valid = true;
    runtime.value = values.temperature;
    if (humidity) {
      humidity->value_valid = true;
      humidity->value = values.humidity;
    }
  } else {
    if (runtime.failures < 255) ++runtime.failures;
    if (runtime.failures < kDhtFailuresShown) return;
    if (runtime.failures == kDhtFailuresShown) {
      Serial.printf("[HardwareIO] DHT%u '%s' GPIO %d: no valid answer, values unavailable\n",
                    static_cast<unsigned>(channels_[index].model), channels_[index].id.c_str(),
                    static_cast<int>(channels_[index].gpio));
    }
    runtime.value_valid = false;
    if (humidity) humidity->value_valid = false;
  }
  const bool force = !done && runtime.failures == kDhtFailuresShown;
  publishChannelState(index, force);
  if (humidity) publishChannelState(static_cast<uint8_t>(index + 1), force);
}

void HardwareIoManager::setLight(uint8_t index, const led_effects::Light& light) {
  RuntimeChannel& runtime = runtime_[index];
  runtime.light = light;
  led_strip::set(runtime.slot, light);
  runtime.light_save_ms = (millis() + kLightSaveMs) | 1U;
  publishChannelState(index, true);
}

// {"state":"on","brightness":0-255,"rgb_color":[r,g,b],"effect":"rainbow",
// "speed":1-100}, every field optional: the Bridge's light and speed.
void HardwareIoManager::applyLightCommand(uint8_t index, const uint8_t* payload, size_t length) {
  JsonDocument doc;
  if (deserializeJson(doc, reinterpret_cast<const char*>(payload), length) || !doc.is<JsonObject>()) {
    Serial.printf("[HardwareIO] Invalid light command for %s\n", channels_[index].id.c_str());
    return;
  }
  led_effects::Light light = runtime_[index].light;
  const char* state = doc["state"] | "";
  if (strcasecmp(state, "on") == 0) light.on = true;
  if (strcasecmp(state, "off") == 0) light.on = false;
  if (strcasecmp(state, "toggle") == 0) light.on = !light.on;
  if (doc["brightness"].is<int>()) {
    const int brightness = doc["brightness"].as<int>();
    if (brightness <= 0) light.on = false;
    else light.brightness = static_cast<uint8_t>(brightness > 255 ? 255 : brightness);
  }
  const JsonArrayConst rgb = doc["rgb_color"].as<JsonArrayConst>();
  const bool has_color = rgb.size() == 3;
  if (has_color) {
    light.color = {static_cast<uint8_t>(constrain(rgb[0] | 0, 0, 255)), static_cast<uint8_t>(constrain(rgb[1] | 0, 0, 255)),
                   static_cast<uint8_t>(constrain(rgb[2] | 0, 0, 255))};
  }
  const bool has_effect = led_effects::parse(doc["effect"] | "", light.effect);
  if (has_color && !has_effect && led_effects::ownColors(light.effect)) light.effect = led_effects::Effect::Off;
  if (doc["speed"].is<int>()) light.speed = static_cast<uint8_t>(constrain(doc["speed"].as<int>(), 1, 100));
  setLight(index, light);
}

bool HardwareIoManager::handleLocalLightCommand(const char* entity_id, const char* state, int brightness_pct,
                                                bool has_color, uint32_t color) {
  if (!entity_id || !*entity_id) return false;
  for (uint8_t i = 0; i < channel_count_; ++i) {
    if (channels_[i].type != HardwareIoType::LedStrip || !localEntityId(i).equalsIgnoreCase(entity_id)) continue;
    led_effects::Light light = runtime_[i].light;
    light.on = !(state && strcasecmp(state, "off") == 0);
    if (brightness_pct > 0) light.brightness = static_cast<uint8_t>(constrain((brightness_pct * 255 + 50) / 100, 1, 255));
    if (has_color) {
      light.color = {static_cast<uint8_t>(color >> 16), static_cast<uint8_t>(color >> 8), static_cast<uint8_t>(color)};
      // The tile's popup has no effects: a chosen color is what it wants.
      if (led_effects::ownColors(light.effect)) light.effect = led_effects::Effect::Off;
    }
    setLight(i, light);
    return true;
  }
  return false;
}

led_effects::Light HardwareIoManager::loadLight(const HardwareIoChannelConfig& config) {
  led_effects::Light light;
  uint8_t saved[6] = {0};
  Preferences prefs;
  // NVS keys have at most 15 characters; the page's IDs are shorter.
  if (config.id.length() <= 15 && prefs.begin(kLightPrefs, true)) {
    if (prefs.getBytes(config.id.c_str(), saved, sizeof(saved)) == sizeof(saved) && saved[0]) {
      light.brightness = saved[0];
      light.speed = static_cast<uint8_t>(constrain(saved[1], 1, 100));
      if (saved[2] < static_cast<uint8_t>(led_effects::Effect::Count)) light.effect = static_cast<led_effects::Effect>(saved[2]);
      light.color = {saved[3], saved[4], saved[5]};
    }
    prefs.end();
  }
  light.on = config.boot_on;
  return light;
}

void HardwareIoManager::saveLight(const HardwareIoChannelConfig& config, const led_effects::Light& light) {
  if (config.id.length() > 15) return;
  const uint8_t saved[6] = {light.brightness, light.speed, static_cast<uint8_t>(light.effect),
                            light.color.r, light.color.g, light.color.b};
#if defined(DEVICE_ESP32_S3_RGB_480)
  Device::ScopedStorageWrite storage_write(Device::StorageWrite::SmallFiles);
#endif
  Preferences prefs;
  if (!prefs.begin(kLightPrefs, false)) return;
  uint8_t stored[6] = {0};
  if (prefs.getBytes(config.id.c_str(), stored, sizeof(stored)) != sizeof(stored) || memcmp(stored, saved, sizeof(saved))) {
    prefs.putBytes(config.id.c_str(), saved, sizeof(saved));
  }
  prefs.end();
}

bool HardwareIoManager::serviceTemperature(uint8_t index, uint32_t now_ms) {
  if (index >= channel_count_ ||
      channels_[index].type != HardwareIoType::Temperature) return false;
  RuntimeChannel& runtime = runtime_[index];
  const gpio_num_t pin = static_cast<gpio_num_t>(channels_[index].gpio);

  // Read one scratchpad byte per step. Reading all nine bytes blocks the
  // render/touch loop for several milliseconds; separate steps let LVGL run
  // between bytes.
  if (runtime.scratchpad_reading) {
    runtime.scratchpad[runtime.scratchpad_index++] = one_wire_read_byte(pin);
    if (runtime.scratchpad_index < sizeof(runtime.scratchpad)) return true;

    runtime.scratchpad_reading = false;
    runtime.next_action_ms = millis() + kTemperatureSampleMs;
    const bool crc_ok =
        one_wire_crc8(runtime.scratchpad, 8) == runtime.scratchpad[8];
    bool any_nonzero = false;
    for (uint8_t byte : runtime.scratchpad) {
      if (byte != 0) {
        any_nonzero = true;
        break;
      }
    }
    const int16_t raw = static_cast<int16_t>(
        (static_cast<uint16_t>(runtime.scratchpad[1]) << 8) |
        runtime.scratchpad[0]);
    const float value = static_cast<float>(raw) / 16.0f;
    if (!crc_ok || !any_nonzero || value < -55.0f || value > 125.0f) {
      temperatureFailed(index);
      return true;
    }
    if (!runtime.value_valid) {
      Serial.printf("[HardwareIO] DS18x20 '%s' GPIO %d: %.1f C\n", channels_[index].id.c_str(),
                    static_cast<int>(channels_[index].gpio), value);
    }
    runtime.value_valid = true;
    runtime.value = value;
    runtime.failures = 0;
    publishChannelState(index, false);
    return true;
  }

  if (!runtime.conversion_pending &&
      static_cast<int32_t>(now_ms - runtime.next_action_ms) < 0) {
    return false;
  }
  if (!runtime.conversion_pending) {
    if (!one_wire_reset(pin)) {
      runtime.next_action_ms = now_ms + kTemperatureRetryMs;
      temperatureFailed(index);
      return true;
    }
    // Each configured channel intentionally represents one bus/sensor.
    // Skip-ROM avoids a long device search on the UI thread.
    one_wire_write_byte(pin, 0xCC);
    one_wire_write_byte(pin, 0x44);
    runtime.conversion_started_ms = now_ms;
    runtime.conversion_pending = true;
    return true;
  }
  if (static_cast<int32_t>(now_ms - runtime.conversion_started_ms) <
      static_cast<int32_t>(kTemperatureConversionMs)) {
    return false;
  }

  runtime.conversion_pending = false;
  if (!one_wire_reset(pin)) {
    runtime.next_action_ms = now_ms + kTemperatureRetryMs;
    temperatureFailed(index);
  } else {
    one_wire_write_byte(pin, 0xCC);
    one_wire_write_byte(pin, 0xBE);
    runtime.scratchpad_index = 0;
    memset(runtime.scratchpad, 0, sizeof(runtime.scratchpad));
    runtime.scratchpad_reading = true;
  }
  return true;
}

void HardwareIoManager::service() {
  const uint32_t now = millis();
  if (stale_state_topic_count_ &&
      (stale_state_retry_ms_ == 0 ||
       static_cast<int32_t>(now - stale_state_retry_ms_) >= 0)) {
    flushStaleStateTopics();
  }
  if (!begun_ || channel_count_ == 0) return;
  for (uint8_t i = 0; i < channel_count_; ++i) {
    const HardwareIoType type = channels_[i].type;
    RuntimeChannel& runtime = runtime_[i];
    if (is_input(type)) {
      serviceInput(i, now);
    } else if (type == HardwareIoType::Dht) {
      serviceDht(i, now);
    } else if (type == HardwareIoType::LedStrip && runtime.light_save_ms &&
               static_cast<int32_t>(now - runtime.light_save_ms) >= 0) {
      runtime.light_save_ms = 0;
      saveLight(channels_[i], runtime.light);
    }
  }
  for (uint8_t n = 0; n < channel_count_; ++n) {
    const uint8_t index = static_cast<uint8_t>(
        (service_cursor_ + n) % channel_count_);
    if (serviceTemperature(index, now)) {
      service_cursor_ = static_cast<uint8_t>((index + 1) % channel_count_);
      return;  // Perform at most one 1-Wire transaction per UI loop pass.
    }
  }
}

// The first failed reading takes a DS18x20's value away.
void HardwareIoManager::temperatureFailed(uint8_t index) {
  RuntimeChannel& runtime = runtime_[index];
  runtime.value_valid = false;
  if (runtime.failures < 255) ++runtime.failures;
  if (runtime.failures == 1) {
    Serial.printf("[HardwareIO] DS18x20 '%s' GPIO %d: no valid answer, value unavailable\n",
                  channels_[index].id.c_str(), static_cast<int>(channels_[index].gpio));
  }
  publishChannelState(index, runtime.failures == 1);
}

bool HardwareIoManager::hasTemperatureChannels() const {
  for (uint8_t i = 0; i < channel_count_; ++i) {
    if (channels_[i].type == HardwareIoType::Temperature) return true;
  }
  return false;
}
