#include "src/ui/status/message_settings.h"

#include <ArduinoJson.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <string.h>
#include <time.h>

#include "src/audio/audio_out.h"
#include "src/audio/speaker.h"
#include "src/audio/timer_chime.h"
#include "src/core/power/power_manager.h"
#include "src/devices/device.h"
#include "src/network/mqtt/mqtt_topics.h"
#include "src/network/network_manager.h"
#include "src/ui/navigation/view_navigation.h"
#include "src/ui/status/message_banner.h"
#include "src/ui/status/panel_messages.h"

namespace message_settings {
namespace {

using panel_message::Rule;

constexpr const char* kLogPrefix = "[Messages]";
constexpr const char* kFile = "/_notifications.json";
// Nothing to send.
constexpr int8_t kSyncIdle = -1;
// One request per round, so a reconnect's subscriptions are not held up.
constexpr uint32_t kSyncGapMs = 60;
constexpr uint32_t kAfterConnectMs = 1500;

Settings* g_settings = nullptr;
// -1 idle, 0 the config request, 1..n rule n - 1.
int8_t g_sync = kSyncIdle;
// millis() from which the next request may go.
uint32_t g_sync_due_ms = 0;
bool g_connected = false;
// The Test button opened a camera's full screen: its test message gets no
// pill over the popup (message_banner.h).
bool g_test_full = false;

void defaults(Settings* s) {
  memset(s, 0, sizeof(*s));
  s->panel = true;
  s->rules_on = true;
  s->sound = true;
  s->chime = static_cast<uint8_t>(timer_chime::Chime::Marimba);
  s->volume = kDefaultVolume;
  s->quiet_from = kNoQuietTime;
  s->quiet_to = kNoQuietTime;
  s->shake = true;
  s->shake_s = kDefaultShakeSeconds;
  s->wake = true;
  s->card_s = kDefaultCardSeconds;
}

Settings* settings() {
  if (!g_settings) {
    g_settings = static_cast<Settings*>(heap_caps_malloc(sizeof(Settings), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (!g_settings) g_settings = static_cast<Settings*>(malloc(sizeof(Settings)));
    if (g_settings) defaults(g_settings);
  }
  return g_settings;
}

const char* text_of(JsonVariantConst value) { return value.is<const char*>() ? value.as<const char*>() : nullptr; }

bool read_bool(JsonObjectConst object, const char* key, bool* out) {
  JsonVariantConst value = object[key];
  if (value.isNull()) return true;
  if (!value.is<bool>()) return false;
  *out = value.as<bool>();
  return true;
}

bool read_int(JsonObjectConst object, const char* key, long min_value, long max_value, long* out) {
  JsonVariantConst value = object[key];
  if (value.isNull()) return true;
  if (!value.is<long>()) return false;
  const long number = value.as<long>();
  if (number < min_value || number > max_value) return false;
  *out = number;
  return true;
}

bool fits(const char* text, size_t size) { return text && strlen(text) < size; }

bool read_rule(JsonVariantConst entry, Rule* out) {
  if (!entry.is<JsonObjectConst>()) return false;
  JsonObjectConst object = entry.as<JsonObjectConst>();
  const char* entity = text_of(object["entity"]);
  const char* value = text_of(object["value"]);
  const char* text = text_of(object["text"]);
  const char* icon = text_of(object["icon"]);
  // Rules stored before b761 have none.
  const char* color = text_of(object["color"]);
  const char* when = text_of(object["when"]);
  memset(out, 0, sizeof(*out));
  if (!fits(entity, sizeof(out->entity)) || !fits(value, sizeof(out->value)) || !fits(text, sizeof(out->text))) {
    return false;
  }
  if (icon && !fits(icon, sizeof(out->icon))) return false;
  if (color && !fits(color, sizeof(out->color))) return false;
  if (!panel_message::parseWhen(when, &out->when)) return false;
  long delay = 0;
  if (!read_int(object, "for", 0, static_cast<long>(panel_message::kMaxRuleDelaySeconds), &delay)) return false;
  out->sound = true;
  if (!read_bool(object, "sound", &out->sound)) return false;
  // Rules stored before b762 have none.
  if (!read_bool(object, "fill", &out->fill)) return false;
  // Rules stored before b787 show their message, with the sound of all
  // messages, and open nothing.
  out->message = true;
  if (!read_bool(object, "message", &out->message)) return false;
  long chime = panel_message::kRuleChimeDefault;
  if (!read_int(object, "chime", panel_message::kRuleChimeDefault, timer_chime::kTimerChimeCount - 1, &chime)) return false;
  out->chime = static_cast<int8_t>(chime);
  const char* open = text_of(object["open"]);
  if (open && !fits(open, sizeof(out->open))) return false;
  if (open) strcpy(out->open, open);
  long close_s = 0;
  if (!read_int(object, "close", 0, static_cast<long>(panel_message::kMaxRuleCloseSeconds), &close_s)) return false;
  out->close_s = static_cast<uint16_t>(close_s);
  // Leading and trailing blanks never belong to a state.
  while (*value == ' ') ++value;
  strcpy(out->entity, entity);
  strcpy(out->value, value);
  for (size_t n = strlen(out->value); n && out->value[n - 1] == ' '; --n) out->value[n - 1] = '\0';
  strcpy(out->text, text);
  if (icon) strcpy(out->icon, icon);
  if (color) strcpy(out->color, color);
  out->delay_s = static_cast<uint32_t>(delay);
  return panel_message::validRule(*out);
}

// Reads a whole settings object into `out`, which starts as `base`.
bool read_settings(JsonObjectConst object, const Settings& base, Settings* out, const char** error) {
  *out = base;
  long chime = out->chime;
  long volume = out->volume;
  long quiet_from = out->quiet_from;
  long quiet_to = out->quiet_to;
  long shake_s = out->shake_s;
  // Settings stored before v0.9.11b16 have none: the default stays.
  long card_s = out->card_s;
  const char* bad = nullptr;
  if (!read_bool(object, "panel", &out->panel)) bad = "panel";
  else if (!read_bool(object, "ha", &out->home_assistant)) bad = "ha";
  else if (!read_bool(object, "rules_on", &out->rules_on)) bad = "rules_on";
  else if (!read_bool(object, "sound", &out->sound)) bad = "sound";
  else if (!read_int(object, "chime", 0, timer_chime::kTimerChimeCount - 1, &chime)) bad = "chime";
  else if (!read_int(object, "volume", 0, 100, &volume)) bad = "volume";
  else if (!read_int(object, "quiet_from", kNoQuietTime, kMinutesPerDay - 1, &quiet_from)) bad = "quiet_from";
  else if (!read_int(object, "quiet_to", kNoQuietTime, kMinutesPerDay - 1, &quiet_to)) bad = "quiet_to";
  else if (!read_bool(object, "shake", &out->shake)) bad = "shake";
  else if (!read_int(object, "shake_s", 1, kMaxShakeSeconds, &shake_s)) bad = "shake_s";
  else if (!read_bool(object, "wake", &out->wake)) bad = "wake";
  else if (!read_int(object, "card_s", kCardOff, kMaxCardSeconds, &card_s)) bad = "card_s";
  if (!bad && !object["rules"].isNull()) {
    JsonVariantConst rules = object["rules"];
    if (!rules.is<JsonArrayConst>() || rules.as<JsonArrayConst>().size() > panel_message::kMaxRules) {
      bad = "rules";
    } else {
      out->rule_count = 0;
      memset(out->rules, 0, sizeof(out->rules));
      for (JsonVariantConst entry : rules.as<JsonArrayConst>()) {
        if (!read_rule(entry, &out->rules[out->rule_count])) {
          bad = "rule";
          break;
        }
        ++out->rule_count;
      }
    }
  }
  if (bad) {
    if (error) *error = bad;
    return false;
  }
  out->chime = static_cast<uint8_t>(chime);
  out->volume = static_cast<uint8_t>(volume);
  out->quiet_from = static_cast<int16_t>(quiet_from);
  out->quiet_to = static_cast<int16_t>(quiet_to);
  out->shake_s = static_cast<uint16_t>(shake_s);
  out->card_s = static_cast<int16_t>(card_s);
  return true;
}

void append_json_string(String& out, const char* text) {
  out += '"';
  for (const char* p = text ? text : ""; *p; ++p) {
    const unsigned char c = static_cast<unsigned char>(*p);
    if (c == '"' || c == '\\') {
      out += '\\';
      out += static_cast<char>(c);
    } else if (c < 0x20) {
      char code[8];
      snprintf(code, sizeof(code), "\\u%04x", c);
      out += code;
    } else {
      out += static_cast<char>(c);
    }
  }
  out += '"';
}

bool store() {
  if (!Device::storageReady()) return false;
  String json;
  json.reserve(1024);
  appendJson(json);
  fs::FS& fs = Device::storageFS();
  Device::storageWriteBegin(Device::StorageWrite::SmallFiles);
  const String tmp = String(kFile) + ".tmp";
  bool ok = false;
  File file = fs.open(tmp, "w");
  if (file) {
    ok = file.print(json) == json.length();
    file.close();
  }
  if (ok) {
    // Some backends do not replace on rename: the old file goes first.
    if (fs.exists(kFile)) fs.remove(kFile);
    ok = fs.rename(tmp, kFile);
  }
  Device::storageWriteEnd();
  if (!ok) Serial.printf("%s Cannot write %s\n", kLogPrefix, kFile);
  return ok;
}

// Without a third copy on the stack.
void swap_settings(Settings* a, Settings* b) {
  uint8_t* left = reinterpret_cast<uint8_t*>(a);
  uint8_t* right = reinterpret_cast<uint8_t*>(b);
  for (size_t i = 0; i < sizeof(Settings); ++i) {
    const uint8_t byte = left[i];
    left[i] = right[i];
    right[i] = byte;
  }
}

int16_t minute_of_day() {
  const time_t now = time(nullptr);
  // No clock yet: no quiet time.
  if (now < 1600000000) return -1;
  struct tm local;
  localtime_r(&now, &local);
  return static_cast<int16_t>(local.tm_hour * 60 + local.tm_min);
}

// One request per call.
void send_next() {
  const Settings* s = g_settings;
  if (!s || g_sync == kSyncIdle) return;
  const uint32_t now = millis();
  if (static_cast<int32_t>(now - g_sync_due_ms) < 0) return;
  const char* topic = mqttTopics.topic(TopicKey::MESSAGES_STAT);
  if (!topic || !*topic) {
    g_sync = kSyncIdle;
    return;
  }
  // Rules switched off stay stored; the Bridge gets none.
  const uint8_t rules = s->rules_on ? s->rule_count : 0;
  char request[panel_message::kRuleRequestBytes];
  size_t length = 0;
  if (g_sync == 0) {
    length = panel_message::buildConfigRequest(s->home_assistant, rules, request, sizeof(request));
  } else if (g_sync <= static_cast<int8_t>(rules)) {
    length = panel_message::buildRuleRequest(static_cast<size_t>(g_sync - 1), s->rules[g_sync - 1], request,
                                             sizeof(request));
  }
  // A full queue tries again in the next round.
  if (length && !networkManager.mqttEnqueuePublish(topic, request, false)) return;
  g_sync_due_ms = now + kSyncGapMs;
  g_sync = g_sync >= static_cast<int8_t>(rules) ? kSyncIdle : static_cast<int8_t>(g_sync + 1);
}

// Follows the Bridge connection and sends what is due.
void sync() {
  const bool connected = networkManager.isMqttConnected();
  if (connected && !g_connected) {
    g_sync = 0;
    // The connect's own subscriptions go first.
    g_sync_due_ms = millis() + kAfterConnectMs;
  }
  g_connected = connected;
  if (connected) send_next();
}

// A sound for a message or a rule, unless sounds are off or it is quiet time.
// It plays on the Audio page's speakers (audio_out.h): the panel's own and
// Home Assistant media players.
void chime(const Settings& s, int8_t own) {
  if (!s.sound || !audio_out::anyOutput() || speaker::chimePlaying()) return;
  if (panel_message::inQuietTime(s.quiet_from, s.quiet_to, minute_of_day())) return;
  const uint8_t id = own >= 0 && own < timer_chime::kTimerChimeCount ? static_cast<uint8_t>(own) : s.chime;
  // Each speaker plays it at its own volume (Audio page, user 2026-12-12).
  audio_out::playChime(id, 1, 1.0f);
}

// What a message that just arrived sets off: its rule's view, its card in
// the middle (or its pill over an open popup), its sound. True when one arrived.
bool announce(bool* wake) {
  panel_message::Message message;
  if (!panel_messages::takeNew(&message)) return false;
  const Settings& s = get();
  // The Bridge's message "rule_<n>" came: rule n is true.
  const Rule* rule = nullptr;
  if (message.source == panel_message::Source::Rule) {
    const int index = panel_message::ruleIndex(message.id);
    if (index >= 0 && index < s.rule_count) rule = &s.rules[index];
  }
  const bool opens = rule && rule->open[0] && viewNavigationOpenTarget(rule->open, rule->close_s);
  if (rule && rule->open[0] && !opens) {
    Serial.printf("%s Rule view %s not opened\n", kLogPrefix, rule->open);
  }
  // A view that opens is seen: it always wakes the display.
  *wake = s.wake || opens;
  // Over the camera's full screen nothing can stand (message_banner.h).
  const bool full = (opens && strncmp(rule->open, "full:", 5) == 0) || (!rule && g_test_full);
  g_test_full = false;
  if ((!rule || rule->message) && !full) message_banner::show(message);
  if (!message.quiet) chime(s, rule ? rule->chime : panel_message::kRuleChimeDefault);
  return true;
}

}  // namespace

void begin() {
  Settings* s = settings();
  if (!s || !Device::storageReady()) return;
  fs::FS& fs = Device::storageFS();
  // A reset between removing the old file and the rename leaves the new one.
  const String tmp = String(kFile) + ".tmp";
  if (!fs.exists(kFile) && fs.exists(tmp)) fs.rename(tmp, kFile);
  if (!fs.exists(kFile)) return;
  File file = fs.open(kFile, "r");
  if (!file) return;
  JsonDocument doc;
  const DeserializationError parse_error = deserializeJson(doc, file);
  file.close();
  Settings* loaded = static_cast<Settings*>(heap_caps_malloc(sizeof(Settings), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!loaded) loaded = static_cast<Settings*>(malloc(sizeof(Settings)));
  if (!loaded) return;
  const char* error = nullptr;
  if (parse_error == DeserializationError::Ok && doc.is<JsonObjectConst>() &&
      read_settings(doc.as<JsonObjectConst>(), *s, loaded, &error)) {
    *s = *loaded;
  } else {
    Serial.printf("%s %s ignored: %s\n", kLogPrefix, kFile, error ? error : "invalid JSON");
  }
  free(loaded);
}

const Settings& get() {
  Settings* s = settings();
  // 3 KB neither in PSRAM nor in internal RAM: nothing else works either.
  configASSERT(s);
  return *s;
}

uint32_t shakeEveryMs() {
  const Settings& s = get();
  return s.shake ? static_cast<uint32_t>(s.shake_s) * 1000u : 0;
}

void appendJson(String& out) {
  const Settings& s = get();
  out += "{\"panel\":";
  out += s.panel ? "true" : "false";
  out += ",\"ha\":";
  out += s.home_assistant ? "true" : "false";
  out += ",\"rules_on\":";
  out += s.rules_on ? "true" : "false";
  out += ",\"sound\":";
  out += s.sound ? "true" : "false";
  out += ",\"chime\":";
  out += String(s.chime);
  out += ",\"volume\":";
  out += String(s.volume);
  out += ",\"quiet_from\":";
  out += String(s.quiet_from);
  out += ",\"quiet_to\":";
  out += String(s.quiet_to);
  out += ",\"shake\":";
  out += s.shake ? "true" : "false";
  out += ",\"shake_s\":";
  out += String(s.shake_s);
  out += ",\"wake\":";
  out += s.wake ? "true" : "false";
  out += ",\"card_s\":";
  out += String(s.card_s);
  out += ",\"rules\":[";
  for (uint8_t i = 0; i < s.rule_count; ++i) {
    const Rule& rule = s.rules[i];
    if (i) out += ',';
    out += "{\"entity\":";
    append_json_string(out, rule.entity);
    out += ",\"when\":\"";
    out += panel_message::whenName(rule.when);
    out += "\",\"value\":";
    append_json_string(out, rule.value);
    out += ",\"for\":";
    out += String(static_cast<unsigned long>(rule.delay_s));
    out += ",\"text\":";
    append_json_string(out, rule.text);
    out += ",\"icon\":";
    append_json_string(out, rule.icon);
    out += ",\"color\":";
    append_json_string(out, rule.color);
    out += ",\"sound\":";
    out += rule.sound ? "true" : "false";
    out += ",\"fill\":";
    out += rule.fill ? "true" : "false";
    out += ",\"message\":";
    out += rule.message ? "true" : "false";
    out += ",\"chime\":";
    out += String(static_cast<int>(rule.chime));
    out += ",\"open\":";
    append_json_string(out, rule.open);
    out += ",\"close\":";
    out += String(static_cast<unsigned>(rule.close_s));
    out += '}';
  }
  out += "]}";
}

bool applyJson(const char* json, size_t length, const char** error) {
  if (error) *error = "invalid JSON";
  Settings* s = settings();
  if (!s || !json || !length) return false;
  JsonDocument doc;
  if (deserializeJson(doc, json, length) != DeserializationError::Ok || !doc.is<JsonObjectConst>()) return false;
  Settings* next = static_cast<Settings*>(heap_caps_malloc(sizeof(Settings), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
  if (!next) next = static_cast<Settings*>(malloc(sizeof(Settings)));
  if (!next) return false;
  const bool valid = read_settings(doc.as<JsonObjectConst>(), *s, next, error);
  if (valid) {
    // `next` keeps the old settings until the file is written.
    swap_settings(s, next);
    if (!store()) {
      swap_settings(s, next);
      free(next);
      if (error) *error = "storage";
      return false;
    }
    // The Bridge gets the new sources at once.
    g_sync = 0;
    g_sync_due_ms = millis();
  }
  free(next);
  return valid;
}

bool preview(uint8_t chime, uint8_t volume) {
  if (!audio_out::anyOutput() || chime >= timer_chime::kTimerChimeCount || volume > 100) return false;
  speaker::stopChime();
  return audio_out::playChime(chime, 1, 1.0f);
}

bool testRule(bool sound, int8_t own_chime, const char* open, uint16_t close_s) {
  const bool opens = open && *open && viewNavigationOpenTarget(open, close_s);
  g_test_full = opens && strncmp(open, "full:", 5) == 0;
  if (sound) chime(get(), own_chime);
  return opens || !(open && *open);
}

void service() {
  sync();
  // The display is on: this only brightens one that is dim at night.
  bool wake = false;
  if (announce(&wake) && wake) powerManager.wakeFromDisplaySleep("message");
  message_banner::service();
}

bool serviceSleep() {
  sync();
  bool wake = false;
  if (!announce(&wake) || !wake) return false;
  powerManager.wakeFromDisplaySleep("message");
  return true;
}

}  // namespace message_settings
